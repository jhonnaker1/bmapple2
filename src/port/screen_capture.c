/*
 * screen_capture.c - PNG captures of the Apple's picture.
 *
 * Print Screen, Shift+F10 or the web UI's button saves the picture as KEGS
 * drew it, in the monitor's colours, before the display's scaling, filters
 * and messages, as the next number in the card's screencaptures folder.
 * Files there are never overwritten.
 *
 * From BMAtariST's screen_capture.c, without Hatari. The files' names and
 * the web UI's requests are BMA800XL's. The PNGs are written here, with
 * zlib's deflate: a picture of up to 256 colours has a palette, any other
 * is RGB.
 *
 * This file is part of BMApple2, a bare metal Apple II and IIgs emulator for
 * the Raspberry Pi. See LICENSE for licensing details.
 */

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "zlib.h"

#include "bmapple2.h"
#include "osd.h"
#include "screen_capture.h"

#define CAPTURE_FOLDER "screencaptures"

/* Little is gained by more on pictures like these, and the emulator waits. */
#define COMPRESSION 3

/* ---- PNG ---------------------------------------------------------------------- */

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = v >> 24;
	p[1] = v >> 16;
	p[2] = v >> 8;
	p[3] = v;
}

static int write_chunk(FILE *f, const char *type, const uint8_t *data, uint32_t size)
{
	uint8_t head[8], tail[4];
	uLong crc;
	put32(head, size);
	memcpy(head + 4, type, 4);
	crc = crc32(0, head + 4, 4);
	if (size > 0)
		crc = crc32(crc, data, size);
	put32(tail, crc);
	return fwrite(head, 1, 8, f) == 8
	       && (size == 0 || fwrite(data, 1, size, f) == size)
	       && fwrite(tail, 1, 4, f) == 4;
}

/* The picture's lines as palette indices, each after its filter byte (0).
   Returns the number of colours, or 0 if there are more than 256. */
static int index_picture(const uint32_t *pixels, int w, int h, int pitch,
                         uint8_t *out, uint8_t palette[256 * 3])
{
	enum { SLOTS = 1024 };
	static uint32_t colour[SLOTS];
	static int16_t number[SLOTS];
	uint32_t last = 0xffffffff;
	uint8_t last_index = 0;
	int colours = 0, x, y;

	memset(number, 0xff, sizeof number);
	for (y = 0; y < h; y++, pixels += pitch) {
		*out++ = 0;
		for (x = 0; x < w; x++) {
			uint32_t c = pixels[x] & 0xffffff;
			if (c != last) {
				unsigned slot = (c * 0x9e3779b1u) >> 22;
				while (number[slot] >= 0 && colour[slot] != c)
					slot = (slot + 1) % SLOTS;
				if (number[slot] < 0) {
					if (colours == 256)
						return 0;
					colour[slot] = c;
					number[slot] = colours;
					palette[colours * 3] = c >> 16;
					palette[colours * 3 + 1] = c >> 8;
					palette[colours * 3 + 2] = c;
					colours++;
				}
				last = c;
				last_index = number[slot];
			}
			*out++ = last_index;
		}
	}
	return colours;
}

static void rgb_picture(const uint32_t *pixels, int w, int h, int pitch, uint8_t *out)
{
	int x, y;
	for (y = 0; y < h; y++, pixels += pitch) {
		*out++ = 0;
		for (x = 0; x < w; x++) {
			*out++ = pixels[x] >> 16;
			*out++ = pixels[x] >> 8;
			*out++ = pixels[x];
		}
	}
}

/* Z_SOLO: zlib's own allocator isn't built. */
static voidpf png_zalloc(voidpf opaque, uInt items, uInt size)
{
	(void) opaque;
	return calloc(items, size);
}

static void png_zfree(voidpf opaque, voidpf address)
{
	(void) opaque;
	free(address);
}

/* RAW, compressed; *PACKED_SIZE is its size. NULL if there's no memory. */
static uint8_t *compress_picture(uint8_t *raw, size_t raw_size, size_t *packed_size)
{
	z_stream z;
	uLong bound;
	uint8_t *packed;
	int result;
	memset(&z, 0, sizeof z);
	z.zalloc = png_zalloc;
	z.zfree = png_zfree;
	if (deflateInit(&z, COMPRESSION) != Z_OK)
		return NULL;
	bound = deflateBound(&z, raw_size);
	packed = malloc(bound);
	if (packed == NULL) {
		deflateEnd(&z);
		return NULL;
	}
	z.next_in = raw;
	z.avail_in = raw_size;
	z.next_out = packed;
	z.avail_out = bound;
	result = deflate(&z, Z_FINISH);
	*packed_size = bound - z.avail_out;
	deflateEnd(&z);
	if (result != Z_STREAM_END) {
		free(packed);
		return NULL;
	}
	return packed;
}

