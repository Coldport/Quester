// LVGL's memory comes from PSRAM. Its many small objects would otherwise use up the internal memory, which Wi-Fi and sound need:
// a page with a dozen rows takes 20 KB.
#include <esp_heap_caps.h>
#include <lvgl.h>
void lv_mem_init(void) {}
void lv_mem_deinit(void) {}
lv_mem_pool_t lv_mem_add_pool(void* mem, size_t bytes) { LV_UNUSED(mem); LV_UNUSED(bytes); return NULL; }
void lv_mem_remove_pool(lv_mem_pool_t pool) { LV_UNUSED(pool); }
void* lv_malloc_core(size_t n) { return heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }
void* lv_realloc_core(void* p, size_t n) { return heap_caps_realloc_prefer(p, n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }
void lv_free_core(void* p) { heap_caps_free(p); }
void lv_mem_monitor_core(lv_mem_monitor_t* m) { LV_UNUSED(m); }
lv_result_t lv_mem_test_core(void) { return LV_RESULT_OK; }
