// Just enough of ESP-IDF for the real sonos_direct.c and Music's voice part to run on a computer, on a made-up clock,
// against made-up speakers (test_rooms_no_mac.py). There is no way to the Mac here at all: nothing links one.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#define CONFIG_PUFFS_LIVE_VOICE 1
#define EXT_RAM_BSS_ATTR
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
#define ESP_OK 0
#define ESP_LOGI(t, ...) ((void)t)
#define ESP_LOGW(t, ...) ((void)t)
#define ESP_LOGD(t, ...) ((void)t)
#define STORAGE_ROOT "."
#define PSRAM_ROOM_SPARE 0
#define pdMS_TO_TICKS(x) ((uint32_t)(x))
#define portMAX_DELAY 0xFFFFFFFFu
#define pdTRUE 1
typedef int SemaphoreHandle_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) ((void)(m))
#define portEXIT_CRITICAL(m) ((void)(m))
static inline int xSemaphoreTake(int s, uint32_t ms) { (void)s; (void)ms; return 1; }
static inline int xSemaphoreGive(int s) { (void)s; return 1; }
int64_t esp_timer_get_time(void);
void vTaskDelay(uint32_t ms);
static inline void *heap_caps_malloc(size_t n, int c) { (void)c; return malloc(n); }
static inline void heap_caps_free(void *p) { free(p); }
static inline size_t heap_caps_get_free_size(int c) { (void)c; return 8u << 20; }
static inline size_t heap_caps_get_largest_free_block(int c) { (void)c; return 8u << 20; }
static inline void *psram_top_alloc(size_t n) { return malloc(n); }
static inline void bigbuf_trim_all(void) {}
bool storage_ready(void);
bool live_busy(void);
static inline void live_you_said(char *out, size_t n) { if (n) out[0] = 0; }
typedef enum { LIVE_OFF, LIVE_CONNECTING, LIVE_LISTENING } live_state_t;
live_state_t live_state(void);
void use_log(const char *f, ...);
typedef struct client *esp_http_client_handle_t;
enum { HTTP_METHOD_GET, HTTP_METHOD_POST };
typedef struct { const char *url; int method, timeout_ms, buffer_size, buffer_size_tx; bool keep_alive_enable, disable_auto_redirect; } esp_http_client_config_t;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c);
int esp_http_client_set_url(esp_http_client_handle_t c, const char *u);
int esp_http_client_set_timeout_ms(esp_http_client_handle_t c, int ms);
int esp_http_client_set_method(esp_http_client_handle_t c, int m);
int esp_http_client_set_header(esp_http_client_handle_t c, const char *k, const char *v);
int esp_http_client_open(esp_http_client_handle_t c, int len);
int esp_http_client_write(esp_http_client_handle_t c, const char *b, int n);
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c);
int esp_http_client_get_status_code(esp_http_client_handle_t c);
int esp_http_client_get_errno(esp_http_client_handle_t c);
int esp_http_client_read(esp_http_client_handle_t c, char *b, int n);
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c);
int esp_http_client_close(esp_http_client_handle_t c);
int esp_http_client_cleanup(esp_http_client_handle_t c);
#ifdef __APPLE__   // lwIP's
#include <arpa/inet.h>
#define inet_ntoa_r(a, b, n) inet_ntop(AF_INET, &(a), b, n)
#endif
#include "json.h"
