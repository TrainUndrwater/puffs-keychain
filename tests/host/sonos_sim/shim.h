// Just enough of ESP-IDF for the real sonos_find.c to run on a computer, on a made-up clock (test_sonos_find_whole.py)
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define CONFIG_PUFFS_LIVE_VOICE 1
#define EXT_RAM_BSS_ATTR
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL (-1)
const char *esp_err_to_name(int e);
int64_t esp_timer_get_time(void);
void *heap_caps_malloc(size_t n, int caps);
void *heap_caps_calloc(size_t a, size_t b, int caps);
void heap_caps_free(void *p);
size_t heap_caps_get_free_size(int caps);
size_t heap_caps_get_minimum_free_size(int caps);
size_t heap_caps_get_largest_free_block(int caps);
unsigned uxTaskGetStackHighWaterMark(void *h);
typedef struct sem *SemaphoreHandle_t;
SemaphoreHandle_t xSemaphoreCreateMutex(void);
SemaphoreHandle_t xSemaphoreCreateBinary(void);
int xSemaphoreTake(SemaphoreHandle_t s, uint32_t ms);
int xSemaphoreGive(SemaphoreHandle_t s);
#define portMAX_DELAY 0xFFFFFFFFu
#define pdMS_TO_TICKS(x) ((uint32_t)(x))
#define pdTRUE 1
#define pdPASS 1
int xTaskCreateWithCaps(void (*f)(void *), const char *n, int stack, void *a, int prio, void *h, int caps);
void vTaskDeleteWithCaps(void *h);
typedef int nvs_handle_t;
enum { NVS_READONLY, NVS_READWRITE };
int nvs_open(const char *ns, int mode, nvs_handle_t *h);
int nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v);
int nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v);
int nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n);
int nvs_set_str(nvs_handle_t h, const char *k, const char *v);
int nvs_commit(nvs_handle_t h);
void nvs_close(nvs_handle_t h);
typedef struct client *esp_http_client_handle_t;
enum { HTTP_METHOD_GET, HTTP_METHOD_POST };
typedef struct { const char *url; int method, timeout_ms, buffer_size, buffer_size_tx; void *crt_bundle_attach; bool disable_auto_redirect; } esp_http_client_config_t;
#define esp_crt_bundle_attach ((void *)1)
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c);
int esp_http_client_open(esp_http_client_handle_t c, int len);
int esp_http_client_write(esp_http_client_handle_t c, const char *b, int n);
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c);
int esp_http_client_get_status_code(esp_http_client_handle_t c);
int esp_http_client_read(esp_http_client_handle_t c, char *b, int n);
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c);
int esp_http_client_set_timeout_ms(esp_http_client_handle_t c, int ms);
int esp_http_client_set_header(esp_http_client_handle_t c, const char *k, const char *v);
int esp_http_client_cleanup(esp_http_client_handle_t c);
esp_http_client_handle_t live_openai_post(const char *url, const char *key, int timeout_ms);
bool live_busy(void);
bool live_kit_key(char *key, size_t n);
bool mac_online(void);
bool sd_heap_ok(void);
bool talk_busy(void);
void use_log(const char *f, ...);
typedef struct { int x; } sync_seal_t;
const char *sync_bridge_url(void);
bool sync_connected(void);
bool sync_away(void);
void sync_http_tls(esp_http_client_config_t *c);
void sync_http_auth(esp_http_client_handle_t c, int method, const char *url, bool body, sync_seal_t **s);
int sync_http_read(esp_http_client_handle_t c, sync_seal_t *s, char *b, int n);
bool sync_http_complete(sync_seal_t *s);
void sync_http_done(sync_seal_t **s);
void vTaskDelay(int ms);
#ifndef __APPLE__
size_t strlcpy(char *d, const char *s, size_t n);
#endif
