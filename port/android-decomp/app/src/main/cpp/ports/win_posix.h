// The few POSIX calls of the language-pack code (language_pack.cpp, disc_rvz.cpp) and its PC tool
// (tools/langpack_tool.cpp, langpack_build.cpp) on Windows (MSVC): the Windows build of langpack_tool
// (tools/langpack_tool_windows.cmake). Paths are UTF-8 (the tool's manifest sets the UTF-8 code page). Not used on
// Android or Linux.
#pragma once
#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <string>

typedef long long ssize_t;

#ifndef S_ISDIR
#define S_ISDIR(m) (((m) & _S_IFMT) == _S_IFDIR)
#endif
#ifndef S_ISREG
#define S_ISREG(m) (((m) & _S_IFMT) == _S_IFREG)
#endif
#ifndef O_RDONLY
#define O_RDONLY _O_RDONLY
#endif
#ifndef O_WRONLY
#define O_WRONLY _O_WRONLY
#endif
#ifndef O_CREAT
#define O_CREAT _O_CREAT
#endif
#ifndef O_TRUNC
#define O_TRUNC _O_TRUNC
#endif

// open/close/read/write/unlink/rmdir/getpid/stat/fstat are the C runtime's POSIX names; files open binary
// (_set_fmode(_O_BINARY) in the tool's main); sizes fit (a disc image is 1.4 GB)
#define fseeko _fseeki64
#define ftello _ftelli64
inline int mkdir(const char* path, int) { return _mkdir(path); }
inline int ftruncate(int fd, long long size) { return _chsize_s(fd, size) == 0 ? 0 : -1; }
inline int fsync(int fd) { return _commit(fd); }

// pread: a seek and a read (the tool reads from one thread)
inline ssize_t pread(int fd, void* buf, size_t n, long long at) {
  if (_lseeki64(fd, at, SEEK_SET) < 0) return -1;
  return _read(fd, buf, unsigned(n));
}
inline ssize_t pwrite(int fd, const void* buf, size_t n, long long at) {
  if (_lseeki64(fd, at, SEEK_SET) < 0) return -1;
  return _write(fd, buf, unsigned(n));
}

// opendir/readdir/closedir over FindFirstFile/FindNextFile
struct dirent {
  char d_name[MAX_PATH * 3];
};
struct DIR {
  HANDLE h = INVALID_HANDLE_VALUE;
  WIN32_FIND_DATAW data;
  bool first = true;
  dirent entry;
};
inline DIR* opendir(const char* path) {
  std::string pattern = std::string(path) + "\\*";
  int wn = MultiByteToWideChar(CP_UTF8, 0, pattern.c_str(), -1, nullptr, 0);
  std::wstring w(size_t(wn), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, pattern.c_str(), -1, &w[0], wn);
  DIR* d = new DIR;
  d->h = FindFirstFileW(w.c_str(), &d->data);
  if (d->h == INVALID_HANDLE_VALUE) {
    delete d;
    return nullptr;
  }
  return d;
}
inline dirent* readdir(DIR* d) {
  if (!d->first && !FindNextFileW(d->h, &d->data)) return nullptr;
  d->first = false;
  WideCharToMultiByte(CP_UTF8, 0, d->data.cFileName, -1, d->entry.d_name, int(sizeof(d->entry.d_name)), nullptr,
                      nullptr);
  return &d->entry;
}
inline int closedir(DIR* d) {
  FindClose(d->h);
  delete d;
  return 0;
}

#endif  // _WIN32
