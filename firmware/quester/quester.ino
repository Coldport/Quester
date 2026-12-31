// Quester: offline topographic maps and trail recording on the Waveshare ESP32-S3-Touch-AMOLED-1.75-G.
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <mbedtls/platform.h>
#include <sys/time.h>
#include "src/app/api.h"
#include "src/app/console.h"
#include "src/app/guide.h"
#include "src/app/maps.h"
#include "src/app/net.h"
#include "src/app/ota.h"
#include "src/app/recorder.h"
#include "src/app/settings.h"
#include "src/app/ui.h"
#include "src/app/web.h"
#include "src/hal/board.h"
#include "src/hal/compass.h"
#include "src/hal/gps.h"
#include "src/hal/storage.h"
#include "src/notter/air.h"
#include "src/notter/notes.h"
#include "src/notter/tasks.h"

SET_LOOP_TASK_STACK_SIZE(16 * 1024);  // all pages together used 7 KB; see "stacks" in console.cpp

static bool uiReady = false;

static void onFix(const Fix& f) {
  static uint32_t synced = 0;
  if (f.utc > 1750000000 && f.mode >= 2 && (!synced || f.utc - synced > 3600)) {  // satellites set the clock
    timeval v{(time_t)f.utc, 0};
    settimeofday(&v, nullptr);
    board::rtcWrite(f.utc);
    synced = f.utc;
  }
  recorder::onFix(f);
}

void setup() {
  // Internal memory is scarce once Wi-Fi is on: small objects and TLS buffers go to PSRAM.
  heap_caps_malloc_extmem_enable(64);
  mbedtls_platform_set_calloc_free([](size_t n, size_t s) { return heap_caps_calloc_prefer(n, s, 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_INTERNAL); }, heap_caps_free);
  Serial.setTxTimeoutMs(50);
  Serial.setRxBufferSize(16384);
  Serial.begin(115200);
  settings.load();
  if (!board::begin()) Serial.println("board init failed");
  if (!board::setCharge(settings.charge)) Serial.println("charge speed not set");
  if (uint32_t t = board::rtcRead()) { timeval v{(time_t)t, 0}; settimeofday(&v, nullptr); }
  storage::begin();
  notter::notes::begin();
  notter::tasks::begin();
  recorder::begin();
  maps.rescan();
  uiReady = ui::begin();
#ifdef QUESTER_TEST_BAD  // builds a firmware that fails its health check, to test the rollback
  uiReady = false;
#endif
  if (!uiReady) Serial.println("ui init failed");
  if (!guide::begin()) Serial.println("guide init failed");
  gps::begin(onFix);
  compass::begin(settings.compassSaved ? settings.compassCal : nullptr, settings.compassDown);
  net::begin();
  // If the main loop ever stops for 20 s, restart; recorder::begin() then continues from the saved hike.
  esp_task_wdt_config_t wd = {.timeout_ms = 20000, .idle_core_mask = 0, .trigger_panic = true};
  if (esp_task_wdt_reconfigure(&wd) != ESP_OK) esp_task_wdt_init(&wd);
  esp_task_wdt_add(nullptr);
  Serial.printf("quester ready, last restart reason %d\n", (int)esp_reset_reason());
}

void loop() {
  esp_task_wdt_reset();
  static uint32_t t = 0, saved = 0;
  static uint32_t drawn = 0;
  if (console::receiving() < 0 || millis() - drawn > 150) { ui::loop(); drawn = millis(); }  // transfers come first
  if (millis() - t > 200) {
    t = millis();
    net::loop();
    web::loop();
    api::loop();
    notter::air::loop();
    ota::loop(uiReady);
    if (!saved && net::state() == net::State::Online && time(nullptr) > 1750000000) { board::rtcWrite(time(nullptr)); saved = 1; }
  }
  console::loop();
}
