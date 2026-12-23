#include "device.h"
#include <zlib.h>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <deque>
#include <thread>
#include "http.h"
#include "json.h"
#include "platform.h"
#include "serial.h"
namespace device {
static std::mutex mx;
static std::condition_variable cv;
static std::deque<std::function<void()>> jobs;
static DevState st;
static std::string host, code;
static bool quit = false, scanWanted = false, refused = false, newPair = false;
static std::thread worker;
static serial::Port tty;
static std::string portName;

static bool readAll(void* d, size_t n, int ms) {
  for (size_t o = 0; o < n;) { int k = tty.read((char*)d + o, n - o, ms); if (k <= 0) return false; o += (size_t)k; }
  return true;
}
static bool readLine(std::string& s, int ms) { s.clear(); char c; while (readAll(&c, 1, ms)) { if (c == '\n') return true; if (c != '\r') s += c; if (s.size() > 400000) return false; } return false; }
static bool writeAll(const void* d, size_t n) { return tty.write(d, n, 5000); }
static void closeUsb() { tty.close(); }
// Sends a command; collects lines until OK. Returns an error message, or empty.
static std::string command(const std::string& c, std::string* reply = nullptr, int ms = 4000) {
  std::string l;
  if (!tty.isOpen()) return "The device is not connected";
  if (!writeAll((c + "\n").data(), c.size() + 1)) { closeUsb(); return "The USB connection dropped"; }
  for (;;) {
    if (!readLine(l, ms)) { closeUsb(); return "The device stopped answering"; }
    if (l == "OK") return "";
    if (l.compare(0, 4, "ERR ") == 0) return l.substr(4);
    if (reply && (l.compare(0, 1, "{") == 0 || l.compare(0, 5, "code ") == 0)) *reply = l;
  }
}
static bool openUsb() {
  static const bool off = getenv("QUESTER_NOUSB");  // test hook: behave as if no cable is plugged in
  if (off) return false;
  for (auto& p : serial::ports()) {
    if (!tty.open(p)) continue;  // exclusive: nobody else may talk to the device while the app does
    std::string junk, r;
    writeAll("\n", 1);
    while (readLine(junk, 80)) {}
    if (command("info", &r, 1500).empty() && r.find("\"app\":\"quester\"") != std::string::npos) { portName = p; return true; }
    closeUsb();
  }
  return false;
}
static void readStatus(const Json& j, DevState::Link link) {
  std::lock_guard<std::mutex> g(mx);
  st.link = link; st.wifiError.clear();
  st.fix = j["fix"].yes(); st.lat = j["lat"].num(); st.lon = j["lon"].num(); st.alt = j["alt"].num(); st.sats = (int)j["sats"].num(); st.battery = (int)j["battery"].num(-1);
  st.wifi = (int)j["wifi"].num(); st.ssid = j["ssid"].s; st.ip = j["ip"].s; st.sd = j["sd"].yes(); st.imperial = j["imperial"].yes(); st.recording = (int)j["recording"].num(); st.fw = j["fw"].s; st.slot = j["slot"].s; st.ota = j["ota"].num() != 0; st.board = false;
  st.theme = (int)j["theme"].num(); st.hide = (int)j["hide"].num(); st.contours = j["contours"].num() != 0; st.relief = j["relief"].num() != 0;
  st.intFree = (uint64_t)j["intFree"].num(); st.intTotal = (uint64_t)j["intTotal"].num(); st.sdFree = (uint64_t)j["sdFree"].num(); st.sdTotal = (uint64_t)j["sdTotal"].num();
}
static void readFiles(const Json& j) {
  auto conv = [](const Json& a) { std::vector<DevFile> v; for (auto& e : a.a) { DevFile f; f.path = e["path"].s; f.name = e["name"].s; f.size = (uint64_t)e["size"].num(); f.sd = e["sd"].yes(); f.route = e["route"].yes(); f.relief = e["relief"].yes(); f.lines = e["lines"].yes(); f.zoom = (int)e["zoom"].num(); auto& b = e["box"]; f.box = {b.at(0).num(), b.at(1).num(), b.at(2).num(), b.at(3).num()}; v.push_back(f); } return v; };
  auto m = conv(j["maps"]), t = conv(j["trails"]);
  std::lock_guard<std::mutex> g(mx);
  st.maps = m; st.trails = t;
}
static std::string url(const std::string& p) { std::lock_guard<std::mutex> g(mx); return "http://" + host + p; }
static http::Opt opt() { std::lock_guard<std::mutex> g(mx); http::Opt o; o.key = code; o.timeout = 12; return o; }
static bool looksBlocked(long s) {  // macOS answers "no route to host" when the user has not allowed local network access
#ifdef __APPLE__
  return s == 0 && http::why().curl == 7 && http::why().os == EHOSTUNREACH; 
#else
  (void)s;
  return false;
#endif
}
static std::string httpError(long s, const std::string& b) {
  std::string e = Json::parse(b)["error"].s;
  if (!e.empty()) return e;
  if (looksBlocked(s)) return "Your Mac could not reach the device. Allow Quester under Local Network in Privacy settings. If it is already on, check that both are on the same Wi-Fi.";
  return s == 0 ? "The device did not answer over Wi-Fi. Check that its Wi-Fi is on, and that both are on the same network." : "The device refused the request";
}
// Asks the saved address, then the device by name, because the router may have given it a new address.
static long askWifi(std::string& r, bool byName) {
  long s = http::request(url("/api/status"), r, opt());
  if (s != 0 || !byName) return s;
  auto y = http::why();
  std::string r2;
  long s2 = http::request("http://quester.local/api/status", r2, opt());
  if (s2 != 200) { http::setWhy(y); return s; }
  r = r2;
  std::string ip = Json::parse(r)["ip"].s;
  std::lock_guard<std::mutex> g(mx);
  if (!ip.empty() && ip != host) { host = ip; newPair = true; }
  return s2;
}
static void refreshFiles() {
  std::string r;
  if (tty.isOpen()) { if (command("files", &r, 6000).empty()) readFiles(Json::parse(r)); }
  else if (state().link == DevState::Wifi && http::request(url("/api/files"), r, opt()) == 200) readFiles(Json::parse(r));
}
static void tick() {
  static int n = 0;
  std::string r;
  bool fresh = false;
  if (!tty.isOpen() && openUsb()) {
    fresh = true;
    time_t t = time(nullptr);
    command("clock " + std::to_string(t) + " " + std::to_string(platform::utcOffsetMinutes(t)));
  }
  if (tty.isOpen() && command("info", &r).empty()) {
    readStatus(Json::parse(r), DevState::Usb);
    if (state().wifi == 2) {  // the cable is trusted, so it sets up Wi-Fi by itself
      std::string c, ip = state().ip;
      if (command("code", &c).empty() && c.size() > 5 && !ip.empty()) {
        c = c.substr(5);
        std::lock_guard<std::mutex> g(mx);
        if (host != ip || code != c) { host = ip; code = c; refused = false; newPair = true; }
      }
    }
    bool scan; { std::lock_guard<std::mutex> g(mx); scan = scanWanted; scanWanted = false; }
    if (scan) command("scan");
    if (command("networks", &r).empty()) {
      Json j = Json::parse(r); std::vector<DevNet> v;
      for (auto& e : j["networks"].a) v.push_back({e["ssid"].s, (int)e["rssi"].num(), e["open"].yes()});
      std::lock_guard<std::mutex> g(mx); st.nets = v; st.scanning = j["scanning"].yes();
    }
  } else {
    static int misses = 0;
    bool have; { std::lock_guard<std::mutex> g(mx); have = !host.empty() && !refused; if (refused && st.link == DevState::None) return; }
    bool was = state().link == DevState::Wifi;
    long s = have ? askWifi(r, misses % 4 == 2) : 0;
    if (s == 200) { misses = 0; fresh = !was; readStatus(Json::parse(r), DevState::Wifi); }
    else if (++misses < 3 && was && s == 0) {}  // one lost reply is not a lost device
    else {
      std::string e = have ? httpError(s, r) : "";
      bool bl = have && looksBlocked(s);
      std::lock_guard<std::mutex> g(mx);
      st = DevState(); st.wifiError = e; st.blocked = bl;
      st.board = !serial::ports().empty();
      if (s == 401) refused = true;  // asking again with a wrong code would lock the device for a minute
    }
  }
  if (state().link != DevState::None && (fresh || ++n % 6 == 0)) refreshFiles();
}
static void loop() {
  auto next = std::chrono::steady_clock::now();
  for (;;) {
    std::function<void()> j;
    {
      std::unique_lock<std::mutex> l(mx);
      cv.wait_until(l, next, [] { return quit || !jobs.empty(); });
      if (quit) break;
      if (!jobs.empty()) { j = std::move(jobs.front()); jobs.pop_front(); }
    }
    if (j) j(); else tick();
    next = std::chrono::steady_clock::now() + std::chrono::milliseconds(j ? 50 : 1500);
  }
  closeUsb();
}
static void push(std::function<void()> f) { { std::lock_guard<std::mutex> g(mx); jobs.push_back(std::move(f)); } cv.notify_one(); }
void start() { worker = std::thread(loop); }
void stop() { { std::lock_guard<std::mutex> g(mx); quit = true; } cv.notify_one(); if (worker.joinable()) worker.join(); }
DevState state() { std::lock_guard<std::mutex> g(mx); return st; }
static std::string trim(std::string s) { while (!s.empty() && isspace((unsigned char)s.back())) s.pop_back(); size_t i = 0; while (i < s.size() && isspace((unsigned char)s[i])) i++; return s.substr(i); }
void useWifi(const std::string& h, const std::string& c, Done done) {
  std::string a = trim(h);
  if (a.compare(0, 7, "http://") == 0) a = a.substr(7);
  while (!a.empty() && a.back() == '/') a.pop_back();
  { std::lock_guard<std::mutex> g(mx); host = a; code = trim(c); refused = false; }
  push([=] {
    if (!done) return;
    std::string r;
    long s = askWifi(r, true);
    std::string e = s == 200 ? "" : httpError(s, r);
    if (!tty.isOpen()) { if (s == 200) { readStatus(Json::parse(r), DevState::Wifi); refreshFiles(); } else { bool bl = looksBlocked(s); std::lock_guard<std::mutex> g(mx); st = DevState(); st.wifiError = e; st.blocked = bl; refused = s == 401; } }
    done(e);
  });
}
bool paired(std::string& h, std::string& c) { std::lock_guard<std::mutex> g(mx); if (!newPair) return false; newPair = false; h = host; c = code; return true; }
void scanWifi() { std::lock_guard<std::mutex> g(mx); scanWanted = true; st.scanning = true; }

static std::string sendUsb(const std::string& file, bool sd, world::Progress* p, bool fw = false) {
  FILE* f = fopen(file.c_str(), "rb");
  if (!f) return "Could not read " + file;
  struct stat s; fstat(fileno(f), &s);
  std::string l, name = platform::fileName(file), err;
  std::string c = fw ? "update " + std::to_string(s.st_size) + "\n" : "put " + std::to_string(s.st_size) + (sd ? " 1 " : " 0 ") + name + "\n";
  if (!tty.isOpen() || !writeAll(c.data(), c.size()) || !readLine(l, 5000)) err = "The device did not answer";
  else if (l != "GO") err = l.compare(0, 4, "ERR ") ? "The device refused the file" : l.substr(4);
  std::vector<uint8_t> b(8196);
  size_t left = (size_t)s.st_size;
  while (err.empty() && left) {
    size_t n = std::min<size_t>(left, 8192);
    if (fread(b.data(), 1, n, f) != n) { err = "Could not read the file"; break; }
    uint32_t crc = (uint32_t)crc32(0, b.data(), (uInt)n);
    memcpy(&b[n], &crc, 4);
    for (int t = 0;; t++) {
      if (!writeAll(b.data(), n + 4) || !readLine(l, 15000)) { err = "The USB connection dropped"; closeUsb(); break; }
      if (l == "ACK" || l == "OK") { left -= n; if (p) p->done += n; break; }
      if (l.compare(0, 4, "ERR ") == 0) { err = l.substr(4); break; }
      if (l != "NAK" || t > 8) { err = "The transfer was corrupted"; break; }
    }
    if (p && p->cancel && left && err.empty()) { err = "Cancelled"; closeUsb(); std::this_thread::sleep_for(std::chrono::milliseconds(6500)); }  // device drops the partial file
  }
  fclose(f);
  return err;
}
void sendFiles(std::vector<std::string> files, bool sd, world::Progress* p, Done done) {
  push([=] {
    std::string e;
    for (auto& f : files) {
      if (tty.isOpen()) e = sendUsb(f, sd, p);
      else if (state().link == DevState::Wifi) {
        std::string b; auto o = opt(); o.file = f; o.timeout = 40;
        uint64_t base = p ? p->done.load() : 0;
        if (p) { o.cancel = &p->cancel; o.sent = [=](uint64_t n) { p->done = base + n; }; }
        long s = http::request(url("/api/upload?name=" + http::encode(platform::fileName(f)) + "&sd=" + (sd ? "1" : "0")), b, o);
        if (s != 200) e = p && p->cancel ? "Cancelled" : httpError(s, b);
      } else e = "The device is not connected";
      if (!e.empty()) break;
    }
    refreshFiles();
    done(e);
  });
}
void fetch(const std::string& path, const std::string& to, Done done) {
  push([=] {
    std::string b, l, e;
    if (tty.isOpen()) {
      long n = 0; unsigned long crc = 0;
      std::string c = "get " + path + "\n";
      if (!writeAll(c.data(), c.size()) || !readLine(l, 4000)) e = "The device did not answer";
      else if (sscanf(l.c_str(), "FILE %ld", &n) != 1) e = l.size() > 4 ? l.substr(4) : "The device refused";
      else {
        b.resize(n);
        if (!readAll(b.data(), n, 4000)) { e = "The USB connection dropped"; closeUsb(); }
        else { while (readLine(l, 3000) && l != "OK") sscanf(l.c_str(), "CRC %lx", &crc); if (crc != crc32(0, (const Bytef*)b.data(), (uInt)n)) e = "The trail arrived damaged. Try again"; }
      }
    } else { long s = http::request(url("/api/file?path=" + http::encode(path)), b, opt()); if (s != 200) e = httpError(s, b); }
    if (e.empty()) { FILE* f = fopen(to.c_str(), "wb"); if (!f || fwrite(b.data(), 1, b.size(), f) != b.size()) e = "Could not save the file"; if (f && fclose(f)) e = "Could not save the file"; }
    done(e);
  });
}
void remove(const std::string& path, Done done) {
  push([=] {
    std::string e;
    if (tty.isOpen()) e = command("rm " + path);
    else { std::string b; auto o = opt(); o.method = "DELETE"; long s = http::request(url("/api/file?path=" + http::encode(path)), b, o); if (s != 200) e = httpError(s, b); }
    refreshFiles();
    done(e);
  });
}
void setLayers(int hide, bool contours, bool relief, Done done) {
  push([=] {
    std::string e, b, h = std::to_string(hide), k = contours ? "1" : "0", r = relief ? "1" : "0";
    if (tty.isOpen()) e = command("layers " + h + " " + k + " " + r);
    else { auto o = opt(); o.method = "POST"; long s = http::request(url("/api/layers?hide=" + h + "&contours=" + k + "&relief=" + r), b, o); if (s != 200) e = httpError(s, b); }
    if (e.empty()) { std::lock_guard<std::mutex> g(mx); st.hide = hide; st.contours = contours; st.relief = relief; }
    done(e);
  });
}
void setTheme(int id, Done done) {
  push([=] {
    std::string e, b;
    if (tty.isOpen()) e = command("theme " + std::to_string(id));
    else { auto o = opt(); o.method = "POST"; long s = http::request(url("/api/theme?id=" + std::to_string(id)), b, o); if (s != 200) e = httpError(s, b); }
    if (e.empty()) { std::lock_guard<std::mutex> g(mx); st.theme = id; }
    done(e);
  });
}
void update(std::shared_ptr<flash::Firmware> fw, bool cable, const std::string& temp, world::Progress* p, Done done) {
  push([=] {
    std::string e, before = state().slot, r;
    const bool usb = cable || tty.isOpen();
    if (cable) {
      auto v = serial::ports();
      std::string port = tty.isOpen() ? portName : v.size() == 1 ? v[0] : "";
      closeUsb();
      if (port.empty()) e = v.empty() ? "Plug the device in with a USB cable" : "More than one board is plugged in. Leave only the Quester device.";
      else e = flash::install(port, *fw, p);
    } else {
      FILE* f = fopen(temp.c_str(), "wb");
      size_t n = fw->image.size() - flash::kAppAt;
      bool ok = f && fwrite(&fw->image[flash::kAppAt], 1, n, f) == n;
      if (f && fclose(f)) ok = false;
      if (p) { p->done = 0; p->total = n; }
      if (!ok) e = "Could not write a temporary file";
      else if (tty.isOpen()) e = sendUsb(temp, false, p, true);
      else {
        std::string b; auto o = opt(); o.file = temp; o.timeout = 40;
        if (p) { o.cancel = &p->cancel; o.sent = [=](uint64_t k) { p->done = k; }; }
        long s = http::request(url("/api/update"), b, o);
        if (s != 200) e = p && p->cancel ? "Cancelled" : s == 404 ? "This version cannot update over Wi-Fi. Install once by cable." : httpError(s, b);
      }
      unlink(temp.c_str());
    }
    if (e.empty()) {  // wait for the restart and see what is really running
      closeUsb();
      std::this_thread::sleep_for(std::chrono::seconds(4));
      e = "The update was sent, but the device has not come back yet. Restart it and check its version.";
      for (int i = 0; i < 25; i++) {
        bool up = usb ? openUsb() && command("info", &r).empty() : http::request(url("/api/status"), r, opt()) == 200;
        Json j = up ? Json::parse(r) : Json();
        if (up && j["trial"].num() != 0) e = "The device restarted but has not confirmed the new version yet. Check its version in a minute.";
        else if (up) {
          readStatus(j, usb ? DevState::Usb : DevState::Wifi);
          bool same = !cable && j["slot"].s == before;
          e = j["fw"].s == fw->version && !same ? "" : "The device went back to its previous version because the new one did not start properly.";
          break;
        }
        std::this_thread::sleep_for(std::chrono::seconds(1));
      }
    }
    refreshFiles();
    done(e);
  });
}
void joinWifi(const std::string& ssid, const std::string& pass, Done done) { push([=] { done(command("wifi " + ssid + "\t" + pass)); }); }
}  // namespace device
