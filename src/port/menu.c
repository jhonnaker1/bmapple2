/*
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
 * Modified for BMApple2.
 *
 * menu.c - the BMApple2 menu.
 *
 * F10, a gamepad's Home button or Select+Start open it. BMApple2's own
 * settings (network, sound, video, power); everything about the emulated
 * IIgs (disks, the ROM, speed, the machine's settings) is in KEGS's own
 * configuration screen, F4, which this menu opens too. Settings are saved
 * in bmapple2.cfg and used again at the next boot.
 *
 * From BMCoco's menu.c.
 */

#include "defc.h"

#include <stdint.h>

#include "../host.h"
#include "../profiles/profiles.h"
#include "bmapple2.h"
#include "osd.h"

#ifndef BMAPPLE2_VERSION
#define BMAPPLE2_VERSION "dev"
#endif

#define WPA_CONFIG "wpa_supplicant.conf"

/* Something changed that only takes effect after a reboot. */
static int reboot_needed;

/* ---- Settings ---------------------------------------------------------- */

static void save_setting(const char *name, const char *value)
{
	if (!host_option_set(name, value) || !host_options_save())
		osd_message("Cannot save bmapple2.cfg", TRUE);
}

static void save_setting_int(const char *name, int value)
{
	char text[16];
	snprintf(text, sizeof(text), "%d", value);
	save_setting(name, text);
}

static int setting_on(const char *name, int default_value)
{
	const char *value = host_option(name, NULL);
	if (value == NULL || *value == '\0')
		return default_value;
	return strcmp(value, "1") == 0 || strcmp(value, "yes") == 0
	    || strcmp(value, "true") == 0 || strcmp(value, "on") == 0;
}

static unsigned check(int on)
{
	return OSD_ITEM_CHECK | (on ? OSD_ITEM_CHECKED : 0);
}

static void power(int off)
{
	bmapple2_request_power(off);
	bmapple2_idle();
}

/* ---- Video -------------------------------------------------------------- */

static const char *vsync_mode(void)
{
	const char *mode = host_option("vsync", "auto");
	if (strcmp(mode, "on") == 0 || strcmp(mode, "1") == 0)
		return "On";
	if (strcmp(mode, "off") == 0 || strcmp(mode, "0") == 0)
		return "Off";
	return bmapple2_vsync_locked() ? "Auto (locked)" : "Auto (timer)";
}

/* The picture's height as a percentage of the screen's (the scale option):
   less for a TV that cuts off the edges (overscan). From BMCoco. */
static int screen_size(void)
{
	double scale = host_option_double("scale", 1.0);
	if (scale <= 0.1 || scale > 1.0)
		scale = 1.0;
	return (int) (scale * 100.0 + 0.5);
}

static void choose_screen_size(void)
{
	static const char *const choices[] = {
		"100%: fill the screen", "95%", "90%", "85%", "80%", NULL
	};
	static const int sizes[] = {100, 95, 90, 85, 80};
	int size = screen_size(), current = 0, k, i;
	char text[16];
	for (k = 1; k < 5; k++) {
		int d = sizes[k] - size, best = sizes[current] - size;
		if ((d < 0 ? -d : d) < (best < 0 ? -best : best))
			current = k;
	}
	i = osd_choose("Screen Size", choices, current);
	if (i < 0)
		return;
	snprintf(text, sizeof text, "%d.%02d", sizes[i] / 100, sizes[i] % 100);
	save_setting("scale", text);
	bmapple2_video_settings_changed();
}

