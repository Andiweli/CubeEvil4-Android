// The renderer's pieces that the app's GLES files (gx_gl.cpp) define, for the desktop build, which has Vulkan only:
// the log (to stderr and the shell's log file) and no GL renderer (GxRenderer then stays with Vulkan).
#include "gx_core.h"

#include <cstdarg>
#include <cstdio>
#include <mutex>

extern "C" void re4_desktop_log(const char *tag, const char *text);  // src/main.cpp

namespace re4gx {

void LogTo(const char *tag, const char *fmt, ...) {
  char text[2048];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(text, sizeof(text), fmt, args);
  va_end(args);
  re4_desktop_log(tag, text);
}

std::unique_ptr<GxCore> MakeGlCore() { return nullptr; }

} // namespace re4gx
