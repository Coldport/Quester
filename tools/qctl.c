// USB console client. usage: qctl PORT out.ppm "command" ["command" ...]
// "shot" saves the screen to out.ppm (use %d in the name for several); "wait N" sleeps N ms.
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
static int fd;
static int rd(void* p, size_t n, int ms) { size_t o = 0; while (o < n) { struct pollfd q = {fd, POLLIN, 0}; if (poll(&q, 1, ms) <= 0) return 0; ssize_t k = read(fd, (char*)p + o, n - o); if (k <= 0) return 0; o += k; } return 1; }
static int line(char* b, int n, int ms) { int i = 0; char c; while (rd(&c, 1, ms)) { if (c == '\n') { b[i] = 0; return 1; } if (c != '\r' && i < n - 1) b[i++] = c; } b[i] = 0; return 0; }
int main(int c, char** v) {
  if (c < 4 || (fd = open(v[1], O_RDWR | O_NOCTTY)) < 0) { perror("qctl"); return 1; }
  struct termios t; tcgetattr(fd, &t); cfmakeraw(&t); t.c_cflag |= CLOCAL; tcsetattr(fd, TCSANOW, &t);
  char l[512]; int shots = 0;
  while (line(l, sizeof l, 120)) fprintf(stderr, "| %s\n", l);
  for (int i = 3; i < c; i++) {
    if (!strncmp(v[i], "wait ", 5)) { int ms = atoi(v[i] + 5); usleep(ms * 1000); continue; }
    dprintf(fd, "%s\n", v[i]);
    for (;;) {
      if (!line(l, sizeof l, 8000)) { printf("TIMEOUT after %s\n", v[i]); return 2; }
      int w, h;
      if (sscanf(l, "SHOT %d %d", &w, &h) == 2) {
        unsigned char* p = malloc(w * h * 2); if (!rd(p, w * h * 2, 3000)) { puts("short screenshot"); return 3; }
        char name[300]; snprintf(name, sizeof name, v[2], shots++); FILE* f = fopen(name, "wb"); fprintf(f, "P6 %d %d 255\n", w, h);
        for (int k = 0; k < w * h; k++) { int q = p[2 * k] | p[2 * k + 1] << 8, x = k % w - w / 2, y = k / w - h / 2; if (x * x + y * y > w * w / 4) q = 0x4208; unsigned char o[3] = {(q >> 11) << 3, (q >> 5 & 63) << 2, (q & 31) << 3}; fwrite(o, 1, 3, f); }
        fclose(f); free(p); continue;
      }
      if (!strcmp(l, "END") || !strcmp(l, "OK")) break;
      if (*l) printf("%s\n", l);
      if (!strncmp(l, "ERR", 3)) break;
    }
  }
}
