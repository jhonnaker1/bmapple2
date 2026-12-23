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
 * host_sim.c - runs the BMApple2 emulator port on a PC for testing.
 *
 * Implements src/host.h with a simulated display, sound output and input,
 * so KEGS and the port in src/port/ can be tested without a Raspberry Pi.
 * Time is virtual: each display refresh advances the clock by one frame of
 * a 60 Hz (or BMAPPLE2_REFRESH Hz) display, so tests run as fast as the PC
 * allows.
 *
 * A script on standard input drives the test, one command per line:
 *
 *   <frame> key <usage> <0|1>     press or release a key (USB HID usage)
 *   <frame> type <text>            type text (US layout, one key per frame)
 *   <frame> pad <n> <bits>         set gamepad n to HOST_PAD_* bits
 *   <frame> axis <n> <x> <y>       gamepad n's analog stick (0-65535, -1 none)
 *   <frame> gpio <port> <bits>     GPIO joystick port to HOST_JOY_* bits
 *   <frame> usb <1-3> <0|1>        pull out or plug in USB stick 1-3 (usb/,
 *                                  usb2/, usb3/)
 *   <frame> ls <dir>               list a folder through src/port/fswrap.c, as
 *                                  KEGS's file browser does on the Pi
 *   <frame> stat <path>            the same for stat(): dir, file or missing
 *   <frame> mouse <dx> <dy> <buttons>  the mouse moves (buttons: bit 0 left)
 *   <frame> shot <file.ppm>        save the visible screen
 *   <frame> audio                  print audio statistics
 *   <frame> webui <reboot|coldstart|capture>  a request from the web UI
 *   <frame> insert <slot> <drive> <file>  a disk put in from the web UI
 *   <frame> eject <slot> <drive>   and one taken out
 *   <frame> drives                 list the drives as the web UI gets them (asks,
 *                                  and logs them on the next frame)
 *   <frame> capture-result [timeout]  what the web UI gets for its capture
 *   <frame> run <path>             the web UI starts a file
 *   <frame> quit                   end the test
 *
 * BMAPPLE2_SIM_CONNECT_FRAMES=N makes background work (the modem's
 * connecting) start N frames late, as a slow server would on the Pi.
 *
 * BMAPPLE2_SIM_RATE=48000 plays the sound at the Pi 4 and 5's HDMI rate
 * (the latency asked for is taken at 44.1 kHz, as there).
 *
 * With BMAPPLE2_LIVE=PORT it runs in real time instead, with no script: the
 * screen, keyboard, gamepads and sound are in a web page at
 * http://127.0.0.1:PORT/ (live.c, live.html). tools/hostsim/live.sh starts it.
 */

#include <errno.h>
#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <poll.h>

#include <dirent.h>
#include <fcntl.h>
#include <stdarg.h>
#include <sys/stat.h>

#include "../../src/host.h"
#include "../../src/port/screen_capture.h"
#include "../../src/port/web_media.h"
#include "../../src/settings.h"
#include "live.h"

/* src/port/fswrap.c is built in, with its __real_ calls going straight to
   the C library (the PC has no --wrap; KEGS's calls don't go through it). */
DIR *__wrap_opendir(const char *path);
struct dirent *__wrap_readdir(DIR *dir);
int __wrap_closedir(DIR *dir);
int __wrap_stat(const char *path, struct stat *st);
int __real_stat(const char *path, struct stat *st) { return stat(path, st); }
int __real_lstat(const char *path, struct stat *st) { return lstat(path, st); }
int __real_open(const char *path, int flags, ...)
{
	int mode = 0;
	if (flags & O_CREAT) {
		va_list ap;
		va_start(ap, flags);
		mode = va_arg(ap, int);
		va_end(ap);
	}
	return open(path, flags, mode);
}
FILE *__real_fopen(const char *path, const char *mode) { return fopen(path, mode); }
DIR *__real_opendir(const char *path) { return opendir(path); }
struct dirent *__real_readdir(DIR *dir) { return readdir(dir); }
int __real_closedir(DIR *dir) { return closedir(dir); }
int __real_close(int fd) { return close(fd); }
int __real_unlink(const char *path) { return unlink(path); }
int __real_rename(const char *from, const char *to) { return rename(from, to); }
int __real_mkdir(const char *path, mode_t mode) { return mkdir(path, mode); }

/* From src/port/platform.c, called by the web UI on the Pi. */
void bmapple2_request_power(int power_off);
void bmapple2_request_coldstart(void);
void emu_autostart_interrupt(const char *path);

/* ---- Options ---------------------------------------------------------------- */

