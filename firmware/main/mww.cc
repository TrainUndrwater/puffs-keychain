// mww.cc: runs the "Hey Puffs" microWakeWord model (see mww.h).
// Follows microWakeWord's reference runtime (ESPHome's micro_wake_word): 10 ms
// steps of 40 log-mel features from TensorFlow's micro front end, fed to a
// streaming model that keeps its own state between calls; the word counts as
// heard when the average of the last few probabilities passes the cutoff.
#include "mww.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/micro/micro_allocator.h"
#include "tensorflow/lite/micro/micro_resource_variable.h"
#include "tensorflow/lite/micro/schema/schema_generated.h"

extern "C" {
#include "tensorflow/lite/experimental/microfrontend/lib/frontend.h"
#include "tensorflow/lite/experimental/microfrontend/lib/frontend_util.h"
}

static const char *TAG = "mww";
static const int FEATURES = 40;          // per 10 ms step
static const int MAX_WINDOW = 10;

static uint8_t *s_model_data, *s_arena, *s_var_arena;
static tflite::MicroInterpreter *s_interp;
static FrontendState s_fe;
static bool s_ready;
static int s_stride, s_step, s_window = 5, s_n;
static uint8_t s_recent[MAX_WINDOW];
static float s_cutoff = 0.9f, s_in_scale = 1, s_feat_scale = 0.0390625f;   // front end units to the float features training used
static int s_in_zero;
static int s_peak;
static int s_ignore;   // steps to skip after a detection or reset (the state settles)

static bool read_file(const char *path, uint8_t **out, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || st.st_size <= 0 || st.st_size > 512 * 1024) { fclose(f); return false; }
    uint8_t *b = (uint8_t *)heap_caps_aligned_alloc(16, st.st_size + 1, MALLOC_CAP_SPIRAM);
    if (!b) { fclose(f); return false; }
    size_t got = fread(b, 1, st.st_size, f);
    fclose(f);
    if (got != (size_t)st.st_size) { heap_caps_free(b); return false; }
    b[got] = 0;
    *out = b;
    *len = got;
    return true;
}

bool mww_load(const char *dir)
{
    char path[96];
    size_t len = 0;
    snprintf(path, sizeof(path), "%s/hey_puffs.tflite", dir);
    if (!read_file(path, &s_model_data, &len)) {
        ESP_LOGW(TAG, "no model at %s", path);
        return false;
    }
    size_t arena_size = 48 * 1024;
    snprintf(path, sizeof(path), "%s/hey_puffs.json", dir);
    uint8_t *js;
    size_t jl;
    if (read_file(path, &js, &jl)) {
        cJSON *j = cJSON_Parse((const char *)js);
        if (j) {
            cJSON *v;
            if ((v = cJSON_GetObjectItem(j, "probability_cutoff")) && cJSON_IsNumber(v)) s_cutoff = v->valuedouble;
            if ((v = cJSON_GetObjectItem(j, "sliding_window_size")) && cJSON_IsNumber(v)) s_window = v->valueint;
            if ((v = cJSON_GetObjectItem(j, "tensor_arena_size")) && cJSON_IsNumber(v)) arena_size = v->valueint + 4096;
            cJSON_Delete(j);
        }
        heap_caps_free(js);
    }
    if (s_window < 1) s_window = 1;
    if (s_window > MAX_WINDOW) s_window = MAX_WINDOW;

    const tflite::Model *model = tflite::GetModel(s_model_data);
    if (model->version() != TFLITE_SCHEMA_VERSION) {
        ESP_LOGE(TAG, "model schema %lu, expected %d", (unsigned long)model->version(), TFLITE_SCHEMA_VERSION);
        return false;
    }
    // the operations microWakeWord's streaming models use
    static tflite::MicroMutableOpResolver<20> ops;
    static bool ops_added;
    if (!ops_added) {
        ops_added = true;
        ops.AddCallOnce(); ops.AddVarHandle(); ops.AddReshape(); ops.AddReadVariable();
        ops.AddStridedSlice(); ops.AddConcatenation(); ops.AddAssignVariable(); ops.AddConv2D();
        ops.AddMul(); ops.AddAdd(); ops.AddMean(); ops.AddFullyConnected(); ops.AddLogistic();
        ops.AddQuantize(); ops.AddDepthwiseConv2D(); ops.AddAveragePool2D(); ops.AddMaxPool2D();
        ops.AddPad(); ops.AddPack(); ops.AddSplitV();
    }
    // everything in PSRAM: internal RAM is what Wi-Fi and audio need
    s_arena = (uint8_t *)heap_caps_aligned_alloc(16, arena_size, MALLOC_CAP_SPIRAM);
    s_var_arena = (uint8_t *)heap_caps_aligned_alloc(16, 2048, MALLOC_CAP_SPIRAM);
    if (!s_arena || !s_var_arena) return false;
    tflite::MicroAllocator *va = tflite::MicroAllocator::Create(s_var_arena, 2048);
    tflite::MicroResourceVariables *vars = tflite::MicroResourceVariables::Create(va, 20);
    void *mem = heap_caps_malloc(sizeof(tflite::MicroInterpreter), MALLOC_CAP_SPIRAM);
    s_interp = new (mem) tflite::MicroInterpreter(model, ops, s_arena, arena_size, vars);
    if (s_interp->AllocateTensors() != kTfLiteOk) {
        ESP_LOGE(TAG, "the model doesn't fit in %u bytes", (unsigned)arena_size);
        return false;
    }
    TfLiteTensor *in = s_interp->input(0), *out = s_interp->output(0);
    if (in->dims->size != 3 || in->dims->data[0] != 1 || in->dims->data[2] != FEATURES || in->type != kTfLiteInt8 ||
        out->type != kTfLiteUInt8) {
        ESP_LOGE(TAG, "unexpected model shape");
        return false;
    }
    s_stride = in->dims->data[1];
    s_in_scale = in->params.scale;
    s_in_zero = in->params.zero_point;

    FrontendConfig cfg;
    cfg.window.size_ms = 30;
    cfg.window.step_size_ms = 10;
    cfg.filterbank.num_channels = FEATURES;
    cfg.filterbank.lower_band_limit = 125.0f;
    cfg.filterbank.upper_band_limit = 7500.0f;
    cfg.noise_reduction.smoothing_bits = 10;
    cfg.noise_reduction.even_smoothing = 0.025f;
    cfg.noise_reduction.odd_smoothing = 0.06f;
    cfg.noise_reduction.min_signal_remaining = 0.05f;
    cfg.pcan_gain_control.enable_pcan = 1;
    cfg.pcan_gain_control.strength = 0.95f;
    cfg.pcan_gain_control.offset = 80.0f;
    cfg.pcan_gain_control.gain_bits = 21;
    cfg.log_scale.enable_log = 1;
    cfg.log_scale.scale_shift = 6;
    if (!FrontendPopulateState(&cfg, &s_fe, 16000)) {
        ESP_LOGE(TAG, "front end setup failed");
        return false;
    }
    s_ready = true;
    mww_reset();
    ESP_LOGI(TAG, "Hey Puffs model: %u KB, arena %u KB used of %u, stride %d, cutoff %.2f over %d",
             (unsigned)(len / 1024), (unsigned)(s_interp->arena_used_bytes() / 1024), (unsigned)(arena_size / 1024),
             s_stride, s_cutoff, s_window);
    return true;
}

