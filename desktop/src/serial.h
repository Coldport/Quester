// A USB serial port, and finding the ones that belong to an Espressif chip. Nothing else is ever opened.
#pragma once
#include <cstddef>
#include <string>
#include <vector>
namespace serial {
std::vector<std::string> ports();
class Port {
 public:
  ~Port() { close(); }
  bool open(const std::string& name);  // exclusive: fails while another program uses it
  void close();
  bool isOpen() const { return h_ != -1; }
  int read(void* d, size_t n, int ms);  // bytes read, 0 when nothing came in time, -1 when the port is gone
  bool write(const void* d, size_t n, int stallMs);  // false after stallMs without progress
  void dtr(bool on);
  void rts(bool on);
 private:
  long long h_ = -1;  // file descriptor or HANDLE
};
}
