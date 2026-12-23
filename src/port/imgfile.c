/*
 * imgfile.c - slot 7's disk images (hard disks), read and written in big
 * pieces. After BMCoco's imgfile.c and BMNeXT's diskcache.c.
 *
 * The Apple reads and writes these images a block of 512 bytes at a time,
 * and the emulator waits for the SD card (or USB stick) each time. A card
 * takes 2 to 3 ms to write one block, and not much more for many in a row.
 * smartport.c calls the functions here for its blocks.
 *
 * - Writes that follow one another are gathered, up to WRITE_SIZE, and
 *   written together: when the next one is elsewhere, when the buffer is
 *   full, when what is in it is to be read, when it is WRITE_DELAY old
 *   (imgfile_tick()), and before the files are synced (once a second, and
 *   before the Pi is switched off or restarted) or the image is closed.
 *   There is one buffer, so writes reach the card in the order they were
 *   made. A write that makes the file longer isn't kept waiting: the card
 *   may be full, which the Apple should be told at once.
 * - A read fetches FETCH_MIN at first, and twice as much each time the
 *   Apple reads on past what was fetched, up to READ_SIZE.
 * - If writing what was gathered fails, the image's next write fails.
 * - KEGS opens and closes the images. One is known here by its file number,
 *   from its first block read or written until it is closed (fswrap.c's
 *   close()). A file can be open twice, as two of its partitions or as one
 *   and the whole image, so what is at the same place in another file is
 *   taken to be the same: written out before a read, and forgotten when it
 *   is written.
 *
 * All of it runs on the emulator's core, but for imgfile_release(), which
 * other cores call too, for files that are never an image's (fswrap.c).
 *
 * This file is part of BMApple2, a bare metal Apple II emulator for the
 * Raspberry Pi. See LICENSE for licensing details.
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include "../host.h"
#include "imgfile.h"

#define BLOCK       512
#define WRITE_SIZE  (32 * 1024)
#define WRITE_DELAY 0.100
#define READ_SIZE   (32 * 1024)
#define FETCH_MIN   (4 * 1024)
#define READERS     4
/* File numbers up to this are kept track of; others are read and written
   directly. */
#define FILES       64

/* A wait this long is logged by itself. */
#define SLOW        0.100

/* The images, by file number, and their sizes. */
static struct image {
	bool open;
	off_t size;
	bool failed;            /* gathered writes were lost */
} images[FILES];

/* What was written and isn't on the card yet: LENGTH bytes at START. */
static struct {
	struct image *image;
	off_t start;
	size_t length;
	double since;
	uint8_t data[WRITE_SIZE] __attribute__((aligned(64)));
} pending;

/* What was read ahead: LENGTH bytes at START; the last fetch was of FETCH. */
static struct reader {
	struct image *image;
	off_t start;
	size_t length, fetch;
	unsigned used;
	bool recent;            /* used since imgfile_expire() */
	uint8_t data[READ_SIZE] __attribute__((aligned(64)));
} readers[READERS];
static unsigned use_count;

/* For the log: what the Apple asked for, and what was done on the card. */
static struct times {
	unsigned count, pieces;
	double total, longest;
} times[2]; /* reads, writes */

static void waited(int write, off_t offset, double start)
{
	struct times *t = &times[write];
	double took = host_time() - start;
	t->pieces++;
	t->total += took;
	if (took > t->longest)
		t->longest = took;
	if (took >= SLOW)
		printf("Hard disk images: a %s at %lld took %d ms\n",
		       write ? "write" : "read", (long long) offset,
		       (int) (took * 1000.0 + 0.5));
}

void imgfile_report(void)
{
	if (times[0].count == 0 && times[1].count == 0 && times[1].pieces == 0)
		return;
	printf("Hard disk images: %u reads in %u pieces, %d ms (longest %.1f), "
	       "%u writes in %u pieces, %d ms (longest %.1f)\n",
	       times[0].count, times[0].pieces, (int) (times[0].total * 1000.0 + 0.5),
	       times[0].longest * 1000.0,
	       times[1].count, times[1].pieces, (int) (times[1].total * 1000.0 + 0.5),
	       times[1].longest * 1000.0);
	memset(times, 0, sizeof times);
}