static const char *option(const char *name)
{
	static char buf[1024];
	const char *cmdline = getenv("BMAPPLE2_CMDLINE");
	char *p, *save = NULL;
	size_t n = strlen(name);
	if (cmdline == NULL)
		return NULL;
	strncpy(buf, cmdline, sizeof(buf) - 1);
	for (p = strtok_r(buf, " ", &save); p; p = strtok_r(NULL, " ", &save)) {
		if (strncmp(p, name, n) == 0 && p[n] == '=')
			return p + n + 1;
	}
	return NULL;
}

/* Settings changed by the menu, which win over BMAPPLE2_CMDLINE, as on the
   Pi: src/settings.c, in the directory the simulator runs in. */
int host_option_set(const char *name, const char *value)
{
	return settings_set(name, value);
}

int host_options_save(void)
{
	return settings_save();
}

const char *host_option(const char *name, const char *default_value)
{
	const char *v = settings_get(name);
	static char ret[8][256];
	static int slot;
	if (v == NULL)
		v = option(name);
	if (v == NULL)
		return default_value;
	slot = (slot + 1) % 8;
	strncpy(ret[slot], v, 255);
	return ret[slot];
}

int host_option_int(const char *name, int default_value)
{
	const char *v = host_option(name, NULL);
	return v ? atoi(v) : default_value;
}

double host_option_double(const char *name, double default_value)
{
	const char *v = host_option(name, NULL);
	return v ? atof(v) : default_value;
}

/* ---- Time ----------------------------------------------------------------- */

static double now = 0.0;
static double refresh = 60.0;
static double refresh_later = 0.0;  /* refresh rate after start up */
static volatile long frame = 0;
static long connect_frames = 0;  /* BMAPPLE2_SIM_CONNECT_FRAMES */
static long presents = 0;

static void tick(void);

/* Live mode: the clock is real. */
static int live;

static double real_time(void)
{
	static double start = -1.0;
	struct timespec ts;
	double t;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	t = ts.tv_sec + ts.tv_nsec / 1e9;
	if (start < 0)
		start = t;
	return t - start;
}

double host_time(void)
{
	if (live)
		now = real_time();
	return now;
}

void host_sleep_us(unsigned us)
{
	if (live)
		usleep(us);
	else
		now += us / 1e6;
	tick();
}

void host_yield(void)
{
	if (live)
		now = real_time();
	else
		now += 1e-7;
}

/* ---- Sound ---------------------------------------------------------------- */

/* The output's rate: the VideoCore's 44100 Hz, or BMAPPLE2_SIM_RATE (48000
   for the Pi 4 and 5's HDMI, which take the latency at 44100 Hz). */
static unsigned hw_rate = 44100;
#define HW_RATE hw_rate
static int snd_open = 0;
static int snd_channels = 1;
static unsigned snd_capacity = 0;
static double snd_buffered = 0;   /* frames queued at the "VideoCore" */
static double snd_last = 0.0;
static long snd_written = 0, snd_underruns = 0, snd_writes = 0, snd_nonzero = 0;
static double snd_min_fill = 1e9, snd_max_fill = 0;

static void sound_advance(void)
{
	double played;
	if (!snd_open)
		return;
	if (live)
		now = real_time();
	played = (now - snd_last) * HW_RATE;
	snd_last = now;
	if (played > snd_buffered) {
		if (snd_written > HW_RATE) { /* ignore start up */
			snd_underruns++;
			fprintf(stderr, "[sim] frame %ld: audio underrun (%.0f frames short)\n",
			        frame, played - snd_buffered);
		}
		snd_buffered = 0;
	} else {
		snd_buffered -= played;
	}
}

unsigned host_sound_open(unsigned freq, int channels, unsigned latency_frames)
{
	const char *rate = getenv("BMAPPLE2_SIM_RATE");
	(void) freq;
	if (rate != NULL && atoi(rate) >= 8000)
		hw_rate = (unsigned) atoi(rate);
	snd_open = 1;
	snd_channels = channels;
	snd_capacity = (unsigned) ((unsigned long) latency_frames * hw_rate / 44100);
	snd_last = now;
	fprintf(stderr, "[sim] sound open: %d channel(s), %u frames\n", channels, snd_capacity);
	return HW_RATE;
}

void host_sound_close(void) {}

unsigned host_sound_free_frames(void)
{
	sound_advance();
	double cap = snd_capacity;
	return snd_buffered >= cap ? 0 : (unsigned) (cap - snd_buffered);
}