bool mww_ready(void) { return s_ready; }
float mww_cutoff(void) { return s_cutoff; }
int mww_last_peak(void) { int p = s_peak; s_peak = 0; return p; }

void mww_reset(void)
{
    if (!s_ready) return;
    FrontendReset(&s_fe);
    memset(s_recent, 0, sizeof(s_recent));
    s_step = 0;
    s_ignore = 100;   // ~1 s for the front end's noise estimate and the model's state to settle
}

static bool step(const int8_t *feat)
{
    TfLiteTensor *in = s_interp->input(0);
    memcpy(in->data.int8 + FEATURES * s_step, feat, FEATURES);
    if (++s_step < s_stride) return false;
    s_step = 0;
    if (s_interp->Invoke() != kTfLiteOk) return false;
    uint8_t p = s_interp->output(0)->data.uint8[0];
    s_recent[s_n] = p;
    s_n = (s_n + 1) % s_window;
    if (s_ignore > 0) return false;
    int sum = 0;
    for (int i = 0; i < s_window; i++) sum += s_recent[i];
    int avg = sum / s_window;
    if (avg > s_peak) s_peak = avg;
    if (avg > (int)(s_cutoff * 255)) {
        memset(s_recent, 0, sizeof(s_recent));
        s_ignore = 100;
        return true;
    }
    return false;
}

bool mww_feed(const int16_t *samples, size_t n)
{
    if (!s_ready) return false;
    bool heard = false;
    while (n > 0) {
        size_t used = 0;
        FrontendOutput o = FrontendProcessSamples(&s_fe, samples, n, &used);
        samples += used;
        n -= used;
        if (s_ignore > 0) s_ignore--;
        if (o.values && o.size == (size_t)FEATURES) {
            int8_t feat[FEATURES];
            for (int i = 0; i < FEATURES; i++) {
                // the float feature training used, quantized like the model's input
                int32_t q = (int32_t)lroundf(o.values[i] * s_feat_scale / s_in_scale) + s_in_zero;
                feat[i] = (int8_t)(q < -128 ? -128 : q > 127 ? 127 : q);
            }
            if (step(feat)) heard = true;
        }
        if (used == 0) break;
    }
    return heard;
}
