/*
 * menu_profiles.c - the menu's Profiles page.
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
 * Source: BMA800XL's src/port/menu_profiles.c.
 *
 * Modified for BMApple2: BMApple2's own menus (osd.h), an Apple's
 * summary, and KEGS's config.kegs, which each profile has too.
 */

#include "defc.h"

#include <stdio.h>
#include <string.h>

#include "../profiles/profiles.h"
#include "../settings.h"
#include "bmapple2.h"
#include "osd.h"
#include "profile_summary.h"

#define MAX_LISTED 64
/* A summary line, cut to the menu's width. */
#define LINE_WIDTH 37

static ProfileInfo listed[MAX_LISTED];
static int n_listed;

/* Main and every profile, or with OTHERS_ONLY those that can be deleted:
   not Main and not the running one. */
static void read_list(int others_only)
{
	int n = profiles_list(listed, MAX_LISTED);
	int i;
	n_listed = 0;
	for (i = 0; i < n; i++) {
		if (others_only && (strcmp(listed[i].id, PROFILES_MAIN_ID) == 0
		                    || strcmp(listed[i].id, profiles_running()->id) == 0))
			continue;
		listed[n_listed++] = listed[i];
	}
}

/* Chooses from the list read; returns its index, or -1. */
static int choose_listed(const char *title, int *current)
{
	static struct osd_item items[MAX_LISTED];
	int i;
	for (i = 0; i < n_listed; i++)
		items[i] = (struct osd_item){
			listed[i].name, strcmp(listed[i].id, profiles_running()->id) == 0 ? "*" : NULL,
			OSD_ITEM_SUBMENU, i};
	return osd_menu(title, items, n_listed, current);
}

/* Adds "LABEL: VALUE", cut to the menu's width, when VALUE says something. */
static void add_line(char lines[][LINE_WIDTH + 1], int *n, const char *label, const char *value)
{
	char line[128];
	if (value[0] == '\0')
		return;
	snprintf(line, sizeof line, "%s: %s", label, value);
	line[LINE_WIDTH] = '\0';
	strcpy(lines[(*n)++], line);
}

/* A profile's page: its summary, then ACTION (none when NULL). Returns TRUE
   if ACTION was chosen. */
static int profile_page(const ProfileInfo *info, const char *action)
{
	enum { P_ACTION, P_BACK };
	static const char *const drives[PROFILE_SUMMARY_DISKS] = {
		"Slot 6 drive 1", "Slot 6 drive 2", "Slot 5 drive 1", "Slot 5 drive 2",
		"Slot 7 drive 1", "Slot 7 drive 2"
	};
	static char lines[10][LINE_WIDTH + 1];
	struct osd_item items[13];
	ProfileSummary s;
	int n = 0, i, sel;

	bmapple2_profile_summary(info->id, &s);
	add_line(lines, &n, "Machine", s.machine);
	for (i = 0; i < PROFILE_SUMMARY_DISKS; i++)
		add_line(lines, &n, drives[i], s.disk[i]);
	add_line(lines, &n, "FujiNet", s.fujinet);
	add_line(lines, &n, "Monitor", s.monitor);
	for (i = 0; i < n; i++)
		items[i] = (struct osd_item){lines[i], NULL, OSD_ITEM_LABEL, -1};
	items[n++] = (struct osd_item){"", NULL, OSD_ITEM_LABEL, -1};
	if (action != NULL)
		items[n++] = (struct osd_item){action, NULL, 0, P_ACTION};
	sel = n;
	items[n++] = (struct osd_item){"Back", NULL, 0, P_BACK};
	return osd_menu(info->name, items, n, &sel) == P_ACTION;
}

/* The profile chosen runs from now on: settings are saved as they change,
   so only a reboot is left. */
static void restart_pi(void)
{
	osd_message("Rebooting...", FALSE);
	bmapple2_request_power(0);
	bmapple2_idle();
}