void host_sound_write(const int16_t *samples, unsigned frames)
{
	unsigned i;
	sound_advance();
	if (live) {
		if (snd_channels == 2) {
			/* The page plays mono: left and right mixed. */
			int16_t mono[1024];
			unsigned done = 0;
			while (done < frames) {
				unsigned n = frames - done > 1024 ? 1024 : frames - done;
				unsigned j;
				for (j = 0; j < n; j++)
					mono[j] = (int16_t) (((int) samples[(done + j) * 2]
					                      + samples[(done + j) * 2 + 1]) / 2);
				live_audio(mono, n);
				done += n;
			}
		} else {
			live_audio(samples, frames * snd_channels);
		}
	}
	for (i = 0; i < frames * snd_channels; i++)
		if (samples[i] != samples[0])
			snd_nonzero++;
	if (snd_written > HW_RATE * 2) {
		if (snd_buffered < snd_min_fill) snd_min_fill = snd_buffered;
	}
	snd_buffered += frames;
	snd_written += frames;
	snd_writes++;
	if (snd_written > HW_RATE * 2) {
		if (snd_buffered > snd_max_fill) snd_max_fill = snd_buffered;
	}
}

/* ---- Video ---------------------------------------------------------------- */

static uint16_t *fb;
static int fb_w, fb_h, fb_pitch;
static int view_x, view_y, view_w, view_h;

int host_video_init(int width, int height, uint16_t **pixels, int *pitch)
{
	fb_w = width;
	fb_h = height;
	fb_pitch = width;
	fb = calloc(width * height, 2);
	*pixels = fb;
	*pitch = width * 2;
	return 0;
}

void host_video_set_view(int x, int y, int w, int h, double aspect)
{
	view_x = x; view_y = y; view_w = w; view_h = h;
	fprintf(stderr, "[sim] view %dx%d at %d,%d aspect %.3f\n", w, h, x, y, aspect);
}

/* Saves the visible screen with each line twice, so it looks as on a TV. */
static void screenshot(const char *name)
{
	FILE *f = fopen(name, "wb");
	int x, y, r;
	if (!f)
		return;
	fprintf(f, "P6\n%d %d\n255\n", view_w, view_h * 2);
	for (y = view_y; y < view_y + view_h; y++)
		for (r = 0; r < 2; r++)
			for (x = view_x; x < view_x + view_w; x++) {
				uint16_t c = fb[y * fb_pitch + x];
				fputc(((c >> 11) & 0x1f) * 255 / 31, f);
				fputc(((c >> 5) & 0x3f) * 255 / 63, f);
				fputc((c & 0x1f) * 255 / 31, f);
			}
	fclose(f);
	fprintf(stderr, "[sim] frame %ld: saved %s\n", frame, name);
}

/* ---- Input ---------------------------------------------------------------- */

#define QSIZE 1024
static int q_usage[QSIZE], q_pressed[QSIZE];
static int q_head, q_tail;
static unsigned char key_state[256];
static int pads[HOST_PADS] = {-1, -1, -1, -1};
static int pad_axes[HOST_PADS][2] = {{-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}};
static int gpio[2];
static int mouse_dx, mouse_dy, mouse_buttons, mouse_seen;

static void push_key(int usage, int pressed)
{
	q_usage[q_head] = usage;
	q_pressed[q_head] = pressed;
	q_head = (q_head + 1) % QSIZE;
}

int host_key_event(int *usage, int *pressed)
{
	tick();
	if (q_tail == q_head)
		return 0;
	*usage = q_usage[q_tail];
	*pressed = q_pressed[q_tail];
	key_state[*usage] = (unsigned char) *pressed;
	q_tail = (q_tail + 1) % QSIZE;
	return 1;
}

int host_key_down(int usage) { return key_state[usage & 0xff]; }

void host_keyboard_caps_light(int on)
{
	fprintf(stderr, "[sim] frame %ld: Caps Lock light %s\n", frame, on ? "on" : "off");
}

unsigned host_key_modifiers(void)
{
	unsigned m = 0;
	int i;
	for (i = 0; i < 8; i++)
		if (key_state[0xe0 + i])
			m |= 1u << i;
	return m;
}

int host_pad_state(int pad) { return pad >= 0 && pad < HOST_PADS ? pads[pad] : -1; }
int host_pad_axis(int pad, int axis)
{
	if (pad < 0 || pad >= HOST_PADS || axis < 0 || axis > 1 || pads[pad] < 0)
		return -1;
	return pad_axes[pad][axis];
}

int host_gpio_joystick(int port) { return port >= 0 && port < 2 ? gpio[port] : 0; }

