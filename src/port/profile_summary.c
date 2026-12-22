/*
 * profile_summary.c - what a profile sets up, from its bmapple2.cfg and
 * config.kegs.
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
 * Source: BMA800XL's src/port/profile_summary.c.
 *
 * Modified for BMApple2: an Apple setup.
 */

#include "defc.h"

#include <stdio.h>
#include <string.h>

#include "../profiles/profiles.h"
#include "../settings.h"
#include "bmapple2.h"
#include "profile_summary.h"

/* Copies TEXT, cut to fit. */
static void copy(char *out, size_t size, const char *text)
{
	snprintf(out, size, "%s", text);
}

/* The name of the disk a profile has in a drive ("s6d1"), without its
   folder; "" for an empty drive or an ejected disk, which KEGS writes with a
   "#". It puts a partition's name or number before the path (":name:",
   ";1:"), and a folder's size ("@800:"). */
static void read_disk(const char *id, const char *drive, char *out, size_t size)
{
	char path[PROFILES_MAX_PATH_LEN];
	const char *name;
	profiles_read_value(id, KEGS_CONFIG_FILE, drive, path, sizeof(path));
	name = strrchr(path, '/');
	if (path[0] == '#')
		name = "";
	else if (name != NULL)
		name++;
	else
		name = strrchr(path, ':') != NULL ? strrchr(path, ':') + 1 : path;
	copy(out, size, name);
}

void bmapple2_profile_summary(const char *id, ProfileSummary *s)
{
	static const char *const drives[PROFILE_SUMMARY_DISKS] = {
		"s6d1", "s6d2", "s5d1", "s5d2", "s7d1", "s7d2"
	};
	char value[64];
	int i;

	memset(s, 0, sizeof(*s));
	profiles_read_value(id, SETTINGS_FILE, "machine", value, sizeof(value));
	/* With no machine set it is the one the ROMs decide on, which is only
	   known for the profile running. */
	if (strcmp(id, profiles_running()->id) == 0 && bmapple2_machine() >= 0)
		copy(s->machine, sizeof(s->machine), bmapple2_machine_name(bmapple2_machine()));
	else if (value[0] == '\0' || strcmp(value, "auto") == 0)
		copy(s->machine, sizeof(s->machine), "Default machine");
	else
		copy(s->machine, sizeof(s->machine), bmapple2_machine_key_name(value));
	for (i = 0; i < PROFILE_SUMMARY_DISKS; i++)
		read_disk(id, drives[i], s->disk[i], sizeof(s->disk[i]));
	profiles_read_value(id, SETTINGS_FILE, "fujinet", value, sizeof(value));
	if (value[0] != '\0' && strcmp(value, "0") != 0)
		copy(s->fujinet, sizeof(s->fujinet), "On");
	profiles_read_value(id, SETTINGS_FILE, "monitor", value, sizeof(value));
	for (i = 1; i < BMAPPLE2_MONITORS; i++)
		if (strcmp(value, bmapple2_monitor_key(i)) == 0)
			copy(s->monitor, sizeof(s->monitor), bmapple2_monitor_name(i));
}