/* ---- The files ---------------------------------------------------------- */

/* The image with file number FD, met now if it's new; NULL if it can't be. */
static struct image *find(int fd)
{
	struct image *im;
	off_t size;
	if (fd < 0 || fd >= FILES)
		return NULL;
	im = &images[fd];
	if (!im->open) {
		size = lseek(fd, 0, SEEK_END);
		if (size < 0)
			return NULL;
		*im = (struct image) { .open = true, .size = size };
	}
	return im;
}

/* Reads up to SIZE bytes (fewer at the file's end). Returns how many, or
   -1 on an error. */
static ssize_t card_read(struct image *im, off_t offset, uint8_t *data, size_t size)
{
	int fd = (int) (im - images);
	size_t done = 0;
	double start = host_time();
	if (lseek(fd, offset, SEEK_SET) != offset)
		return -1;
	while (done < size) {
		ssize_t n = read(fd, data + done, size - done);
		if (n < 0)
			return -1;
		if (n == 0)
			break;
		done += (size_t) n;
	}
	waited(0, offset, start);
	return (ssize_t) done;
}

static bool card_write(struct image *im, off_t offset, const uint8_t *data, size_t size)
{
	int fd = (int) (im - images);
	size_t done = 0;
	double start = host_time();
	if (lseek(fd, offset, SEEK_SET) != offset)
		return false;
	while (done < size) {
		ssize_t n = write(fd, data + done, size - done);
		if (n <= 0)
			return false;
		done += (size_t) n;
	}
	waited(1, offset, start);
	return true;
}

static bool overlap(off_t a, size_t a_length, off_t b, size_t b_length)
{
	return a < b + (off_t) b_length && b < a + (off_t) a_length;
}

int imgfile_flush(void)
{
	struct image *im = pending.image;
	bool ok;
	if (pending.length == 0)
		return 1;
	ok = card_write(im, pending.start, pending.data, pending.length);
	if (!ok) {
		int i;
		printf("Hard disk images: writing %u bytes at %lld failed: %s\n",
		       (unsigned) pending.length, (long long) pending.start, strerror(errno));
		im->failed = true;
		/* What was read ahead has what the card doesn't. */
		for (i = 0; i < READERS; i++)
			if (readers[i].image == im)
				readers[i].length = 0;
	}
	pending.length = 0;
	pending.image = NULL;
	return ok;
}

void imgfile_tick(void)
{
	if (pending.length > 0 && host_time() - pending.since >= WRITE_DELAY)
		imgfile_flush();
}

/* An image may be changed by others (the web UI). */
void imgfile_expire(void)
{
	int i;
	for (i = 0; i < READERS; i++) {
		if (!readers[i].recent)
			readers[i].length = 0;
		readers[i].recent = false;
	}
}

void imgfile_release(int fd)
{
	int i;
	if (fd < 0 || fd >= FILES || !images[fd].open)
		return;
	if (pending.image == &images[fd])
		imgfile_flush();
	for (i = 0; i < READERS; i++)
		if (readers[i].image == &images[fd]) {
			readers[i].image = NULL;
			readers[i].length = 0;
		}
	/* Its size may change too: it is met again at its next block. */
	images[fd].open = false;
}

/* ---- Writing ------------------------------------------------------------- */

