#include "platform.h"
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#endif
namespace platform {
bool writeAt(FILE* f, const void* d, size_t n, uint64_t off) {
#ifdef _WIN32
  OVERLAPPED o{};
  o.Offset = (DWORD)off;
  o.OffsetHigh = (DWORD)(off >> 32);
  DWORD k = 0;
  return WriteFile((HANDLE)_get_osfhandle(_fileno(f)), d, (DWORD)n, &k, &o) && k == n;
#else
  return pwrite(fileno(f), d, n, (off_t)off) == (ssize_t)n;
#endif
}
}