static int write_png(FILE *f, const uint32_t *pixels, int w, int h, int pitch)
{
	static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
	/* The pixels are 5/6 as wide as they are high (platform.c). */
	static const uint8_t shape[9] = {0, 0, 0, 6, 0, 0, 0, 5, 0};
	uint8_t header[13], palette[256 * 3];
	size_t line = (size_t) w * 3 + 1, raw_size, packed_size;
	uint8_t *raw = malloc(line * h), *packed = NULL;
	int colours, ok = FALSE;

	if (raw == NULL)
		return FALSE;
	colours = index_picture(pixels, w, h, pitch, raw, palette);
	if (colours > 0) {
		line = (size_t) w + 1;
	} else {
		rgb_picture(pixels, w, h, pitch, raw);
	}
	raw_size = line * h;
	packed = compress_picture(raw, raw_size, &packed_size);
	if (packed != NULL) {
		put32(header, w);
		put32(header + 4, h);
		header[8] = 8;                      /* bits */
		header[9] = colours > 0 ? 3 : 2;    /* palette or RGB */
		header[10] = header[11] = header[12] = 0;
		ok = fwrite(signature, 1, 8, f) == 8
		     && write_chunk(f, "IHDR", header, sizeof header)
		     && write_chunk(f, "pHYs", shape, sizeof shape)
		     && (colours == 0 || write_chunk(f, "PLTE", palette, colours * 3))
		     && write_chunk(f, "IDAT", packed, packed_size)
		     && write_chunk(f, "IEND", NULL, 0);
	}
	free(packed);
	free(raw);
	return ok;
}

/* ---- File names ------------------------------------------------------------- */

/* The end of NAME (up to END) without its extension. */
static const char *without_extension(const char *name, const char *end)
{
	const char *p;
	for (p = end; p > name + 1; p--)
		if (p[-1] == '.')
			return p - 1;
	return end;
}

/* The name of the disk (bmapple2_capture_source()) in lower case letters,
   digits and hyphens; the machine's without one. */
static void make_label(char label[BMAPPLE2_CAPTURE_LABEL_MAX])
{
	const char *path = bmapple2_capture_source();
	const char *base, *end;
	int len = 0, separator = FALSE;

	if (path == NULL)
		path = bmapple2_machine() == BMAPPLE2_IIE ? "apple-iie" : "apple-iigs";
	base = strrchr(path, '/');
	base = base != NULL ? base + 1 : path;
	end = base + strlen(base);
	/* game.dsk.gz: both. */
	if (end - base > 3 && strcasecmp(end - 3, ".gz") == 0)
		end -= 3;
	end = without_extension(base, end);
	for (; base < end; base++) {
		char c = *base;
		if (c >= 'A' && c <= 'Z')
			c += 'a' - 'A';
		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) {
			separator = len > 0;
			continue;
		}
		if (len + separator + 1 >= BMAPPLE2_CAPTURE_LABEL_MAX)
			break;
		if (separator)
			label[len++] = '-';
		label[len++] = c;
		separator = FALSE;
	}
	label[len] = '\0';
	if (len == 0)
		strcpy(label, "apple");
}

/* The number NAME starts with, or 0 if it isn't a capture's. */
static unsigned capture_number(const char *name)
{
	unsigned n = 0;
	int i;
	for (i = 0; i < BMAPPLE2_CAPTURE_NUMBER_WIDTH; i++) {
		if (name[i] < '0' || name[i] > '9')
			return 0;
		n = n * 10 + (name[i] - '0');
	}
	return name[i] == '-' ? n : 0;
}

/* One more than the highest number in the folder, or 0 if it can't be read. */
static unsigned next_number(const char *folder)
{
	unsigned highest = 0;
	struct dirent *e;
	DIR *dir = opendir(folder);
	if (dir == NULL) {
		printf("Screen capture: cannot open %s: %s\n", folder, strerror(errno));
		return 0;
	}
	while ((e = readdir(dir)) != NULL) {
		unsigned n = capture_number(e->d_name);
		if (n > highest)
			highest = n;
	}
	closedir(dir);
	return highest + 1;
}

/* ---- Captures ----------------------------------------------------------------- */

