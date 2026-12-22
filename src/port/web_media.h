/*
 * web_media.h - the web UI's disk drive requests, done by the emulator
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
 * Source: BMA800XL's src/port/media_request.h, by way of BMCoco's
 * src/port/web_requests.h.
 *
 * Modified for BMApple2: KEGS's drives, by slot.
 */

#ifndef BMAPPLE2_WEB_MEDIA_H
#define BMAPPLE2_WEB_MEDIA_H

#ifdef __cplusplus
extern "C" {
#endif

/* Slots 5 (3.5") and 6 (5.25") have drives 1 and 2, slot 7 (hard disks)
   1 to 16. */
#define BMAPPLE2_MEDIA_SLOT7_DRIVES 16
#define BMAPPLE2_MEDIA_PATH_MAX 256
/* Requests that can wait at once. */
#define BMAPPLE2_MEDIA_QUEUE 4

/* The disks in the drives, by path as KEGS has them, "" for an empty drive.
   Large: keep it out of a task's stack. */
struct bmapple2_media {
	char slot5[2][BMAPPLE2_MEDIA_PATH_MAX];
	char slot6[2][BMAPPLE2_MEDIA_PATH_MAX];
	char slot7[BMAPPLE2_MEDIA_SLOT7_DRIVES][BMAPPLE2_MEDIA_PATH_MAX];
	int fujinet;    /* FujiNet's devices, before slot 7's drives */
};

/* For the web UI. */

/* Asks the emulator to bring the record of the drives up to date, at the
   end of its current frame or at once while a menu is open. Returns a
   ticket for bmapple2_media_get(). */
unsigned bmapple2_request_media(void);

/* Copies the record. Returns TRUE if it was brought up to date after TICKET
   was asked for, FALSE if that hasn't happened yet: the caller waits and
   tries again, or after a timeout uses the older copy. */
int bmapple2_media_get(unsigned ticket, struct bmapple2_media *media);

/* TRUE for a drive (from 1) that SLOT has. */
int bmapple2_media_drive_valid(int slot, int drive);

/* Queue a disk to put in or take out, without restarting the machine.
   Return FALSE if the drive isn't one, the path is too long or too many are
   already waiting. They are done in the order sent, also while a menu is
   open, without closing it. Whether KEGS could use the file is only seen in
   bmapple2_media_get() afterwards, and in the log. */
int bmapple2_request_disk_insert(int slot, int drive, const char *path);
int bmapple2_request_disk_eject(int slot, int drive);

/* For the emulator. */

/* Does the waiting requests, and brings the record up to date if asked:
   after each frame, and while a menu waits for a key. */
void bmapple2_media_requests(void);

/* Takes the image PATH out of every drive it is in, however its path is
   written there: KEGS only does so when it is written the same way, and an
   image in two drives is written by both. */
void bmapple2_eject_image(const char *path);

#ifdef __cplusplus
}
#endif

#endif