/* The USB sticks are the folders usb/, usb2/ and usb3/ in the test's
   directory. BMAPPLE2_USB=N has the first N plugged in from the start; the
   script's "usb" command plugs one in or pulls it out. */
static unsigned usb_stick[HOST_USB_STICKS];
static unsigned usb_sticks;
static int usb_started;

static void usb_start(void)
{
	const char *env = getenv("BMAPPLE2_USB");
	int n, count = env ? atoi(env) : 0;
	if (usb_started)
		return;
	usb_started = 1;
	for (n = 0; n < count && n < HOST_USB_STICKS; n++)
		usb_stick[n] = ++usb_sticks;
}

unsigned host_usb_stick(int n)
{
	usb_start();
	return n >= 0 && n < HOST_USB_STICKS ? usb_stick[n] : 0;
}

const char *host_usb_root(int n)
{
	static const char *const root[HOST_USB_STICKS] = {"usb/", "usb2/", "usb3/"};
	return n >= 0 && n < HOST_USB_STICKS ? root[n] : NULL;
}

static int mouse_dx, mouse_dy, mouse_buttons, mouse_seen;

int host_mouse_read(int *dx, int *dy, int *buttons)
{
	if (!mouse_seen)
		return 0;
	*dx = mouse_dx;
	*dy = mouse_dy;
	*buttons = mouse_buttons;
	mouse_dx = mouse_dy = 0;
	return 1;
}

/* For live.c */
void sim_mouse(int dx, int dy, int buttons)
{
	mouse_dx += dx;
	mouse_dy += dy;
	mouse_buttons = buttons;
	mouse_seen = 1;
}

/* US layout: character to (usage, shift). */
static int char_usage(int c, int *shift)
{
	static const char *row = "1234567890";
	static const char *shifted_row = "!@#$%^&*()";
	static const struct { char c, s; int u; } sym[] = {
		{'-', '_', 0x2d}, {'=', '+', 0x2e}, {'[', '{', 0x2f}, {']', '}', 0x30},
		{'\\', '|', 0x31}, {';', ':', 0x33}, {'\'', '"', 0x34}, {',', '<', 0x36},
		{'.', '>', 0x37}, {'/', '?', 0x38}, {0, 0, 0}
	};
	const char *p;
	int i;
	*shift = 0;
	if (c >= 'a' && c <= 'z') return 0x04 + c - 'a';
	if (c >= 'A' && c <= 'Z') { *shift = 1; return 0x04 + c - 'A'; }
	if (c == ' ') return 0x2c;
	if (c == '\n') return 0x28;
	if ((p = strchr(row, c)) != NULL) return 0x1e + (int) (p - row);
	if ((p = strchr(shifted_row, c)) != NULL) { *shift = 1; return 0x1e + (int) (p - shifted_row); }
	for (i = 0; sym[i].c; i++) {
		if (sym[i].c == c) return sym[i].u;
		if (sym[i].s == c) { *shift = 1; return sym[i].u; }
	}
	return 0;
}

/* Pending typed text: each key held for 3 frames and released for 3, about
   as fast as a quick typist, and slow enough for Color BASIC's keyboard
   scan. */
static char typing[1024];
static int typing_pos = -1, typing_up = 0, typing_wait = 0;

static void type_step(void)
{
	int shift, u;
	if (typing_pos < 0)
		return;
	if (typing_wait > 0) {
		typing_wait--;
		return;
	}
	typing_wait = 2;
	if (typing_up) {
		u = char_usage(typing[typing_pos], &shift);
		push_key(u, 0);
		if (shift) push_key(0xe1, 0);
		typing_up = 0;
		if (typing[++typing_pos] == '\0')
			typing_pos = -1;
		return;
	}
	u = char_usage(typing[typing_pos], &shift);
	if (shift) push_key(0xe1, 1);
	push_key(u, 1);
	typing_up = 1;
}

/* ---- Script ----------------------------------------------------------------- */

static char line[1100];
static int have_line = 0;
static long line_frame = -1;

/* The "drives" command: the record asked for, once the emulator has filled
   it. */
static unsigned drives_ticket;

static void show_drives(void)
{
	static struct bmapple2_media m;
	int i;
	if (drives_ticket == 0 || !bmapple2_media_get(drives_ticket, &m))
		return;
	drives_ticket = 0;
	fprintf(stderr, "[sim] frame %ld: drives s5d1=%s s5d2=%s s6d1=%s s6d2=%s", frame,
	        m.slot5[0], m.slot5[1], m.slot6[0], m.slot6[1]);
	for (i = 0; i < BMAPPLE2_MEDIA_SLOT7_DRIVES; i++)
		if (m.slot7[i][0] != '\0')
			fprintf(stderr, " s7d%d=%s", i + 1, m.slot7[i]);
	fprintf(stderr, " fujinet=%d\n", m.fujinet);
}

