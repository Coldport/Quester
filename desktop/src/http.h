#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
namespace http {
struct Opt {
  uint64_t off = 0; uint32_t len = 0;  // len > 0 sends a Range request
  std::string key, method;             // device access code; default method GET
  std::string file;                    // upload body
  std::atomic<bool>* cancel = nullptr;
  std::function<void(uint64_t)> sent;
  int timeout = 30;
};
// Returns the HTTP status, or 0 when the request failed. Connections are reused per thread.
long request(const std::string& url, std::string& body, const Opt& o = {});
struct Why { int curl = 0, os = 0; };  // why the last request on this thread got no answer
Why why();
void setWhy(Why w);
bool get(const std::string& url, std::string& body, const Opt& o = {});  // with retries, 200/206 only
std::string encode(const std::string& s);
}
