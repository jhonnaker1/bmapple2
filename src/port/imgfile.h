/*
 * imgfile.h - slot 7's disk images, read and written in big pieces
 * (imgfile.c).
 *
 * This file is part of BMApple2, a bare metal Apple II emulator for the
 * Raspberry Pi. See LICENSE for licensing details.
 */

#ifndef BMAPPLE2_IMGFILE_H
#define BMAPPLE2_IMGFILE_H

#include <stddef.h>
#include <sys/types.h>

/* As pread() and pwrite(). Returns SIZE, fewer bytes at the file's end, or
   -1. A write may still be waiting to reach the card. */
ssize_t imgfile_read(int fd, void *data, size_t size, off_t offset);
ssize_t imgfile_write(int fd, const void *data, size_t size, off_t offset);

/* Before FD is closed (fswrap.c), or read or written in another way: writes
   out what is waiting, and forgets what was read ahead. Does nothing if FD
   isn't an image's. */
void imgfile_release(int fd);

/* Writes out what is waiting; 0 if that failed. */
int imgfile_flush(void);
/* Often: writes out what has waited long enough. */
void imgfile_tick(void);
/* Once a second: forgets what was read ahead and not used since. */
void imgfile_expire(void);
/* The log's line on how long the Apple waited, if it used these images. */
void imgfile_report(void);

#endif