static void select_profile(void)
{
	int current = 0;
	read_list(FALSE);
	for (;;) {
		const ProfileInfo *info;
		int chosen = choose_listed("Select Profile", &current), running;
		if (chosen < 0)
			return;
		info = &listed[chosen];
		running = strcmp(info->id, profiles_running()->id) == 0;
		if (!profile_page(info, running ? NULL : "Switch and Reboot"))
			continue;
		if (profiles_switch_to(info->id) == PROFILES_OK)
			restart_pi();
		else
			osd_message("Cannot switch profile", TRUE);
	}
}

static void new_profile(void)
{
	char name[PROFILES_MAX_NAME_LEN + 1] = "";
	char id[PROFILES_MAX_ID_LEN + 1];
	if (!osd_edit("New Profile Name", name, sizeof name, FALSE) || name[0] == '\0')
		return;
	if (profiles_create(name, id, sizeof id) != PROFILES_OK) {
		osd_message("Cannot create the profile", TRUE);
		return;
	}
	if (!settings_save_to_profile(id) || !bmapple2_save_config_to_profile(id)
	    || profiles_switch_to(id) != PROFILES_OK) {
		profiles_delete(id);
		osd_message("Cannot save the profile's settings", TRUE);
		return;
	}
	restart_pi();
}

static void rename_profile(void)
{
	char name[PROFILES_MAX_NAME_LEN + 1];
	snprintf(name, sizeof name, "%s", profiles_running()->name);
	if (osd_edit("Profile Name", name, sizeof name, FALSE)
	    && profiles_rename(profiles_running()->id, name) != PROFILES_OK)
		osd_message("Cannot rename the profile", TRUE);
}

static void delete_profile(void)
{
	int current = 0;
	read_list(TRUE);
	while (n_listed > 0) {
		char question[80];
		int chosen;
		if (current >= n_listed)
			current = 0;
		chosen = choose_listed("Delete Profile", &current);
		if (chosen < 0)
			return;
		if (!profile_page(&listed[chosen], "Delete This Profile"))
			continue;
		snprintf(question, sizeof question, "Delete %s?", listed[chosen].name);
		if (!osd_confirm("Delete Profile", question))
			continue;
		if (profiles_delete(listed[chosen].id) != PROFILES_OK)
			osd_message("Cannot delete the profile (its folder may hold other files)", TRUE);
		read_list(TRUE);
	}
}

void bmapple2_profiles_menu(void)
{
	enum { P_SELECT, P_NEW, P_RENAME, P_DELETE };
	int sel = 0;
	while (!osd_closing()) {
		struct osd_item items[10];
		int n = 0;
		items[n++] = (struct osd_item){"Select Profile", profiles_running()->name, OSD_ITEM_SUBMENU, P_SELECT};
		items[n++] = (struct osd_item){"New from Current Settings", NULL, 0, P_NEW};
		/* Main keeps its name; only profiles other than Main and the
		   running one can be deleted. */
		if (!profiles_running_is_main())
			items[n++] = (struct osd_item){"Rename Profile", NULL, 0, P_RENAME};
		read_list(TRUE);
		if (n_listed > 0)
			items[n++] = (struct osd_item){"Delete Profile", NULL, OSD_ITEM_SUBMENU, P_DELETE};
		items[n++] = (struct osd_item){"", NULL, OSD_ITEM_LABEL, -1};
		if (profiles_boot_message()[0] != '\0') {
			items[n++] = (struct osd_item){profiles_boot_message(), NULL, OSD_ITEM_LABEL, -1};
			items[n++] = (struct osd_item){"", NULL, OSD_ITEM_LABEL, -1};
		}
		items[n++] = (struct osd_item){"A profile keeps its own settings:", NULL, OSD_ITEM_LABEL, -1};
		items[n++] = (struct osd_item){"machine, disks, speed, monitor...", NULL, OSD_ITEM_LABEL, -1};
		switch (osd_menu("Profiles", items, n, &sel)) {
		case P_SELECT: select_profile(); break;
		case P_NEW: new_profile(); break;
		case P_RENAME: rename_profile(); break;
		case P_DELETE: delete_profile(); break;
		default: return;
		}
	}
}
