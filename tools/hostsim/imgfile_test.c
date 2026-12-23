/*
 * imgfile_test.c - tests src/port/imgfile.c: reads and writes as the Apple's
 * SmartPort makes them, on two images at once, each read and the images at
 * the end compared with copies in memory; how many reads and writes of the
 * files that took; writes and reads that fail; an image closed; and a file
 * open twice.
 *
 * This file is part of BMApple2, a bare metal Apple II emulator for the
 * Raspberry Pi. See LICENSE for licensing details.
 */

#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

/* Writes of the files fail while fail_writes is set, and reads that end past
   fail_reads_past if that is. */
static int fail_writes;
static off_t fail_reads_past;
static ssize_t test_write(int fd, const void *data, size_t size)
{
	return fail_writes ? -1 : write(fd, data, size);
}
static ssize_t test_read(int fd, void *data, size_t size)
{
	if (fail_reads_past && lseek(fd, 0, SEEK_CUR) + (off_t) size > fail_reads_past)
		return -1;
	return read(fd, data, size);
}
#define write(fd, data, size) test_write(fd, data, size)
#define read(fd, data, size) test_read(fd, data, size)
#include "../../src/port/imgfile.c"
#undef write
#undef read

static double now;
double host_time(void) { return now; }

static int failures;
static void check(int ok, const char *what)
{
	printf("%s  imgfile: %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok)
		failures++;
}

/* A .2mg's header is 64 bytes, so the second image's blocks start there. */
#define SIZE (2 * 1024 * 1024 + 64)
#define GROWN (SIZE + 64 * 1024)
static uint8_t copy[2][GROWN], buffer[GROWN];
static off_t length[2] = { SIZE, SIZE };
static const char *const names[2] = { "image0.tmp", "image1.tmp" };

static int file_is_copy(int i)
{
	FILE *f = fopen(names[i], "rb");
	size_t n = f ? fread(buffer, 1, sizeof buffer, f) : 0;
	if (f)
		fclose(f);
	return n == (size_t) length[i] && memcmp(buffer, copy[i], n) == 0;
}

int main(void)
{
	uint8_t block[512];
	int fd[2], i, k, ok, twice;
	unsigned step;
	srand(1);
	for (i = 0; i < 2; i++) {
		FILE *f = fopen(names[i], "wb");
		for (k = 0; k < SIZE; k++)
			copy[i][k] = (uint8_t) rand();
		if (f == NULL || fwrite(copy[i], 1, SIZE, f) != SIZE || fclose(f) != 0)
			return 1;
		fd[i] = open(names[i], O_RDWR);
		if (fd[i] < 0 || fd[i] >= FILES)
			return 1;
	}

	/* One after another: few reads and writes of the file. */
	for (ok = 1, k = 0; k < 256; k++)
		ok &= imgfile_read(fd[0], block, 512, k * 512) == 512
		      && memcmp(block, copy[0] + k * 512, 512) == 0;
	check(ok && times[0].pieces <= 8, "256 blocks read in order in 8 pieces or fewer");
	for (ok = 1, k = 0; k < 256; k++) {
		memset(copy[0] + k * 512, k, 512);
		ok &= imgfile_write(fd[0], copy[0] + k * 512, 512, k * 512) == 512;
	}
	check(ok && times[1].pieces == 4, "256 blocks written in order in 4 pieces");

	/* Gathered writes don't wait longer than WRITE_DELAY. */
	memset(copy[0] + 2500 * 512, 9, 512);
	imgfile_write(fd[0], copy[0] + 2500 * 512, 512, 2500 * 512);
	imgfile_tick();
	ok = !file_is_copy(0);
	now += WRITE_DELAY;
	imgfile_tick();
	check(ok && file_is_copy(0), "a write reaches the file a tenth of a second later");

	/* Anything, anywhere: runs of blocks, past the end now and then. */
	for (ok = 1, step = 0; step < 200000 && ok; step++) {
		static off_t at[2];
		i = rand() % 2;
		if (rand() % 8 == 0)
			at[i] = (off_t) (rand() % (SIZE / 512)) * 512 + (i ? 64 : 0);
		if (rand() % 4000 == 0 && length[i] + 512 <= GROWN)
			at[i] = length[i];
		if (rand() % 3 == 0 && at[i] + 512 <= GROWN) {
			memset(block, rand(), 512);
			memcpy(copy[i] + at[i], block, 512);
			ok = imgfile_write(fd[i], block, 512, at[i]) == 512;
			if (at[i] + 512 > length[i])
				length[i] = at[i] + 512;
		} else {
			off_t want = length[i] - at[i];
			want = want < 0 ? 0 : want > 512 ? 512 : want;
			ok = imgfile_read(fd[i], block, 512, at[i]) == want
			     && memcmp(block, copy[i] + at[i], (size_t) want) == 0;
		}
		at[i] += 512;
		if (at[i] > length[i])
			at[i] = i ? 64 : 0;
		now += 0.004;
		imgfile_tick();
		if (step % 250 == 0)
			imgfile_expire();
		/* Another way to the file in between, as KEGS's format. */
		if (step % 5000 == 0) {
			imgfile_release(fd[i]);
			ok &= file_is_copy(i);
		}
	}
	check(ok, "200000 reads and writes on two images, each read right");
	check(length[0] > SIZE && length[1] > SIZE, "both images grew");

	/* The card fails: the next write is told, and the one after works. */
	imgfile_flush();
	imgfile_read(fd[0], block, 512, 0);
	memset(block, copy[0][0] + 1, 512);
	ok = imgfile_write(fd[0], block, 512, 0) == 512;
	fail_writes = 1;
	now += 1.0;
	imgfile_tick();
	fail_writes = 0;
	ok &= imgfile_read(fd[0], buffer, 512, 0) == 512 && memcmp(buffer, copy[0], 512) == 0;
	ok &= imgfile_write(fd[1], copy[1] + 64, 512, 64) == 512;
	ok &= imgfile_write(fd[0], copy[0], 512, 0) == -1;
	ok &= imgfile_write(fd[0], copy[0], 512, 0) == 512;
	check(ok, "a failed write is told to that image's next write only");

	/* A block that can't be read fails, and not the one before it. */
	imgfile_release(fd[0]);
	fail_reads_past = 101 * 512;
	ok = imgfile_read(fd[0], block, 512, 100 * 512) == 512
	     && memcmp(block, copy[0] + 100 * 512, 512) == 0
	     && imgfile_read(fd[0], block, 512, 101 * 512) == -1;
	fail_reads_past = 0;
	ok &= imgfile_read(fd[0], block, 512, 101 * 512) == 512
	      && memcmp(block, copy[0] + 101 * 512, 512) == 0;
	check(ok, "a bad block doesn't fail the one before it");

	/* The same file open twice (two partitions, or one and the whole). */
	twice = open(names[0], O_RDWR);
	for (ok = 1, k = 0; k < 2000 && ok; k++) {
		off_t at = (off_t) (rand() % 40) * 512;
		int which = rand() % 2 ? twice : fd[0];
		if (rand() % 2) {
			memset(copy[0] + at, rand(), 512);
			ok = imgfile_write(which, copy[0] + at, 512, at) == 512;
		} else {
			ok = imgfile_read(which, block, 512, at) == 512
			     && memcmp(block, copy[0] + at, 512) == 0;
		}
	}
	check(ok, "a file open twice reads the same either way");
	imgfile_release(twice);
	close(twice);

	/* Closed with a write waiting, and its number given to another file. */
	memset(copy[0] + 512, 0x5a, 512);
	ok = imgfile_write(fd[0], copy[0] + 512, 512, 512) == 512;
	imgfile_release(fd[0]);
	close(fd[0]);
	ok &= file_is_copy(0) && open(names[1], O_RDWR) == fd[0];
	imgfile_flush();
	ok &= imgfile_read(fd[0], block, 512, 512) == 512 && memcmp(block, copy[1] + 512, 512) == 0;
	check(ok, "a write waiting when the image is closed is made");
	imgfile_release(fd[0]);
	close(fd[0]);

	imgfile_release(fd[1]);
	close(fd[1]);
	check(file_is_copy(0) && file_is_copy(1), "the images at the end are right");
	remove(names[0]);
	remove(names[1]);
	return failures != 0;
}