static void video_menu(void)
{
	enum { V_MONITOR, V_SIZE, V_VSYNC, V_RESOLUTION, V_SHADER, V_CURVATURE, V_SMOOTH,
	       V_ACTIVITY };
	/* The Pi 5 only: its firmware ignores hdmi_mode (from BMA800XL). */
	static const char *const resolutions[] = {"auto", "1920x1080", "1280x720", NULL};
	static const char *const resolution_names[] = {"Auto", "1920x1080", "1280x720", NULL};
	int sel = 0;
	for (;;) {
		const char *res = host_option("resolution", "auto");
		int res_index = 0, n_items, k;
		char size_text[8];
		snprintf(size_text, sizeof size_text, "%d%%", screen_size());
		for (k = 0; resolutions[k] != NULL; k++)
			if (strcmp(res, resolutions[k]) == 0)
				res_index = k;
		struct osd_item items[] = {
			{"Monitor", bmapple2_monitor_name(bmapple2_monitor()), OSD_ITEM_SUBMENU, V_MONITOR},
			{"Screen Size", size_text, OSD_ITEM_SUBMENU, V_SIZE},
			{"Frame Lock", vsync_mode(), OSD_ITEM_SUBMENU, V_VSYNC},
			{"Resolution", resolution_names[res_index], OSD_ITEM_SUBMENU, V_RESOLUTION},
			{"CRT Effect (reboot)", NULL, check(setting_on("crt_shader", FALSE)), V_SHADER},
			{"CRT Curvature (reboot)", NULL, check(setting_on("crt_curvature", FALSE)), V_CURVATURE},
			{"Smooth Scaling (reboot)", NULL, check(setting_on("smooth", FALSE)), V_SMOOTH},
			{"Show Disk Activity", NULL, check(bmapple2_disk_activity()), V_ACTIVITY},
			{"", NULL, OSD_ITEM_LABEL, -1},
			{"If your TV cuts off the edges, make", NULL, OSD_ITEM_LABEL, -1},
			{"the Screen Size smaller.", NULL, OSD_ITEM_LABEL, -1},
		};
		int chosen, i;
		n_items = sizeof(items) / sizeof(items[0]);
		if (!host_display_resolution_choice()) {
			/* Resolution is only for the Pi 5 (with video_driver=kms). */
			for (k = 3; k < n_items - 1; k++)
				items[k] = items[k + 1];
			n_items--;
		}
		chosen = osd_menu("Video", items, n_items, &sel);
		switch (chosen) {
		case V_SIZE:
			choose_screen_size();
			break;
		case V_ACTIVITY:
			save_setting("disk_activity", bmapple2_disk_activity() ? "0" : "1");
			bmapple2_set_disk_activity(!bmapple2_disk_activity());
			break;
		case V_RESOLUTION:
			i = osd_choose("Resolution", resolution_names, res_index);
			if (i >= 0 && i != res_index) {
				save_setting("resolution", resolutions[i]);
				bmapple2_display_mode_changed();
			}
			break;
		case V_CURVATURE:
			save_setting("crt_curvature", setting_on("crt_curvature", FALSE) ? "0" : "1");
			reboot_needed = TRUE;
			break;
		case V_MONITOR: {
			const char *names[BMAPPLE2_MONITORS + 1];
			int m;
			for (m = 0; m < BMAPPLE2_MONITORS; m++)
				names[m] = bmapple2_monitor_name(m);
			names[BMAPPLE2_MONITORS] = NULL;
			m = osd_choose("Monitor", names, bmapple2_monitor());
			if (m >= 0)
				bmapple2_set_monitor(m);
			break;
		}
		case V_VSYNC: {
			static const char *const choices[] = {
				"Automatic", "On: follow the display", "Off: keep exact time", NULL
			};
			static const char *const values[] = {"auto", "on", "off"};
			const char *mode = host_option("vsync", "auto");
			int current = strcmp(mode, "on") == 0 ? 1 : strcmp(mode, "off") == 0 ? 2 : 0;
			i = osd_choose("Frame Lock", choices, current);
			if (i >= 0) {
				save_setting("vsync", values[i]);
				bmapple2_video_settings_changed();
			}
			break;
		}
		case V_SHADER:
			save_setting("crt_shader", setting_on("crt_shader", FALSE) ? "0" : "1");
			reboot_needed = TRUE;
			break;
		case V_SMOOTH:
			save_setting("smooth", setting_on("smooth", FALSE) ? "0" : "1");
			reboot_needed = TRUE;
			break;
		default:
			return;
		}
	}
}

/* ---- Sound ---------------------------------------------------------------- */

