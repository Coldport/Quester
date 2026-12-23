#include "ota.h"
#include <Arduino.h>
#include <esp_app_format.h>
#include <esp_ota_ops.h>
#include <atomic>
#include <mutex>
#include "../core/version.h"
#include "../hal/board.h"
#include "recorder.h"

extern "C" bool verifyRollbackLater() { return true; }  // Arduino would otherwise approve any image at once

namespace ota {
static const char kMark[] = QUESTER_MARK QUESTER_VERSION ";";
static std::mutex mx;
static esp_ota_handle_t handle = 0;
static const esp_partition_t* target = nullptr;
static uint32_t total = 0, restartAt = 0;
static std::atomic<uint32_t> done{0};
static std::atomic<bool> busy{false};

bool supported() { return esp_ota_get_next_update_partition(nullptr) != nullptr; }
const char* version() {
  static char v[16] = {};
  if (!v[0]) { const char* p = kMark + sizeof QUESTER_MARK - 1; size_t i = 0; while (p[i] && p[i] != ';' && i < sizeof v - 1) { v[i] = p[i]; i++; } }
  return v;
}
const char* slot() { auto* p = esp_ota_get_running_partition(); return p ? p->label : ""; }
std::string begin(uint32_t size) {
  std::lock_guard<std::mutex> g(mx);
  if (busy || restartAt) return "An update is already running";
  if (recorder::state() != recorder::State::Idle) return "Finish the hike you are recording first";
  auto p = board::readPower();
  if (!p.usb && p.percent >= 0 && p.percent < 20) return "Charge the battery above 20% first";
  target = esp_ota_get_next_update_partition(nullptr);
  if (!target) return "This device needs one install by cable first";
  if (size < 100000 || size > target->size) return "That file is not a Quester update";
  if (esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &handle) != ESP_OK) return "Could not prepare the update";
  total = size; done = 0; busy = true;
  return "";
}
std::string write(const void* d, size_t n) {
  std::lock_guard<std::mutex> g(mx);
  if (!busy) return "No update is running";
  auto* b = (const uint8_t*)d;
  std::string e;
  if (!done && (n < 16 || b[0] != ESP_IMAGE_HEADER_MAGIC || b[12] != ESP_CHIP_ID_ESP32S3 || b[13])) e = "That file is not for this device";
  else if (done + n > total || esp_ota_write(handle, d, n) != ESP_OK) e = "Could not write the update";
  if (!e.empty()) { esp_ota_abort(handle); busy = false; return e; }
  done += n;
  return "";
}
std::string finish() {
  std::lock_guard<std::mutex> g(mx);
  if (!busy) return "No update is running";
  busy = false;
  if (done != total) { esp_ota_abort(handle); return "The update is incomplete"; }
  if (esp_ota_end(handle) != ESP_OK) return "The update is damaged. Nothing was changed";
  if (esp_ota_set_boot_partition(target) != ESP_OK) return "Could not select the update";
  restartAt = millis() + 1500;
  return "";
}
void cancel() { std::lock_guard<std::mutex> g(mx); if (busy) esp_ota_abort(handle); busy = false; }
int percent() { return restartAt ? 100 : busy ? (int)((uint64_t)done * 100 / total) : -1; }
bool onTrial() {
  static int now = -1;  // asked for with every status, so only looked up until it is settled
  if (now) { esp_ota_img_states_t s; now = esp_ota_get_state_partition(esp_ota_get_running_partition(), &s) == ESP_OK && s == ESP_OTA_IMG_PENDING_VERIFY; }
  return now > 0;
}
void loop(bool healthy) {
  if (restartAt && (int32_t)(millis() - restartAt) > 0) esp_restart();
  static bool judged = false;
  if (judged || millis() < 10000) return;
  judged = true;
  if (!onTrial()) return;
  if (healthy) esp_ota_mark_app_valid_cancel_rollback(); else esp_ota_mark_app_invalid_rollback_and_reboot();
}
}  // namespace ota