static void run_script(void)
{
	for (;;) {
		char cmd[32];
		int n;
		if (!have_line) {
			if (!fgets(line, sizeof(line), stdin)) {
				line_frame = -1;
				return;
			}
			line[strcspn(line, "\r\n")] = '\0';
			if (line[0] == '#' || line[0] == '\0')
				continue;
			have_line = 1;
			line_frame = atol(line);
		}
		if (frame < line_frame)
			return;
		have_line = 0;
		if (sscanf(line, "%*ld %31s%n", cmd, &n) != 1)
			continue;
		if (strcmp(cmd, "key") == 0) {
			int usage, pressed;
			sscanf(line + n, "%i %d", &usage, &pressed);
			push_key(usage, pressed);
		} else if (strcmp(cmd, "type") == 0) {
			strncpy(typing, line + n + 1, sizeof(typing) - 2);
			/* "\n" in the script means Return */
			{
				char *p;
				while ((p = strstr(typing, "\\n")) != NULL) {
					*p = '\n';
					memmove(p + 1, p + 2, strlen(p + 2) + 1);
				}
			}
			typing_pos = 0;
			typing_up = 0;
		} else if (strcmp(cmd, "pad") == 0) {
			int pad, bits;
			sscanf(line + n, "%d %i", &pad, &bits);
			pads[pad] = bits;
		} else if (strcmp(cmd, "axis") == 0) {
			int pad, x, y;
			sscanf(line + n, "%d %d %d", &pad, &x, &y);
			pad_axes[pad][0] = x;
			pad_axes[pad][1] = y;
		} else if (strcmp(cmd, "mouse") == 0) {
			int dx, dy, b;
			sscanf(line + n, "%d %d %d", &dx, &dy, &b);
			sim_mouse(dx, dy, b);
		} else if (strcmp(cmd, "gpio") == 0) {
			int port, bits;
			sscanf(line + n, "%d %i", &port, &bits);
			gpio[port & 1] = bits;
		} else if (strcmp(cmd, "usb") == 0) {
			int stick, in;
			if (sscanf(line + n, "%d %d", &stick, &in) != 2 || stick < 1 || stick > HOST_USB_STICKS) {
				fprintf(stderr, "[sim] invalid usb command: %s\n", line);
				exit(1);
			}
			usb_start();
			usb_stick[stick - 1] = in ? ++usb_sticks : 0;
		} else if (strcmp(cmd, "run") == 0) {
			emu_autostart_interrupt(line + n + 1);
		} else if (strcmp(cmd, "shot") == 0) {
			screenshot(line + n + 1);
		} else if (strcmp(cmd, "webui") == 0) {
			if (strstr(line + n, "reboot"))
				bmapple2_request_power(0);
			else if (strstr(line + n, "coldstart"))
				bmapple2_request_coldstart();
			else if (strstr(line + n, "capture"))
				fprintf(stderr, "[sim] screen capture request: %s\n",
				        bmapple2_request_screen_capture() ? "queued" : "busy");
		} else if (strcmp(cmd, "capture-result") == 0) {
			char name[BMAPPLE2_CAPTURE_FILENAME_MAX];
			enum bmapple2_capture_result r =
				bmapple2_screen_capture_result(name, strstr(line + n, "timeout") != NULL);
			fprintf(stderr, "[sim] screen capture result: %s\n",
			        r == BMAPPLE2_CAPTURE_SAVED ? name
			        : r == BMAPPLE2_CAPTURE_FAILED ? "failed"
			        : r == BMAPPLE2_CAPTURE_TIMED_OUT ? "timed out" : "pending");
		} else if (strcmp(cmd, "insert") == 0 || strcmp(cmd, "eject") == 0) {
			char path[512] = "";
			int slot = 0, drive = 0, ok;
			sscanf(line + n, "%d %d %511s", &slot, &drive, path);
			ok = cmd[0] == 'i' ? bmapple2_request_disk_insert(slot, drive, path)
			                   : bmapple2_request_disk_eject(slot, drive);
			fprintf(stderr, "[sim] %s request: %s\n", cmd, ok ? "queued" : "refused");
		} else if (strcmp(cmd, "drives") == 0) {
			drives_ticket = bmapple2_request_media();
		} else if (strcmp(cmd, "audio") == 0) {
			fprintf(stderr, "[sim] frame %ld: audio written %ld frames in %ld writes, "
			        "queue before write min %.0f, after write max %.0f, underruns %ld, "
			        "changing samples %ld\n",
			        frame, snd_written, snd_writes, snd_min_fill, snd_max_fill, snd_underruns,
			        snd_nonzero);
			fprintf(stderr, "[sim] frame %ld: %ld frames presented\n", frame, presents);
		} else if (strcmp(cmd, "buttons") == 0) {
			/* The Apple's joystick buttons as KEGS has them (joystick.c):
			   bit 0 button 0, 1 button 1, 2 button 2. */
			extern int g_paddle_buttons;
			extern void joystick_update_buttons(void);
			joystick_update_buttons();
			fprintf(stderr, "[sim] frame %ld: buttons %x\n", frame, g_paddle_buttons & 7);
		} else if (strcmp(cmd, "ls") == 0) {
			char path[512];
			DIR *dir;
			struct dirent *e;
			if (sscanf(line + n, " %511s", path) != 1)
				path[0] = 0;
			fprintf(stderr, "[sim] frame %ld: ls %s:", frame, path);
			dir = __wrap_opendir(path);
			while (dir != NULL && (e = __wrap_readdir(dir)) != NULL) {
				if (e->d_name[0] != '.')
					fprintf(stderr, " %s", e->d_name);
			}
			if (dir != NULL)
				__wrap_closedir(dir);
			else
				fprintf(stderr, " (cannot open)");
			fprintf(stderr, "\n");
		} else if (strcmp(cmd, "stat") == 0) {
			char path[512];
			struct stat st;
			if (sscanf(line + n, " %511s", path) != 1)
				path[0] = 0;
			fprintf(stderr, "[sim] frame %ld: stat %s: %s\n", frame, path,
			        __wrap_stat(path, &st) != 0 ? "missing"
			        : S_ISDIR(st.st_mode) ? "dir" : "file");
		} else if (strcmp(cmd, "c025") == 0) {
			/* KEGS's keyboard modifiers ($C025): bit 2 Caps Lock. */
			extern unsigned int g_c025_val;   /* KEGS's word32 */
			fprintf(stderr, "[sim] frame %ld: c025 %02x\n", frame, (unsigned) g_c025_val);
		} else if (strcmp(cmd, "quit") == 0) {
			fprintf(stderr, "[sim] quit at frame %ld (%.2f s)\n", frame, now);
			exit(0);
		}
	}
}