static void sound_menu(void)
{
	enum { S_VOLUME, S_OUTPUT };
	static const char *const volumes[] = {
		"100%", "90%", "80%", "70%", "60%", "50%", "40%", "30%", "20%", "10%", "Off", NULL
	};
	static const char *const outputs[] = {"auto", "hdmi", "analog"};
	static const char *const output_names[] = {"Automatic", "HDMI", "Headphone jack", NULL};
	int sel = 0;
	for (;;) {
		const char *out = host_option("audio_out", "auto");
		int out_index = strcmp(out, "hdmi") == 0 ? 1
		                : strcmp(out, "analog") == 0 || strcmp(out, "headphones") == 0 ? 2 : 0;
		char volume[8];
		struct osd_item items[] = {
			{"Volume", volume, OSD_ITEM_SUBMENU, S_VOLUME},
			{"Output (reboot)", output_names[out_index], OSD_ITEM_SUBMENU, S_OUTPUT},
			{"", NULL, OSD_ITEM_LABEL, -1},
			{"On a IIgs, its Control Panel", NULL, OSD_ITEM_LABEL, -1},
			{"(Ctrl+Cmd+Esc) sets a volume too.", NULL, OSD_ITEM_LABEL, -1},
		};
		int chosen, i;
		if (bmapple2_volume() == 0)
			snprintf(volume, sizeof volume, "Off");
		else
			snprintf(volume, sizeof volume, "%d%%", bmapple2_volume());
		chosen = osd_menu("Sound", items, sizeof(items) / sizeof(items[0]), &sel);
		if (chosen == S_VOLUME) {
			i = osd_choose("Volume", volumes, (100 - bmapple2_volume() + 5) / 10);
			if (i >= 0)
				bmapple2_set_volume(100 - i * 10);
			continue;
		}
		if (chosen != S_OUTPUT)
			return;
		i = osd_choose("Sound Output", output_names, out_index);
		if (i >= 0 && i != out_index) {
			save_setting("audio_out", outputs[i]);
			reboot_needed = TRUE;
		}
	}
}

/* ---- Network --------------------------------------------------------------- */

/* The time zones offered: every whole hour from UTC-12 to UTC+14, and the
   zones a half or three quarters of an hour off (Newfoundland, India,
   Nepal, Myanmar, central Australia, the Chatham Islands...), in minutes
   east of UTC (the timezone option). */
static const int time_zones[] = {
	-720, -660, -600, -570, -540, -480, -420, -360, -300, -240, -210, -180,
	-120, -60, 0, 60, 120, 180, 210, 240, 270, 300, 330, 345, 360, 390, 420,
	480, 525, 540, 570, 600, 630, 660, 720, 765, 780, 840,
};
#define TIME_ZONES ((int) (sizeof time_zones / sizeof time_zones[0]))

/* "UTC", "UTC+10" or "UTC+5:30". */
static void time_zone_name(char *text, size_t size, int minutes)
{
	int a = minutes < 0 ? -minutes : minutes;
	if (minutes == 0)
		snprintf(text, size, "UTC");
	else if (a % 60 == 0)
		snprintf(text, size, "UTC%c%d", minutes < 0 ? '-' : '+', a / 60);
	else
		snprintf(text, size, "UTC%c%d:%02d", minutes < 0 ? '-' : '+', a / 60, a % 60);
}

/* The Wi-Fi network: its name, and its password (8 to 63 characters,
   written in quotes) or a key worked out from it (64 hex digits, written
   as they are: wifi_psk_raw), as wpa_supplicant.conf has them. */
static char wifi_ssid[33], wifi_psk[65], wifi_country[3];
static int wifi_psk_raw;

static void wpa_path(char *path, size_t size)
{
	const char *root = bmapple2_sd_root();
	size_t len = strlen(root);
	snprintf(path, size, "%s%s%s", root, len > 0 && root[len - 1] == '/' ? "" : "/", WPA_CONFIG);
}

/* A value from wpa_supplicant.conf: in quotes up to the last one on the
   line, as wpa_supplicant reads it (so a password may have a " in it), or
   up to the end of the line. Returns whether it was in quotes. */
static int copy_quoted(char *dst, size_t size, const char *src)
{
	const char *end = src + strcspn(src, "\r\n");
	int quoted = FALSE;
	if (*src == '"') {
		const char *last;
		src++;
		for (last = end; last > src && last[-1] != '"'; last--)
			;
		if (last > src) {
			end = last - 1;
			quoted = TRUE;
		}
	} else {
		while (end > src && (end[-1] == ' ' || end[-1] == '\t'))
			end--;
	}
	if ((size_t) (end - src) >= size)
		end = src + size - 1;
	memcpy(dst, src, end - src);
	dst[end - src] = '\0';
	return quoted;
}

