#include "serial.h"
#ifdef _WIN32
#include <windows.h>
#include <setupapi.h>
#include <cstring>
namespace serial {
static const GUID kComPort = {0x86E0D1E0, 0x8089, 0x11D0, {0x9C, 0xE4, 0x08, 0x00, 0x3E, 0x30, 0x1F, 0x73}};
std::vector<std::string> ports() {
  std::vector<std::string> out;
  HDEVINFO all = SetupDiGetClassDevsA(&kComPort, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
  if (all == INVALID_HANDLE_VALUE) return out;
  SP_DEVINFO_DATA d{};
  d.cbSize = sizeof d;
  for (DWORD i = 0; SetupDiEnumDeviceInfo(all, i, &d); i++) {
    char id[512] = {}, name[32] = {};
    if (!SetupDiGetDeviceRegistryPropertyA(all, &d, SPDRP_HARDWAREID, nullptr, (BYTE*)id, sizeof id - 1, nullptr) || !strstr(id, "VID_303A")) continue;
    HKEY k = SetupDiOpenDevRegKey(all, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
    if (k == INVALID_HANDLE_VALUE) continue;
    DWORD n = sizeof name - 1;
    if (RegQueryValueExA(k, "PortName", nullptr, nullptr, (BYTE*)name, &n) == ERROR_SUCCESS && !strncmp(name, "COM", 3)) out.push_back(name);
    RegCloseKey(k);
  }
  SetupDiDestroyDeviceInfoList(all);
  return out;
}
static HANDLE H(long long h) { return (HANDLE)(intptr_t)h; }
bool Port::open(const std::string& name) {
  close();
  HANDLE h = CreateFileA(("\\\\.\\" + name).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DCB c{};
  c.DCBlength = sizeof c;
  GetCommState(h, &c);
  c.BaudRate = 115200; c.ByteSize = 8; c.Parity = NOPARITY; c.StopBits = ONESTOPBIT;
  c.fBinary = TRUE; c.fParity = c.fOutX = c.fInX = c.fOutxCtsFlow = c.fOutxDsrFlow = c.fDsrSensitivity = c.fNull = c.fAbortOnError = FALSE;
  c.fDtrControl = DTR_CONTROL_ENABLE; c.fRtsControl = RTS_CONTROL_ENABLE;
  if (!SetCommState(h, &c)) { CloseHandle(h); return false; }
  SetupComm(h, 65536, 65536);
  h_ = (long long)(intptr_t)h;
  return true;
}
void Port::close() { if (h_ != -1) { PurgeComm(H(h_), PURGE_RXCLEAR | PURGE_TXCLEAR | PURGE_RXABORT | PURGE_TXABORT); CloseHandle(H(h_)); } h_ = -1; }
int Port::read(void* d, size_t n, int ms) {
  COMMTIMEOUTS t{MAXDWORD, MAXDWORD, (DWORD)(ms > 0 ? ms : 1), 0, 5000};  // return as soon as anything is there
  DWORD k = 0;
  if (!SetCommTimeouts(H(h_), &t) || !ReadFile(H(h_), d, (DWORD)n, &k, nullptr)) return -1;
  return (int)k;
}
bool Port::write(const void* d, size_t n, int stallMs) {
  COMMTIMEOUTS t{MAXDWORD, MAXDWORD, 1, 0, (DWORD)stallMs};
  if (!SetCommTimeouts(H(h_), &t)) return false;
  for (auto* p = (const char*)d; n;) { DWORD k = 0; if (!WriteFile(H(h_), p, (DWORD)(n < 4096 ? n : 4096), &k, nullptr) || !k) return false; p += k; n -= k; }
  return true;
}
void Port::dtr(bool on) { EscapeCommFunction(H(h_), on ? SETDTR : CLRDTR); }
void Port::rts(bool on) { EscapeCommFunction(H(h_), on ? SETRTS : CLRRTS); }
}  // namespace serial
#else
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#include <cerrno>
#include <chrono>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/serial/IOSerialKeys.h>
#else
#include <dirent.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#endif
namespace serial {
std::vector<std::string> ports() {
  std::vector<std::string> out;
#ifdef __APPLE__
  io_iterator_t it;
  if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching(kIOSerialBSDServiceValue), &it)) return out;
  while (io_object_t o = IOIteratorNext(it)) {
    auto vid = (CFNumberRef)IORegistryEntrySearchCFProperty(o, kIOServicePlane, CFSTR("idVendor"), kCFAllocatorDefault, kIORegistryIterateRecursively | kIORegistryIterateParents);
    auto path = (CFStringRef)IORegistryEntryCreateCFProperty(o, CFSTR(kIOCalloutDeviceKey), kCFAllocatorDefault, 0);
    int v = 0; char p[256];
    if (vid) { CFNumberGetValue(vid, kCFNumberIntType, &v); CFRelease(vid); }
    if (path) { if (v == 0x303A && CFStringGetCString(path, p, sizeof p, kCFStringEncodingUTF8)) out.push_back(p); CFRelease(path); }
    IOObjectRelease(o);
  }
  IOObjectRelease(it);
#else
  DIR* d = opendir("/sys/class/tty");
  while (dirent* e = d ? readdir(d) : nullptr) {
    if (strncmp(e->d_name, "ttyACM", 6)) continue;
    char v[8] = {};  // device is the USB interface; its parent holds the vendor
    if (FILE* f = fopen((std::string("/sys/class/tty/") + e->d_name + "/device/../idVendor").c_str(), "r")) { if (!fgets(v, sizeof v, f)) v[0] = 0; fclose(f); }
    if (!strncmp(v, "303a", 4)) out.push_back(std::string("/dev/") + e->d_name);
  }
  if (d) closedir(d);
  std::sort(out.begin(), out.end());
#endif
  return out;
}
bool Port::open(const std::string& name) {
  close();
  int fd = ::open(name.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
  if (fd < 0) return false;
  if (ioctl(fd, TIOCEXCL)) { ::close(fd); return false; }
  termios t;
  tcgetattr(fd, &t);
  cfmakeraw(&t);
  t.c_cflag |= CLOCAL | CREAD;
  t.c_cflag &= ~(tcflag_t)HUPCL;
  tcsetattr(fd, TCSANOW, &t);
  h_ = fd;
  return true;
}
void Port::close() { if (h_ != -1) { tcflush((int)h_, TCIOFLUSH); ::close((int)h_); } h_ = -1; }
int Port::read(void* d, size_t n, int ms) {
  pollfd q{(int)h_, POLLIN, 0};
  int r = poll(&q, 1, ms);
  if (r == 0 || (r < 0 && errno == EINTR)) return 0;
  if (r < 0 || (q.revents & (POLLERR | POLLNVAL))) return -1;
  ssize_t k = ::read((int)h_, d, n);
  if (k < 0 && (errno == EAGAIN || errno == EINTR)) return 0;
  return k > 0 ? (int)k : -1;
}
bool Port::write(const void* d, size_t n, int stallMs) {
  auto last = std::chrono::steady_clock::now();
  for (auto* p = (const char*)d; n;) {
    pollfd q{(int)h_, POLLOUT, 0};
    if (poll(&q, 1, stallMs) <= 0 || (q.revents & (POLLERR | POLLHUP | POLLNVAL))) return false;
    ssize_t k = ::write((int)h_, p, n);
    if (k > 0) { p += k; n -= (size_t)k; last = std::chrono::steady_clock::now(); continue; }
    if (k == 0 || (errno != EAGAIN && errno != EINTR) || std::chrono::steady_clock::now() - last > std::chrono::milliseconds(stallMs)) return false;
    usleep(2000);
  }
  return true;
}
static void line(long long h, int bit, bool on) { ioctl((int)h, on ? TIOCMBIS : TIOCMBIC, &bit); }
void Port::dtr(bool on) { line(h_, TIOCM_DTR, on); }
void Port::rts(bool on) { line(h_, TIOCM_RTS, on); }
}  // namespace serial
#endif