/* The script runs on display frames counted from the virtual clock, so it
   keeps going while the emulator sleeps (in its menus, for example). */
static void tick(void)
{
	if (live) {
		now = real_time();
		live_poll();
		return;
	}
	long f = (long) (now * refresh + 1e-6);
	while (frame < f) {
		frame++;
		type_step();
		run_script();
		show_drives();
	}
	if (frame > 2000000)
		exit(1);
}

void host_video_present(int wait_vsync)
{
	presents++;
	if (live) {
		if (wait_vsync) {
			/* Wait for the next refresh of a 60 Hz display. */
			double period = 1.0 / refresh;
			double t = real_time();
			double next = ((long) (t / period) + 1) * period;
			usleep((useconds_t) ((next - t) * 1e6));
		}
		frame++;
		tick();
		return;
	}
	if (refresh_later > 0 && frame == 30)
		refresh = refresh_later;
	if (wait_vsync) {
		/* Wait for the next vertical blank of the virtual display. */
		double period = 1.0 / refresh;
		now = ((long) (now / period + 1e-6) + 1) * period;
	} else {
		now += 1e-4;
	}
	tick();
}

/* ---- System ----------------------------------------------------------------- */

/* TCP connections open (see host_tcp_connect() below). */
#define SIM_TCP_MAX 16
static int sim_tcp_open[SIM_TCP_MAX];
static int sim_tcp_count;

void host_reboot(void)
{
	fprintf(stderr, "[sim] reboot requested at frame %ld, %d connection(s) open\n", frame,
	        sim_tcp_count);
	exit(0);
}

void host_power_off(void)
{
	fprintf(stderr, "[sim] power off requested at frame %ld, %d connection(s) open\n", frame,
	        sim_tcp_count);
	exit(0);
}

int host_network_address(char *address, unsigned size)
{
	const char *ip = getenv("BMAPPLE2_IP");
	if (ip == NULL || frame < 100)
		return 0;
	snprintf(address, size, "%s", ip);
	return 1;
}

/* A thread here (a Circle task on the Pi). */
struct background {
	void (*fn)(void *);
	void *arg;
};

