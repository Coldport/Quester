// HTTP API used by the Quester laptop app over Wi-Fi. Every call needs the access code shown on the device.
#include "web.h"
#include <Arduino.h>
#include <esp_http_server.h>
#include <unistd.h>
#include <vector>
#include "api.h"
#include "net.h"
#include "ota.h"
#include "settings.h"
#include "ui.h"

namespace web {
static httpd_handle_t srv = nullptr;
static std::string decode(const char* s) {
  std::string o;
  for (; *s; s++) {
    if (*s == '%' && isxdigit((uint8_t)s[1]) && isxdigit((uint8_t)s[2])) { char h[3] = {s[1], s[2], 0}; o += (char)strtol(h, nullptr, 16); s += 2; }
    else o += *s;
  }
  return o;
}
static std::string arg(httpd_req_t* r, const char* k) {
  std::vector<char> q(512), v(400);
  if (httpd_req_get_url_query_str(r, q.data(), q.size()) != ESP_OK || httpd_query_key_value(q.data(), k, v.data(), v.size()) != ESP_OK) return "";
  return decode(v.data());
}
static esp_err_t json(httpd_req_t* r, const std::string& s) { httpd_resp_set_type(r, "application/json"); return httpd_resp_send(r, s.data(), s.size()); }
static esp_err_t err(httpd_req_t* r, const char* st, const std::string& m) { httpd_resp_set_status(r, st); return json(r, "{\"error\":\"" + m + "\"}"); }
static bool allowed(httpd_req_t* r) {
  static uint32_t fails = 0, until = 0;
  char k[16] = {};
  if ((int32_t)(until - millis()) > 0) { err(r, "429 Too Many Requests", "Too many wrong codes. Wait a minute"); return false; }
  httpd_req_get_hdr_value_str(r, "X-Key", k, sizeof k);
  if (std::to_string(settings.pin) == k) { fails = 0; return true; }
  if (++fails >= 10) { fails = 0; until = millis() + 60000; }
  err(r, "401 Unauthorized", "Wrong access code");
  return false;
}
static esp_err_t status(httpd_req_t* r) { return allowed(r) ? json(r, api::status()) : ESP_OK; }
static esp_err_t files(httpd_req_t* r) { return allowed(r) ? json(r, api::files()) : ESP_OK; }
static esp_err_t fetchFile(httpd_req_t* r) {
  if (!allowed(r)) return ESP_OK;
  std::string p = arg(r, "path");
  FILE* f = api::known(p, true) ? fopen(p.c_str(), "rb") : nullptr;
  if (!f) return err(r, "404 Not Found", "No such trail");
  httpd_resp_set_type(r, "application/gpx+xml");
  std::vector<char> b(8192);
  size_t n;
  esp_err_t e = ESP_OK;
  while (e == ESP_OK && (n = fread(b.data(), 1, b.size(), f)) > 0) e = httpd_resp_send_chunk(r, b.data(), n);
  fclose(f);
  return e == ESP_OK ? httpd_resp_send_chunk(r, nullptr, 0) : e;
}
static esp_err_t removeFile(httpd_req_t* r) {
  if (!allowed(r)) return ESP_OK;
  return api::removeFile(arg(r, "path")) ? json(r, "{\"ok\":1}") : err(r, "404 Not Found", "Could not delete that file");
}
static esp_err_t setLayers(httpd_req_t* r) { if (!allowed(r)) return ESP_OK; ui::setLayers(atoi(arg(r, "hide").c_str()), arg(r, "contours") != "0", arg(r, "relief") != "0"); return json(r, "{\"ok\":1}"); }
static esp_err_t setTheme(httpd_req_t* r) { if (!allowed(r)) return ESP_OK; ui::setTheme(atoi(arg(r, "id").c_str())); return json(r, "{\"ok\":1}"); }
static esp_err_t upload(httpd_req_t* r) {
  if (!allowed(r)) return ESP_OK;
  std::string part, final, e = api::incoming(arg(r, "name"), r->content_len, arg(r, "sd") == "1", part, final);
  if (!e.empty()) return err(r, "409 Conflict", e);
  FILE* f = fopen(part.c_str(), "wb");
  if (!f) return err(r, "500 Internal Server Error", "Cannot write to storage");
  std::vector<char> b(16384);
  size_t left = r->content_len, have = 0;
  int idle = 0;
  bool ok = true;
  while (left && ok) {
    int k = httpd_req_recv(r, b.data() + have, std::min(left, b.size() - have));
    if (k == HTTPD_SOCK_ERR_TIMEOUT && ++idle < 6) continue;
    ok = k > 0;
    if (k > 0) { left -= k; idle = 0; have += k; }
    if (ok && (have == b.size() || !left)) { ok = storage::writeAll(fileno(f), b.data(), have); have = 0; }
  }
  if (fclose(f)) ok = false;
  if (!ok) { unlink(part.c_str()); return err(r, "500 Internal Server Error", "Transfer failed"); }
  return api::commit(part, final) ? json(r, "{\"ok\":1}") : err(r, "500 Internal Server Error", "Could not save the file");
}
static esp_err_t update(httpd_req_t* r) {
  if (!allowed(r)) return ESP_OK;
  std::string e = ota::begin(r->content_len);
  if (!e.empty()) return err(r, "409 Conflict", e);
  std::vector<char> b(16384);
  size_t left = r->content_len, have = 0;
  int idle = 0;
  while (left) {
    int k = httpd_req_recv(r, b.data() + have, std::min(left, b.size() - have));
    if (k == HTTPD_SOCK_ERR_TIMEOUT && ++idle < 6) continue;
    if (k <= 0) { ota::cancel(); return ESP_FAIL; }
    left -= k; idle = 0; have += k;
    if (have < b.size() && left) continue;
    e = ota::write(b.data(), have);
    have = 0;
    if (!e.empty()) return err(r, "400 Bad Request", e);
  }
  e = ota::finish();
  return e.empty() ? json(r, "{\"ok\":1}") : err(r, "400 Bad Request", e);
}
void loop() {
  bool up = net::state() == net::State::Online || net::state() == net::State::Hotspot;
  if (up && !srv && !net::borrowed()) {  // Notter alone does not need it, and it takes 10 KB of internal memory
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    c.stack_size = 10240;
    c.lru_purge_enable = true;
    c.max_uri_handlers = 12;
    c.core_id = 0;
    c.task_priority = 3;
    if (httpd_start(&srv, &c) != ESP_OK) { srv = nullptr; return; }
    auto on = [](const char* u, httpd_method_t m, esp_err_t (*h)(httpd_req_t*)) { httpd_uri_t x = {}; x.uri = u; x.method = m; x.handler = h; httpd_register_uri_handler(srv, &x); };
    on("/api/status", HTTP_GET, status);
    on("/api/files", HTTP_GET, files);
    on("/api/file", HTTP_GET, fetchFile);
    on("/api/file", HTTP_DELETE, removeFile);
    on("/api/upload", HTTP_POST, upload);
    on("/api/theme", HTTP_POST, setTheme);
    on("/api/update", HTTP_POST, update);
    on("/api/layers", HTTP_POST, setLayers);
  } else if (srv && net::state() == net::State::Off) { httpd_stop(srv); srv = nullptr; }
}
}  // namespace web