static bool put(struct image *im, off_t offset, const uint8_t *data, size_t size)
{
	int i;
	times[1].count++;

	/* A write after some that were lost: the Apple is told now. */
	if (im->failed) {
		im->failed = false;
		errno = EIO;
		return false;
	}

	if (pending.length > 0 &&
	    (pending.image != im || offset < pending.start ||
	     offset > pending.start + (off_t) pending.length ||
	     offset + (off_t) size > pending.start + WRITE_SIZE ||
	     offset + (off_t) size > im->size)) {
		imgfile_flush();
		if (im->failed) {
			im->failed = false;
			return false;
		}
	}
	if (size > WRITE_SIZE || offset + (off_t) size > im->size) {
		for (i = 0; i < READERS; i++)
			readers[i].length = 0;
		if (!card_write(im, offset, data, size))
			return false;
		if (offset + (off_t) size > im->size)
			im->size = offset + (off_t) size;
		return true;
	}

	/* What was read ahead has to stay what the image holds. */
	for (i = 0; i < READERS; i++) {
		struct reader *r = &readers[i];
		off_t from, to, r_end = r->start + (off_t) r->length;
		if (r->length == 0 || !overlap(r->start, r->length, offset, size))
			continue;
		if (r->image != im) {
			r->length = 0;
			continue;
		}
		from = offset > r->start ? offset : r->start;
		to = offset + (off_t) size < r_end ? offset + (off_t) size : r_end;
		memcpy(r->data + (from - r->start), data + (from - offset), (size_t) (to - from));
	}

	if (pending.length == 0) {
		pending.image = im;
		pending.start = offset;
		pending.since = host_time();
	}
	memcpy(pending.data + (offset - pending.start), data, size);
	if (offset + (off_t) size > pending.start + (off_t) pending.length)
		pending.length = (size_t) (offset + (off_t) size - pending.start);
	if (pending.length == WRITE_SIZE && !imgfile_flush()) {
		im->failed = false;
		return false;
	}
	return true;
}

ssize_t imgfile_write(int fd, const void *data, size_t size, off_t offset)
{
	struct image *im = find(fd);
	if (im == NULL)
		return lseek(fd, offset, SEEK_SET) != offset ? -1 : write(fd, data, size);
	return put(im, offset, data, size) ? (ssize_t) size : -1;
}

/* ---- Reading ------------------------------------------------------------- */

/* Returns how many bytes were read: fewer than SIZE at the file's end, -1 on
   an error. */
static ssize_t get(struct image *im, off_t offset, uint8_t *data, size_t size)
{
	struct reader *r = NULL;
	size_t fetch = FETCH_MIN, want;
	off_t start;
	ssize_t n;
	int i;
	times[0].count++;
	if (offset >= im->size)
		return 0;
	if ((off_t) size > im->size - offset)
		size = (size_t) (im->size - offset);

	for (i = 0; i < READERS; i++) {
		struct reader *c = &readers[i];
		off_t c_end = c->start + (off_t) c->length;
		if (c->image != im || c->length == 0)
			continue;
		if (offset >= c->start && offset + (off_t) size <= c_end) {
			memcpy(data, c->data + (offset - c->start), size);
			c->used = ++use_count;
			c->recent = true;
			return (ssize_t) size;
		}
		/* Reading on past its end: more this time, in its place. */
		if (offset > c->start && offset <= c_end) {
			r = c;
			fetch = c->fetch * 2 <= READ_SIZE ? c->fetch * 2 : READ_SIZE;
		}
	}
	if (r == NULL) {
		r = &readers[0];
		for (i = 0; i < READERS; i++) {
			if (readers[i].length == 0) {
				r = &readers[i];
				break;
			}
			if (readers[i].used < r->used)
				r = &readers[i];
		}
	}

	start = offset - offset % BLOCK;
	want = (size_t) (offset - start) + size;
	if (want > fetch)
		fetch = (want + BLOCK - 1) / BLOCK * BLOCK;
	if (pending.length > 0 &&
	    overlap(pending.start, pending.length, start, fetch))
		imgfile_flush();
	if (fetch > READ_SIZE) {
		return card_read(im, offset, data, size);
	}
	r->length = 0;
	n = card_read(im, start, r->data, fetch);
	if (n < (ssize_t) want) {
		/* Perhaps only what is after it can't be read. */
		n = card_read(im, offset, data, size);
		if (n < (ssize_t) size)
			printf("Hard disk images: reading %u bytes at %lld failed\n",
			       (unsigned) size, (long long) offset);
		return n;
	}
	r->image = im;
	r->start = start;
	r->length = (size_t) n;
	r->fetch = fetch;
	r->used = ++use_count;
	r->recent = true;
	memcpy(data, r->data + (offset - start), size);
	return (ssize_t) size;
}

ssize_t imgfile_read(int fd, void *data, size_t size, off_t offset)
{
	struct image *im = find(fd);
	if (im == NULL)
		return lseek(fd, offset, SEEK_SET) != offset ? -1 : read(fd, data, size);
	return get(im, offset, data, size);
}