static void *background_thread(void *p)
{
	struct background job = *(struct background *)p;
	long due = frame + connect_frames;
	free(p);
	while (frame < due)
		usleep(1000);
	job.fn(job.arg);
	return NULL;
}

/* TCP connections (host.h): the PC's own sockets; a connection is the
   socket. Those open are counted (sim_tcp_count, above), for the log at
   a reboot; connections are made in background threads. */
static pthread_mutex_t sim_tcp_lock = PTHREAD_MUTEX_INITIALIZER;

static void sim_tcp_opened(int fd)
{
	pthread_mutex_lock(&sim_tcp_lock);
	if (sim_tcp_count < SIM_TCP_MAX)
		sim_tcp_open[sim_tcp_count++] = fd;
	pthread_mutex_unlock(&sim_tcp_lock);
}

static void sim_tcp_closed(int fd)
{
	int i;
	pthread_mutex_lock(&sim_tcp_lock);
	for (i = 0; i < sim_tcp_count; i++)
		if (sim_tcp_open[i] == fd) {
			sim_tcp_open[i] = sim_tcp_open[--sim_tcp_count];
			break;
		}
	pthread_mutex_unlock(&sim_tcp_lock);
}

int host_tcp_connect(const char *host, const char *port)
{
	struct addrinfo hints, *info = NULL;
	int fd;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	if (getaddrinfo(host, port, &hints, &info) != 0 || info == NULL)
		return -2;
	fd = socket(info->ai_family, info->ai_socktype, info->ai_protocol);
	if (fd >= 0 && connect(fd, info->ai_addr, info->ai_addrlen) < 0) {
		close(fd);
		fd = -1;
	}
	freeaddrinfo(info);
	if (fd >= 0)
		sim_tcp_opened(fd);
	return fd < 0 ? -1 : fd;
}

int host_tcp_recv(int connection, void *buffer, unsigned size)
{
	ssize_t got = recv(connection, buffer, size, MSG_DONTWAIT);
	if (got > 0)
		return (int) got;
	if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
		return 0;
	return -1;   /* closed, or broken */
}

int host_tcp_send(int connection, const void *buffer, unsigned size)
{
	ssize_t sent;
	if (size == 0)
		return 0;
#ifdef MSG_NOSIGNAL
	sent = send(connection, buffer, size, MSG_DONTWAIT | MSG_NOSIGNAL);
#else
	sent = send(connection, buffer, size, MSG_DONTWAIT);
#endif
	if (sent >= 0)
		return (int) sent;
	return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? 0 : -1;
}

void host_tcp_close(int connection)
{
	if (connection >= 0) {
		sim_tcp_closed(connection);
		close(connection);
	}
}

void host_tcp_close_all(void)
{
	int fd;
	for (;;) {
		pthread_mutex_lock(&sim_tcp_lock);
		fd = sim_tcp_count > 0 ? sim_tcp_open[0] : -1;
		pthread_mutex_unlock(&sim_tcp_lock);
		if (fd < 0)
			break;
		host_tcp_close(fd);
	}
}

/* Listening: a non-blocking socket on the PC's own loopback address (no
   firewall question on a Mac), accepted from in host_tcp_accept(). */
static int sim_listen_fd = -1;

int host_tcp_listen(int port)
{
	struct sockaddr_in addr;
	int fd, one = 1;
	if (sim_listen_fd >= 0)
		return 1;
	if (port <= 0 || port > 65535)
		return 0;
	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return 0;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons((unsigned short) port);
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(fd, (struct sockaddr *) &addr, sizeof(addr)) < 0 || listen(fd, 1) < 0) {
		fprintf(stderr, "[sim] can't listen on port %d\n", port);
		close(fd);
		return 0;
	}
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	fprintf(stderr, "[sim] listening on port %d\n", port);
	sim_listen_fd = fd;
	return 1;
}

int host_tcp_accept(void)
{
	int fd;
	struct pollfd p;
	if (sim_listen_fd < 0 || frame < 100)   /* the network comes up first */
		return -1;
	/* The far end (FujiNet-PC) runs in real time, and the simulator's
	   own clock runs ahead of it: give it 5 ms of real time each call. */
	p.fd = sim_listen_fd;
	p.events = POLLIN;
	if (poll(&p, 1, live ? 0 : 5) <= 0)
		return -1;
	fd = accept(sim_listen_fd, NULL, NULL);
	if (fd < 0)
		return -1;
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
#ifdef SO_NOSIGPIPE
	{
		int one = 1;
		setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
	}
#endif
	sim_tcp_opened(fd);
	return fd;
}

