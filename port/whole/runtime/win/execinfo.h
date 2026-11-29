/* Windows build (llvm-mingw): glibc's <execinfo.h> over RtlCaptureStackBackTrace; names are
 * "library+0xoffset (symbol+0xoffset)" from dladdr (runtime/win_posix.cpp). */
#ifndef RE4_WIN_EXECINFO_H
#define RE4_WIN_EXECINFO_H

#ifdef __cplusplus
extern "C" {
#endif

int backtrace(void** buffer, int size);
char** backtrace_symbols(void* const* buffer, int size);
void backtrace_symbols_fd(void* const* buffer, int size, int fd);

#ifdef __cplusplus
}
#endif

#endif
