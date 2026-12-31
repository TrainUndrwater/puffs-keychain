// The little of cJSON sonos_direct.c uses for its own card file: here there is none to read or write
#pragma once
typedef struct cJSON { struct cJSON *next, *child; char *valuestring; int valueint; } cJSON;
static inline cJSON *cJSON_CreateObject(void) { return NULL; }
static inline cJSON *cJSON_AddArrayToObject(cJSON *j, const char *k) { (void)j; (void)k; return NULL; }
static inline cJSON *cJSON_AddStringToObject(cJSON *j, const char *k, const char *v) { (void)j; (void)k; (void)v; return NULL; }
static inline cJSON *cJSON_CreateString(const char *v) { (void)v; return NULL; }
static inline int cJSON_AddItemToArray(cJSON *a, cJSON *b) { (void)a; (void)b; return 0; }
static inline char *cJSON_PrintUnformatted(cJSON *j) { (void)j; return NULL; }
static inline void cJSON_Delete(cJSON *j) { (void)j; }
static inline void cJSON_free(void *p) { (void)p; }
static inline cJSON *cJSON_Parse(const char *t) { (void)t; return NULL; }
static inline cJSON *cJSON_GetObjectItem(const cJSON *j, const char *k) { (void)j; (void)k; return NULL; }
static inline int cJSON_IsString(const cJSON *j) { (void)j; return 0; }
#define cJSON_ArrayForEach(e, a) for (e = (a) ? (a)->child : NULL; e; e = e->next)