/* In real time, even when the simulator's own runs ahead: the far end
   (FujiNet-PC) does. */
int host_tcp_wait(int connection, unsigned ms)
{
	struct pollfd p;
	int r;
	char byte;
	p.fd = connection;
	p.events = POLLIN;
	r = poll(&p, 1, (int) ms);
	if (r < 0)
		return errno == EINTR ? 0 : -1;
	if (r == 0)
		return 0;
	r = (int) recv(connection, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
	return r > 0 ? 1 : -1;
}

int host_run_in_background(void (*fn)(void *arg), void *arg)
{
	struct background *job = malloc(sizeof(*job));
	pthread_t thread;
	if (job == NULL)
		return 0;
	job->fn = fn;
	job->arg = arg;
	if (pthread_create(&thread, NULL, background_thread, job) != 0) {
		free(job);
		return 0;
	}
	pthread_detach(thread);
	return 1;
}

void host_network_status(char *text, unsigned size)
{
	char ip[32];
	if (host_network_address(ip, sizeof(ip)))
		snprintf(text, size, "Wi-Fi %s", ip);
	else
		snprintf(text, size, "Off");
}

/* The network clock: the Mac's own, set, once the pretend network is on;
   Sync Time Now shows "syncing" for two seconds. */
static double clock_sync_until;

enum host_clock_state host_clock_status(int *minute, unsigned *retry)
{
	char ip[32];
	time_t now = time(NULL);
	struct tm tm;
	*retry = 0;
	*minute = -1;
	if (!host_network_address(ip, sizeof(ip)))
		return HOST_CLOCK_OFF;
	localtime_r(&now, &tm);
	*minute = tm.tm_hour * 60 + tm.tm_min;
	return host_time() < clock_sync_until ? HOST_CLOCK_SYNCING : HOST_CLOCK_IDLE;
}

void host_clock_sync(void)
{
	clock_sync_until = host_time() + 2.0;
}

/* BMAPPLE2_WIFI=1 pretends Wi-Fi is running, with a few networks around. */
int host_wifi_scan(struct host_wifi_ap *aps, int max)
{
	static const struct host_wifi_ap found[] = {
		{"CoffeeShop", -71, 0},
		{"StdWiFiPoint", -48, 1},
		{"A very long network name, 32 ch", -80, 1},
		{"AppleNet", -60, 0},
	};
	int i, n = (int) (sizeof(found) / sizeof(found[0]));
	if (getenv("BMAPPLE2_WIFI") == NULL)
		return -1;
	for (i = 0; i < n && i < max; i++)
		aps[i] = found[i];
	return i;
}

const char *host_model_name(void)
{
	return "Host simulator";
}

void host_display_size(int *width, int *height)
{
	*width = 1280;
	*height = 720;
}

int host_display_match_rate(double fps)
{
	(void) fps;
	return 0;
}

int host_display_resolution_choice(void)
{
	return 0;
}

void host_log(const char *message)
{
	fprintf(stderr, "[log] %s\n", message);
}

static int log_destination = HOST_LOG_OFF;

int host_log_destination(void)
{
	return log_destination;
}

int host_set_log_destination(int destination)
{
	static const char *const names[] = {"off", "uart", "file"};
	fprintf(stderr, "[sim] logging: %s\n", names[destination]);
	log_destination = destination;
	return 1;
}

extern void bmapple2_main(void);

/* For live.c */
void sim_push_key(int usage, int pressed)
{
	push_key(usage & 0xff, pressed);
}

void sim_set_pad(int pad, int bits, int x, int y)
{
	if (pad < 0 || pad >= HOST_PADS)
		return;
	pads[pad] = bits;
	pad_axes[pad][0] = x;
	pad_axes[pad][1] = y;
}

const uint16_t *sim_screen(int *w, int *h, int *pitch)
{
	*w = view_w;
	*h = view_h;
	*pitch = fb_pitch;
	return fb ? fb + view_y * fb_pitch + view_x : NULL;
}

int main(void)
{
	const char *r = getenv("BMAPPLE2_LIVE");
	if (r) {
		live = 1;
		if (!live_init(atoi(r)))
			return 1;
	}
	r = getenv("BMAPPLE2_REFRESH");
	if (r)
		refresh = atof(r);
	r = getenv("BMAPPLE2_SIM_CONNECT_FRAMES");
	if (r)
		connect_frames = atol(r);
	r = getenv("BMAPPLE2_REFRESH_LATER");
	if (r)
		refresh_later = atof(r);
	settings_load();
	bmapple2_main();
	return 0;
}
