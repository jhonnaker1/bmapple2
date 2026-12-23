/* Compiled into KEGS's config.c and iwm.c in the simulator: their open(),
   close() and fopen() go through src/port/fswrap.c, which the linker does on the Pi (--wrap). The
   system's headers come first, so that only KEGS's calls are renamed. */
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
int __wrap_close(int fd);
int __wrap_open(const char *path, int flags, ...);
FILE *__wrap_fopen(const char *path, const char *mode);
#define open __wrap_open
#define close __wrap_close
#define fopen __wrap_fopen