static void read_wifi_config(void)
{
	char path[256], line[160];
	FILE *f;
	wifi_ssid[0] = wifi_psk[0] = '\0';
	wifi_psk_raw = FALSE;
	strcpy(wifi_country, "US");
	wpa_path(path, sizeof(path));
	f = fopen(path, "r");
	if (f == NULL)
		return;
	while (fgets(line, sizeof(line), f) != NULL) {
		char *p = line + strspn(line, " \t");
		if (strncmp(p, "country=", 8) == 0)
			copy_quoted(wifi_country, sizeof(wifi_country), p + 8);
		else if (strncmp(p, "ssid=", 5) == 0 && wifi_ssid[0] == '\0')
			copy_quoted(wifi_ssid, sizeof(wifi_ssid), p + 5);
		else if (strncmp(p, "psk=", 4) == 0 && wifi_psk[0] == '\0')
			wifi_psk_raw = !copy_quoted(wifi_psk, sizeof(wifi_psk), p + 4);
	}
	fclose(f);
}

static int write_wifi_config(void)
{
	char path[256];
	FILE *f;
	wpa_path(path, sizeof(path));
	f = fopen(path, "w");
	if (f == NULL)
		return FALSE;
	fprintf(f, "country=%s\n\nnetwork={\n\tssid=\"%s\"\n", wifi_country, wifi_ssid);
	if (wifi_psk[0] != '\0' && wifi_psk_raw)
		fprintf(f, "\tpsk=%s\n\tkey_mgmt=WPA-PSK\n", wifi_psk);
	else if (wifi_psk[0] != '\0')
		fprintf(f, "\tpsk=\"%s\"\n\tkey_mgmt=WPA-PSK\n", wifi_psk);
	else
		fprintf(f, "\tkey_mgmt=NONE\n");
	fprintf(f, "}\n");
	return fclose(f) == 0;
}

static void edit_wifi(const char *title, char *value, size_t size, int secret)
{
	char text[64];
	snprintf(text, sizeof(text), "%s", value);
	if (osd_edit(title, text, size < sizeof(text) ? size : sizeof(text), secret)) {
		snprintf(value, size, "%s", text);
		if (value == wifi_psk)
			wifi_psk_raw = FALSE;     /* typed: a password */
		if (write_wifi_config())
			reboot_needed = TRUE;
		else
			osd_message("Cannot write " WPA_CONFIG, TRUE);
	}
}

static int compare_signal(const void *a, const void *b)
{
	return ((const struct host_wifi_ap *) b)->signal - ((const struct host_wifi_ap *) a)->signal;
}

/* Returns 1 if a network was chosen, 2 if it also needs a password. */
static int scan_wifi(void)
{
	enum { MAX_APS = 20 };
	static struct host_wifi_ap aps[MAX_APS];
	static char signal[MAX_APS][16];
	struct osd_item items[MAX_APS];
	int n, i, sel = 0, chosen;

	osd_message("Scanning for Wi-Fi networks...", FALSE);
	n = host_wifi_scan(aps, MAX_APS);
	if (n < 0) {
		if (osd_confirm("Wi-Fi is Off", "Switch to Wi-Fi and reboot?")) {
			save_setting("network", "wifi");
			power(0);
		}
		return 0;
	}
	if (n == 0) {
		osd_message("No Wi-Fi networks found.", TRUE);
		return 0;
	}
	qsort(aps, n, sizeof(aps[0]), compare_signal);
	for (i = 0; i < n; i++) {
		snprintf(signal[i], sizeof(signal[i]), "%s%d", aps[i].secure ? "* " : "", aps[i].signal);
		items[i] = (struct osd_item){aps[i].ssid, signal[i], 0, i};
	}
	chosen = osd_menu("Choose a Wi-Fi Network", items, n, &sel);
	if (chosen < 0)
		return 0;
	if (!aps[chosen].secure || strcmp(wifi_ssid, aps[chosen].ssid) != 0) {
		wifi_psk[0] = '\0';
		wifi_psk_raw = FALSE;
	}
	snprintf(wifi_ssid, sizeof(wifi_ssid), "%s", aps[chosen].ssid);
	if (!write_wifi_config()) {
		osd_message("Cannot write " WPA_CONFIG, TRUE);
		return 0;
	}
	save_setting("network", "wifi");
	reboot_needed = TRUE;
	return aps[chosen].secure && wifi_psk[0] == '\0' ? 2 : 1;
}

