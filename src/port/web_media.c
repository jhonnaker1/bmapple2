/*
 * web_media.c - the web UI's disk drive requests, done by the emulator
 * between frames.
 *
 * BMA800XL - A bare metal Atari 800XL emulator for Raspberry Pi
 * Copyright (C) 2026 aminch <https://github.com/aminch>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * Source: BMA800XL's src/port/webui_requests.c (the media queue and
 * record), by way of BMCoco's src/port/web_requests.c.
 *
 * Modified for BMApple2: KEGS's drives, by slot; a request waits for a
 * turning drive to stop.
 */

#include "defc.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "../host.h"
#include "bmapple2.h"
#include "web_media.h"

extern Iwm g_iwm;

/* A disk isn't changed while a drive turns, unless it turns this long. */
#define MOTOR_WAIT 3.0

struct media_request {
	int insert;
	int slot;
	int drive;      /* from 1 */
	char path[BMAPPLE2_MEDIA_PATH_MAX];
};

/* A ring of requests with one writer, the web UI (a Circle task), and one
   reader, the emulator. The counters only go up. */
static struct media_request queue[BMAPPLE2_MEDIA_QUEUE];
static unsigned queued;
static unsigned done;

/* The drives, brought up to date by the emulator when the web UI asks,
   copied out under the lock by the web UI. Tickets count the refreshes
   asked for and done; they only go up. */
static struct bmapple2_media shown;
static int lock;
static unsigned wanted;
static unsigned filled;

int bmapple2_media_drive_valid(int slot, int drive)
{
	return drive >= 1 && (((slot == 5 || slot == 6) && drive <= 2) ||
	                      (slot == 7 && drive <= BMAPPLE2_MEDIA_SLOT7_DRIVES));
}

static int add_request(int insert, int slot, int drive, const char *path)
{
	unsigned n = __atomic_load_n(&queued, __ATOMIC_RELAXED);
	struct media_request *request;

	if (!bmapple2_media_drive_valid(slot, drive) || strlen(path) >= sizeof(request->path))
		return FALSE;
	if (n - __atomic_load_n(&done, __ATOMIC_ACQUIRE) >= BMAPPLE2_MEDIA_QUEUE)
		return FALSE;
	request = &queue[n % BMAPPLE2_MEDIA_QUEUE];
	request->insert = insert;
	request->slot = slot;
	request->drive = drive;
	strcpy(request->path, path);
	__atomic_store_n(&queued, n + 1, __ATOMIC_RELEASE);
	return TRUE;
}

int bmapple2_request_disk_insert(int slot, int drive, const char *path)
{
	return add_request(TRUE, slot, drive, path);
}

int bmapple2_request_disk_eject(int slot, int drive)
{
	return add_request(FALSE, slot, drive, "");
}

static void take_lock(void)
{
	while (__atomic_exchange_n(&lock, 1, __ATOMIC_ACQUIRE))
		;
}

static void release_lock(void)
{
	__atomic_store_n(&lock, 0, __ATOMIC_RELEASE);
}

unsigned bmapple2_request_media(void)
{
	return __atomic_add_fetch(&wanted, 1, __ATOMIC_ACQ_REL);
}

int bmapple2_media_get(unsigned ticket, struct bmapple2_media *media)
{
	int fresh = (int) (__atomic_load_n(&filled, __ATOMIC_ACQUIRE) - ticket) >= 0;
	take_lock();
	*media = shown;
	release_lock();
	return fresh;
}

static void read_drive(char out[BMAPPLE2_MEDIA_PATH_MAX], const Disk *dsk)
{
	if (dsk->fd >= 0 && dsk->name_ptr != NULL)
		snprintf(out, BMAPPLE2_MEDIA_PATH_MAX, "%s", dsk->name_ptr);
}

/* A copy is made off to the side, and the lock only held to put it in. */
static void update_record(void)
{
	static struct bmapple2_media now;
	int i;
	memset(&now, 0, sizeof(now));
	for (i = 0; i < 2; i++) {
		read_drive(now.slot5[i], &g_iwm.drive35[i]);
		read_drive(now.slot6[i], &g_iwm.drive525[i]);
	}
	for (i = 0; i < BMAPPLE2_MEDIA_SLOT7_DRIVES && i < MAX_C7_DISKS; i++)
		read_drive(now.slot7[i], &g_iwm.smartport[i]);
	now.fujinet = bmapple2_fujinet_units();
	take_lock();
	shown = now;
	release_lock();
}

/* PATH from the card's top folder, without its volume: "disks/x.dsk" for
   that, "/disks/x.dsk" and "SD:/disks/x.dsk"; "USB:/x.po" for "/USB:/x.po". */
static const char *plain_path(const char *path)
{
	const char *root = bmapple2_sd_root();
	size_t len = strlen(root);
	if (strncasecmp(path, "SD:", 3) == 0)
		path += 3;
	while (len > 0 && root[len - 1] == '/')
		len--;
	if (len > 0 && strncmp(path, root, len) == 0 && path[len] == '/')
		path += len;
	while (*path == '/' || (path[0] == '.' && path[1] == '/'))
		path++;
	return path;
}

void bmapple2_eject_image(const char *path)
{
	int slot, drive;
	for (slot = 5; slot <= 7; slot++) {
		for (drive = 0; drive < (slot == 7 ? MAX_C7_DISKS : 2); drive++) {
			Disk *dsk = iwm_get_dsk_from_slot_drive(slot, drive);
			if (dsk->fd >= 0 && dsk->name_ptr != NULL &&
			    strcasecmp(plain_path(dsk->name_ptr), plain_path(path)) == 0)
				iwm_eject_disk(dsk);
		}
	}
}

/* Whether the drive in use turns, as iwm_eject_disk() sees it. */
static int drive_turning(void)
{
	word32 state = g_iwm.state;
	return (state & (state & IWM_STATE_C031_APPLE35SEL ? IWM_STATE_MOTOR_ON35
	                                                   : IWM_STATE_MOTOR_ON)) != 0;
}

static void do_request(const struct media_request *request)
{
	if (request->insert) {
		struct stat st;
		printf("Web UI: slot %d drive %d: %s\n", request->slot, request->drive, request->path);
		if (stat(request->path, &st) != 0) {
			printf("Web UI: not found\n");
			return;
		}
		bmapple2_eject_image(request->path);
		insert_disk(request->slot, request->drive - 1, request->path, 0, NULL, -1, 0);
	} else {
		printf("Web UI: slot %d drive %d: ejected\n", request->slot, request->drive);
		iwm_eject_disk_by_num(request->slot, request->drive - 1);
	}
}

void bmapple2_media_requests(void)
{
	static double waiting_since = -1.0;
	unsigned n = done;
	unsigned ticket;

	while (n != __atomic_load_n(&queued, __ATOMIC_ACQUIRE)) {
		if (drive_turning()) {
			double now = host_time();
			if (waiting_since < 0.0)
				waiting_since = now;
			if (now - waiting_since < MOTOR_WAIT)
				break;
		}
		waiting_since = -1.0;
		do_request(&queue[n % BMAPPLE2_MEDIA_QUEUE]);
		__atomic_store_n(&done, ++n, __ATOMIC_RELEASE);
	}
	ticket = __atomic_load_n(&wanted, __ATOMIC_ACQUIRE);
	if (ticket != filled) {
		update_record();
		__atomic_store_n(&filled, ticket, __ATOMIC_RELEASE);
	}
}
