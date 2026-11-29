/* Windows build (llvm-mingw): <fnmatch.h> (runtime/win_posix.cpp): '*', '?' and bracket sets, no flags. */
#ifndef RE4_WIN_FNMATCH_H
#define RE4_WIN_FNMATCH_H

#ifdef __cplusplus
extern "C" {
#endif

#define FNM_NOMATCH 1

int fnmatch(const char* pattern, const char* string, int flags);

#ifdef __cplusplus
}
#endif

#endif