/* The Network page's status line, FujiNet's state and the clock (from
   BMA800XL), brought up to date once a second while the page is shown. */
static char network_status[64], fujinet_text[40], clock_text[32];
static double next_clock_check;

static void clock_status(char *text, size_t size)
{
	int minute;
	unsigned retry;
	enum host_clock_state state = host_clock_status(&minute, &retry);
	if (minute >= 0)
		snprintf(text, size, "%02d:%02d%s", minute / 60, minute % 60,
		         state == HOST_CLOCK_SYNCING ? " (syncing)" : "");
	else if (state == HOST_CLOCK_OFF)
		snprintf(text, size, "Not set");
	else if (state == HOST_CLOCK_IDLE && retry > 0)
		snprintf(text, size, "Not set (retry in %us)", retry);
	else if (state == HOST_CLOCK_SYNCING)
		snprintf(text, size, "Setting...");
	else
		snprintf(text, size, "Not set (waiting)");
}

static int network_page_changed(void)
{
	char status[sizeof(network_status)], fujinet[sizeof(fujinet_text)];
	char clock[sizeof(clock_text)];
	int on = setting_on("fujinet", FALSE);
	int changed;
	if (host_time() < next_clock_check)
		return FALSE;
	next_clock_check = host_time() + 1.0;
	host_network_status(status, sizeof(status));
	clock_status(clock, sizeof(clock));
	if (on == bmapple2_fujinet_enabled())
		bmapple2_fujinet_status(fujinet, sizeof(fujinet));
	else
		snprintf(fujinet, sizeof(fujinet), "%s", on ? "On" : "Off");
	changed = strcmp(status, network_status) != 0 || strcmp(clock, clock_text) != 0
	          || strcmp(fujinet, fujinet_text) != 0;
	strcpy(network_status, status);
	strcpy(clock_text, clock);
	strcpy(fujinet_text, fujinet);
	return changed;
}

