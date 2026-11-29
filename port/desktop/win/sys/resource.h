/* Windows build of the desktop shell: what the renderer's helpers and glslang take from <sys/resource.h>, the
 * priority of the calling thread (setpriority(PRIO_PROCESS, 0, n): below normal for n > 0, as nice does on Linux). */
#ifndef RE4_DESKTOP_SYS_RESOURCE_H
#define RE4_DESKTOP_SYS_RESOURCE_H

#define PRIO_PROCESS 0
#define PRIO_PGRP 1
#define PRIO_USER 2

#ifdef __cplusplus
extern "C" {
#endif

int setpriority(int which, int who, int prio);
int getpriority(int which, int who);

#ifdef __cplusplus
}
#endif

#endif