/* Saves the picture; NAME is the file's. */
static int save_capture(char name[BMAPPLE2_CAPTURE_FILENAME_MAX])
{
	char folder[256], path[256 + BMAPPLE2_CAPTURE_FILENAME_MAX];
	char label[BMAPPLE2_CAPTURE_LABEL_MAX];
	uint32_t *pixels;
	unsigned number;
	int w, h, written, closed;
	FILE *f;

	bmapple2_card_path(folder, sizeof folder, CAPTURE_FOLDER, "");
	folder[strlen(folder) - 1] = '\0';   /* the / at the end */
	if (mkdir(folder, 0777) != 0 && errno != EEXIST) {
		printf("Screen capture: cannot create %s: %s\n", folder, strerror(errno));
		return FALSE;
	}
	/* The folder is read each time: the web UI can change it. */
	number = next_number(folder);
	if (number == 0)
		return FALSE;
	if (number > BMAPPLE2_CAPTURE_NUMBER_MAX) {
		printf("Screen capture: no numbers left in %s\n", folder);
		return FALSE;
	}
	make_label(label);
	snprintf(name, BMAPPLE2_CAPTURE_FILENAME_MAX, "%0*u-%s.png",
	         BMAPPLE2_CAPTURE_NUMBER_WIDTH, number, label);
	snprintf(path, sizeof path, "%s/%s", folder, name);
	pixels = bmapple2_capture_picture(&w, &h);
	if (pixels == NULL) {
		printf("Screen capture: no picture\n");
		return FALSE;
	}
	f = fopen(path, "wb");
	if (f == NULL) {
		free(pixels);
		printf("Screen capture: cannot create %s: %s\n", path, strerror(errno));
		return FALSE;
	}
	written = write_png(f, pixels, w, h, w);
	free(pixels);
	closed = fclose(f) == 0;
	if (!written || !closed) {
		printf("Screen capture: cannot write %s\n", path);
		unlink(path);
		return FALSE;
	}
	printf("Screen capture saved: %s\n", path);
	return TRUE;
}

static int key_pending;

void bmapple2_capture_key(void)
{
	key_pending = TRUE;
}

/* The web UI's request, from BMA800XL: it is made and collected on core 0
   and done on the emulator's. */
enum {
	STATE_IDLE, STATE_QUEUED, STATE_SAVING, STATE_SAVED, STATE_FAILED, STATE_ABANDONED
};
static int web_state;
static char web_name[BMAPPLE2_CAPTURE_FILENAME_MAX];

static int change_state(int from, int to)
{
	return __atomic_compare_exchange_n(&web_state, &from, to, 0,
	                                   __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

int bmapple2_request_screen_capture(void)
{
	return change_state(STATE_IDLE, STATE_QUEUED);
}

enum bmapple2_capture_result
bmapple2_screen_capture_result(char name[BMAPPLE2_CAPTURE_FILENAME_MAX], int timeout)
{
	for (;;) {
		int state = __atomic_load_n(&web_state, __ATOMIC_ACQUIRE);
		if (state == STATE_SAVED || state == STATE_FAILED) {
			if (state == STATE_SAVED)
				strcpy(name, web_name);
			__atomic_store_n(&web_state, STATE_IDLE, __ATOMIC_RELEASE);
			return state == STATE_SAVED ? BMAPPLE2_CAPTURE_SAVED
			                            : BMAPPLE2_CAPTURE_FAILED;
		}
		if (!timeout)
			return BMAPPLE2_CAPTURE_PENDING;
		if (state == STATE_IDLE || state == STATE_ABANDONED
		    || (state == STATE_QUEUED && change_state(state, STATE_IDLE))
		    || (state == STATE_SAVING && change_state(state, STATE_ABANDONED)))
			return BMAPPLE2_CAPTURE_TIMED_OUT;
	}
}

void bmapple2_do_captures(void)
{
	char name[BMAPPLE2_CAPTURE_FILENAME_MAX], text[BMAPPLE2_CAPTURE_FILENAME_MAX + 8];
	int web = change_state(STATE_QUEUED, STATE_SAVING), saved;
	if (!web && !key_pending)
		return;
	key_pending = FALSE;
	saved = save_capture(name);
	if (saved)
		snprintf(text, sizeof text, "Saved: %s", name);
	osd_notify(saved ? text : "Screen capture failed");
	if (web) {
		if (saved)
			strcpy(web_name, name);
		/* Given up on meanwhile: nobody collects it. */
		if (!change_state(STATE_SAVING, saved ? STATE_SAVED : STATE_FAILED))
			__atomic_store_n(&web_state, STATE_IDLE, __ATOMIC_RELEASE);
	}
}