static void network_menu(void)
{
	enum { N_DEVICE, N_SCAN, N_SSID, N_PASSWORD, N_COUNTRY, N_WEBUI, N_PIN, N_TIMEZONE, N_FUJINET,
	       N_SYNC, N_REBOOT };
	static const char *const devices[] = {"off", "ethernet", "wifi", NULL};
	static const char *const device_names[] = {"Off", "Ethernet", "Wi-Fi", NULL};
	int sel = 2;
	for (;;) {
		char tz[16];
		const char *net = host_option("network", "off");
		const char *pin = host_option("webui_pin", "");
		int device = strcmp(net, "ethernet") == 0 ? 1 : strcmp(net, "wifi") == 0 ? 2 : 0;
		int minutes = host_option_int("timezone", 0);
		int chosen, i;

		read_wifi_config();
		next_clock_check = 0;
		network_page_changed();
		time_zone_name(tz, sizeof(tz), minutes);
		{
			struct osd_item items[] = {
				{network_status, NULL, OSD_ITEM_LABEL, -1},
				{"", NULL, OSD_ITEM_LABEL, -1},
				{"Network", device_names[device], OSD_ITEM_SUBMENU, N_DEVICE},
				{"Scan for Wi-Fi Networks", NULL, OSD_ITEM_SUBMENU, N_SCAN},
				{"Wi-Fi Network", wifi_ssid[0] ? wifi_ssid : "(none)", OSD_ITEM_SUBMENU, N_SSID},
				{"Wi-Fi Password", wifi_psk[0] ? "********" : "(none)", OSD_ITEM_SUBMENU, N_PASSWORD},
				{"Wi-Fi Country", wifi_country, OSD_ITEM_SUBMENU, N_COUNTRY},
				{"Web UI", NULL, check(setting_on("webui", TRUE)), N_WEBUI},
				{"Web UI PIN", pin[0] ? pin : "(none)", OSD_ITEM_SUBMENU, N_PIN},
				{"Time Zone", tz, OSD_ITEM_SUBMENU, N_TIMEZONE},
				{"FujiNet", fujinet_text, OSD_ITEM_SUBMENU, N_FUJINET},
				{"Clock", clock_text, OSD_ITEM_LABEL, -1},
				{"Sync Time Now", NULL, 0, N_SYNC},
				{"", NULL, OSD_ITEM_LABEL, -1},
				{"Changes apply after a reboot.", NULL, OSD_ITEM_LABEL, -1},
				{"Reboot Now", NULL, 0, N_REBOOT},
			};
			osd_menu_refresh(network_page_changed);
			chosen = osd_menu("Network", items, sizeof(items) / sizeof(items[0]), &sel);
			osd_menu_refresh(NULL);
		}
		switch (chosen) {
		case N_DEVICE:
			i = osd_choose("Network", device_names, device);
			if (i >= 0 && i != device) {
				save_setting("network", devices[i]);
				reboot_needed = TRUE;
			}
			break;
		case N_SCAN:
			if (scan_wifi() == 2) {
				wifi_psk[0] = '\0';
				edit_wifi("Wi-Fi Password", wifi_psk, sizeof(wifi_psk), TRUE);
			}
			break;
		case N_SSID:
			edit_wifi("Wi-Fi Network Name", wifi_ssid, sizeof(wifi_ssid), FALSE);
			break;
		case N_PASSWORD:
			wifi_psk[0] = '\0';
			edit_wifi("Wi-Fi Password (blank: none)", wifi_psk, sizeof(wifi_psk), TRUE);
			break;
		case N_COUNTRY:
			edit_wifi("Two Letter Country Code", wifi_country, sizeof(wifi_country), FALSE);
			break;
		case N_WEBUI:
			save_setting("webui", setting_on("webui", TRUE) ? "0" : "1");
			reboot_needed = TRUE;
			break;
		case N_PIN: {
			char text[9];
			snprintf(text, sizeof(text), "%s", pin);
			if (osd_edit("Web UI PIN (blank: none)", text, sizeof(text), FALSE)) {
				save_setting("webui_pin", text);
				reboot_needed = TRUE;
			}
			break;
		}
		case N_TIMEZONE: {
			static char labels[TIME_ZONES][12];
			static const char *zones[TIME_ZONES + 1];
			int z, current = -1, utc = 0;
			for (z = 0; z < TIME_ZONES; z++) {
				time_zone_name(labels[z], sizeof(labels[0]), time_zones[z]);
				zones[z] = labels[z];
				if (time_zones[z] == 0)
					utc = z;
				if (time_zones[z] == minutes)
					current = z;
			}
			if (current < 0)
				current = utc;   /* an offset of its own in cmdline.txt */
			zones[TIME_ZONES] = NULL;
			z = osd_choose("Time Zone", zones, current);
			if (z >= 0 && time_zones[z] != minutes) {
				save_setting_int("timezone", time_zones[z]);
				reboot_needed = TRUE;
			}
			break;
		}
		case N_FUJINET: {
			static const char *const off_on[] = {"Off", "On", NULL};
			int on = setting_on("fujinet", FALSE);
			i = osd_choose("FujiNet", off_on, on);
			if (i >= 0 && i != on) {
				save_setting("fujinet", i ? "1" : "0");
				reboot_needed = TRUE;
			}
			break;
		}
		case N_SYNC:
			if (strcmp(net, "off") == 0)
				osd_message("The network is off.", TRUE);
			else
				host_clock_sync();
			break;
		case N_REBOOT:
			power(0);
			return;
		default:
			return;
		}
	}
}

/* ---- Information ----------------------------------------------------------- */

extern const char g_kegs_version_str[];   /* sim65816.c */

static void about(void)
{
	char text[640], status[64];
	const char *rom = bmapple2_rom_file();
	int w, h;
	host_display_size(&w, &h);
	host_network_status(status, sizeof(status));
	snprintf(text, sizeof(text),
	         "BMApple2 " BMAPPLE2_VERSION "\n"
	         "Bare metal Apple IIgs and IIe\n"
	         "emulator "
	         "for the Raspberry Pi.\n\n"
	         "Emulation: KEGS %s\n"
	         "by Kent Dickey (GPL 3).\n"
	         "Based on BMCoco, BMA800XL and BMC64.\n\n"
	         "Machine: %s\n"
	         "ROM: %s\n"
	         "Display: %dx%d %.2f Hz\n"
	         "Frames: %.2f Hz, %s\n"
	         "Network: %s",
	         g_kegs_version_str, bmapple2_machine_name(bmapple2_machine()),
	         rom ? rom : "(none)", w, h, bmapple2_refresh_rate(), VBL_RATE,
	         bmapple2_vsync_locked() ? "locked to display" : "timer paced", status);
	osd_info("About BMApple2", text);
}

