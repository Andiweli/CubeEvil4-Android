// Windows build of the desktop shell: the POSIX calls of the renderer's helpers that mingw-w64 lacks (win/sys/).
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "sys/resource.h"

extern "C" int setpriority(int which, int who, int prio) {
  (void)which;
  (void)who;
  const int level = prio > 10 ? THREAD_PRIORITY_LOWEST : prio > 0 ? THREAD_PRIORITY_BELOW_NORMAL
                    : prio < 0 ? THREAD_PRIORITY_ABOVE_NORMAL : THREAD_PRIORITY_NORMAL;
  return SetThreadPriority(GetCurrentThread(), level) ? 0 : -1;
}

extern "C" int getpriority(int which, int who) {
  (void)which;
  (void)who;
  const int level = GetThreadPriority(GetCurrentThread());
  return level < 0 ? 10 : level > 0 ? -5 : 0;
}
#endif
