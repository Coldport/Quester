#include "http.h"
#include <curl/curl.h>
#include <chrono>
#include <cstdio>
#include <thread>
namespace http {
struct Handle { CURL* c = curl_easy_init(); ~Handle() { curl_easy_cleanup(c); } };
static size_t onData(char* p, size_t s, size_t n, void* u) { ((std::string*)u)->append(p, s * n); return s * n; }
static int onProgress(void* u, curl_off_t, curl_off_t, curl_off_t, curl_off_t up) {
  auto* o = (const Opt*)u;
  if (o->sent && up) o->sent((uint64_t)up);
  return o->cancel && *o->cancel;
}
static thread_local Why last;
Why why() { return last; }
void setWhy(Why w) { last = w; }
long request(const std::string& url, std::string& body, const Opt& o) {
  static const bool init = curl_global_init(CURL_GLOBAL_DEFAULT) == 0;
  (void)init;
  thread_local Handle h;
  CURL* c = h.c;
  curl_easy_reset(c);
  body.clear();
  curl_easy_setopt(c, CURLOPT_URL, url.c_str());
  curl_easy_setopt(c, CURLOPT_USERAGENT, "offline-map-client/1.0");
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 8L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 100L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, (long)o.timeout);
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, onData);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &body);
  curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, onProgress);
  curl_easy_setopt(c, CURLOPT_XFERINFODATA, &o);
  std::string range = std::to_string(o.off) + "-" + std::to_string(o.off + o.len - 1);
  if (o.len) curl_easy_setopt(c, CURLOPT_RANGE, range.c_str());
  curl_slist* hd = nullptr;
  if (!o.key.empty()) hd = curl_slist_append(hd, ("X-Key: " + o.key).c_str());
  FILE* f = nullptr;
  if (!o.file.empty() && (f = fopen(o.file.c_str(), "rb"))) {
    fseek(f, 0, SEEK_END);
    curl_easy_setopt(c, CURLOPT_POST, 1L);
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)ftell(f));
    rewind(f);
    curl_easy_setopt(c, CURLOPT_READDATA, f);
    hd = curl_slist_append(hd, "Content-Type: application/octet-stream");
    hd = curl_slist_append(hd, "Expect:");
  }
  if (!o.method.empty()) curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, o.method.c_str());
  if (hd) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hd);
  long st = 0;
  last = {};
  last.curl = curl_easy_perform(c);
  if (last.curl == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &st);
  else { long os = 0; curl_easy_getinfo(c, CURLINFO_OS_ERRNO, &os); last.os = (int)os; }
  if (getenv("QUESTER_LOG")) if (FILE* g = fopen(getenv("QUESTER_LOG"), "a")) { fprintf(g, "%s http=%ld curl=%d os=%d\n", url.substr(0, url.find('?')).c_str(), st, last.curl, last.os); fclose(g); }  // test hook
  curl_slist_free_all(hd);
  if (f) fclose(f);
  return st;
}
bool get(const std::string& url, std::string& body, const Opt& o) {
  for (int t = 0; t < 4; t++) {
    long s = request(url, body, o);
    if (s == (o.len ? 206 : 200) && (!o.len || body.size() == o.len)) return true;
    if ((o.cancel && *o.cancel) || (s >= 400 && s < 500 && s != 429)) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(300 << t));
  }
  return false;
}
std::string encode(const std::string& s) {
  std::string o; char b[4];
  for (unsigned char c : s) if (isalnum(c) || c == '-' || c == '_' || c == '.') o += (char)c; else { snprintf(b, sizeof b, "%%%02X", c); o += b; }
  return o;
}
}  // namespace http