static void offer_reboot(void)
{
	if (osd_confirm("Reboot?", "Settings changed that need a reboot. Reboot now?"))
		power(0);
}

/* ---- Machine ------------------------------------------------------------------ */

/* The machines there are ROMs for; choosing one starts it. Returns
   whether another was started (the menu then closes). */
static int machine_menu(void)
{
	char names[BMAPPLE2_MACHINES][48];
	const char *choices[BMAPPLE2_MACHINES + 1];
	int m;
	for (m = 0; m < BMAPPLE2_MACHINES; m++) {
		snprintf(names[m], sizeof names[m], "%s%s", bmapple2_machine_name(m),
		         bmapple2_machine_available(m) ? "" : " (no ROM)");
		choices[m] = names[m];
	}
	choices[BMAPPLE2_MACHINES] = NULL;
	m = osd_choose("Machine", choices, bmapple2_machine() < 0 ? 0 : bmapple2_machine());
	if (m < 0 || m == bmapple2_machine())
		return FALSE;
	if (!bmapple2_machine_available(m)) {
		osd_message("There is no ROM for that machine in the roms folder (see roms/ROMS.txt).", TRUE);
		return FALSE;
	}
	bmapple2_set_machine(m);
	return bmapple2_machine() == m;
}

/* ---- Main menu ---------------------------------------------------------------- */

void bmapple2_menu(void)
{
	enum { M_KEGS, M_RESET, M_RESTART, M_MACHINE, M_VIDEO, M_SOUND, M_NETWORK, M_PROFILES, M_ABOUT,
	       M_REBOOT, M_OFF };
	static int sel = 0;
	char title[48];

	snprintf(title, sizeof(title), "BMApple2 %s", BMAPPLE2_VERSION);
	reboot_needed = FALSE;
	osd_open();
	for (;;) {
		struct osd_item items[] = {
			{"KEGS Settings (F4)", NULL, OSD_ITEM_SUBMENU, M_KEGS},
			{"Reset (Ctrl+F12)", NULL, 0, M_RESET},
			{"Restart (boot again)", NULL, 0, M_RESTART},
			{"", NULL, OSD_ITEM_LABEL, -1},
			{"Machine", bmapple2_machine_name(bmapple2_machine()), OSD_ITEM_SUBMENU, M_MACHINE},
			{"Video", NULL, OSD_ITEM_SUBMENU, M_VIDEO},
			{"Sound", NULL, OSD_ITEM_SUBMENU, M_SOUND},
			{"Network", NULL, OSD_ITEM_SUBMENU, M_NETWORK},
			{"Profiles", profiles_running()->name, OSD_ITEM_SUBMENU, M_PROFILES},
			{"About", NULL, OSD_ITEM_SUBMENU, M_ABOUT},
			{"", NULL, OSD_ITEM_LABEL, -1},
			{"Reboot", NULL, 0, M_REBOOT},
			{"Shut Down", NULL, 0, M_OFF},
			{"", NULL, OSD_ITEM_LABEL, -1},
			{"Disks, speed: KEGS Settings.", NULL, OSD_ITEM_LABEL, -1},
		};
		int chosen = osd_menu(title, items, sizeof(items) / sizeof(items[0]), &sel);
		int leave = FALSE;

		switch (chosen) {
		case M_KEGS: bmapple2_kegs_config(); leave = TRUE; break;
		case M_RESET: do_reset(); leave = TRUE; break;
		case M_RESTART: bmapple2_restart(); leave = TRUE; break;
		case M_MACHINE:
			leave = machine_menu();
			break;
		case M_VIDEO: video_menu(); break;
		case M_SOUND: sound_menu(); break;
		case M_NETWORK: network_menu(); break;
		case M_PROFILES: bmapple2_profiles_menu(); break;
		case M_ABOUT: about(); break;
		case M_REBOOT:
			if (osd_confirm("Reboot", "Reboot BMApple2?"))
				power(0);
			break;
		case M_OFF:
			if (osd_confirm("Shut Down", "Shut down? It's then safe to switch off."))
				power(1);
			break;
		default:
			leave = TRUE;
			break;
		}
		if (leave || osd_closing())
			break;
	}
	if (reboot_needed && !osd_closing())
		offer_reboot();
	osd_close();
}
