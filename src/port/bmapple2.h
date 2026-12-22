/*
 * bmapple2.h - shared declarations for the BMApple2 KEGS port.
 *
 * This file is part of BMApple2, a bare metal Apple II and IIgs emulator for
 * the Raspberry Pi. See LICENSE for licensing details.
 */

#ifndef BMAPPLE2_PORT_H_
#define BMAPPLE2_PORT_H_

#include <stddef.h>
#include <stdint.h>

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

/* USB HID usage codes (keyboard page) that BMApple2 itself uses. */
enum {
	USAGE_A = 0x04,
	USAGE_RETURN = 0x28, USAGE_ESCAPE = 0x29, USAGE_BACKSPACE = 0x2a,
	USAGE_TAB = 0x2b, USAGE_SPACE = 0x2c,
	USAGE_CAPS_LOCK = 0x39,
	USAGE_F1 = 0x3a, USAGE_F4 = 0x3d, USAGE_F10 = 0x43, USAGE_F11 = 0x44,
	USAGE_F12 = 0x45, USAGE_PRINT_SCREEN = 0x46,
	USAGE_PAUSE = 0x48, USAGE_HOME = 0x4a, USAGE_PAGEUP = 0x4b,
	USAGE_DELETE = 0x4c, USAGE_END = 0x4d, USAGE_PAGEDOWN = 0x4e,
	USAGE_RIGHT = 0x4f, USAGE_LEFT = 0x50, USAGE_DOWN = 0x51, USAGE_UP = 0x52,
	USAGE_KP_ENTER = 0x58, USAGE_POWER = 0x66,
	USAGE_LCTRL = 0xe0, USAGE_LSHIFT = 0xe1, USAGE_LALT = 0xe2,
	USAGE_RCTRL = 0xe4, USAGE_RSHIFT = 0xe5, USAGE_RALT = 0xe6
};

/* KEGS keeps the function keys (F1 Command, F2 Option, F3 Escape, F4 its
   configuration screen, F6 speed, Ctrl+F12 Reset); F10 is free. Shift+F10 and
   Print Screen take a screen capture. */
#define KEY_MENU   USAGE_F10

/* platform.c */
void bmapple2_main(void);
const char *bmapple2_sd_root(void);
/* NAME in the card's DIR folder ("" for the card's top folder). */
void bmapple2_card_path(char *path, size_t size, const char *dir, const char *name);
/* For the screen captures (screen_capture.c): the picture (freed by the
   caller), and the path of the disk they are named after, or NULL. */
uint32_t *bmapple2_capture_picture(int *w, int *h);
const char *bmapple2_capture_source(void);
/* The emulator's frame buffer, for the on-screen display. */
uint16_t *bmapple2_framebuffer(int *pitch_px);
/* Shows the on-screen display's 640x460 area (TRUE) or the emulator's
   picture (FALSE). */
void bmapple2_osd_view(int on);
/* Called while a menu waits: keeps sound fed and runs network requests. */
void bmapple2_idle(void);
double bmapple2_refresh_rate(void);
int bmapple2_vsync_locked(void);
void bmapple2_video_settings_changed(void);
/* The disk activity line (disk_activity): on or off. */
int bmapple2_disk_activity(void);
void bmapple2_set_disk_activity(int on);
/* The display's resolution setting changed (the Pi 5). */
void bmapple2_display_mode_changed(void);

/* usbsticks.c: the USB sticks as the folders USB:, USB2: and USB3: in the
   card's top folder. bmapple2_usb_path() writes the stick's own path for
   one in those folders ("/USB:/x.po" is "USB:/x.po") and returns the
   stick (0-2), or -1 for a path that isn't in them;
   bmapple2_usb_stick_of() is the stick a disk's path is on, or -1;
   bmapple2_usb_is_card_root() is whether a folder is the card's top one;
   bmapple2_usb_folder(i) the folder of the i-th stick plugged in, or NULL.
   bmapple2_check_usb_sticks(), once a second, ejects the disks on a stick
   pulled out. */
int bmapple2_usb_path(const char *path, char *out, size_t size);
int bmapple2_usb_stick_of(const char *path);
int bmapple2_usb_is_card_root(const char *path);
const char *bmapple2_usb_folder(int i);
void bmapple2_check_usb_sticks(void);
/* The machines, the one running (-1 if there is no ROM), and choosing
   another (its ROM is loaded and it starts; kept in bmapple2.cfg). */
enum { BMAPPLE2_IIGS3, BMAPPLE2_IIGS1, BMAPPLE2_IIE, BMAPPLE2_MACHINES };
int bmapple2_machine(void);
const char *bmapple2_machine_name(int machine);
int bmapple2_machine_available(int machine);
void bmapple2_set_machine(int machine);
/* The monitor: colour, or black and white, green or amber (kept in
   bmapple2.cfg). */
enum { BMAPPLE2_MONITORS = 4 };
int bmapple2_monitor(void);
const char *bmapple2_monitor_name(int monitor);
const char *bmapple2_monitor_key(int monitor);   /* monitor= */
void bmapple2_set_monitor(int monitor);
/* The sound volume, 0-100 (kept in bmapple2.cfg). */
int bmapple2_volume(void);
void bmapple2_set_volume(int volume);
/* The running machine's ROM file, or NULL. */
const char *bmapple2_rom_file(void);
/* Reboot or power off, closing files first. */
void bmapple2_request_power(int power_off);
/* Boots the machine again, as switching it off and on does. */
void bmapple2_restart(void);
/* Web UI requests waiting to be done; menus close for them. */
int bmapple2_pending_requests(void);
/* The config.kegs KEGS uses in place of the one in the card's top folder (a
   profile's), or NULL; and writing one for another profile (0 if it can't). */
const char *bmapple2_kegs_config_file(void);
int bmapple2_save_config_to_profile(const char *id);
/* The machine that KEY is in machine=, or KEY itself if it isn't one. */
const char *bmapple2_machine_key_name(const char *key);
/* The menu's Profiles page (menu_profiles.c). */
void bmapple2_profiles_menu(void);
/* Opens KEGS's own configuration screen (F4). */
void bmapple2_kegs_config(void);

/* platform.c: pad_keys=1, the gamepads' X and Y type Space and Return
   rather than being buttons. */
int bmapple2_pad_keys(void);

/* keymap.c: USB HID usage to Apple ADB key code, or -1. */
int bmapple2_usage_to_adb(int usage);

/* snddrv.c */
void bmapple2_sound_open(void);
void bmapple2_feed_silence(void);

/* menu.c */
void bmapple2_menu(void);

/* fujinet.c: a FujiNet's devices (FujiNet-PC on another computer, which
   connects in) as slot 7's first SmartPort units, when "fujinet" is on.
   bmapple2_fujinet_poll(), every frame, takes FujiNet's connection and
   finds its units; bmapple2_fujinet_units() is how many (0 when it isn't
   connected). bmapple2_fujinet_request() sends a SmartPort call to unit
   UNIT (1 to units): CMD, its parameter count PCOUNT, the 5 PARAMS after
   the command list's pointer, and DATA written. It waits for the answer,
   puts the data read in REPLY (up to MAX bytes, *REPLY_LEN of them), and
   returns its status (a SmartPort error, 0 if none), or -1 if FujiNet has
   gone or didn't answer. bmapple2_fujinet_wait() waits up to SECONDS for
   FujiNet to connect (to boot from it); TRUE if it has. */
int bmapple2_fujinet_enabled(void);
int bmapple2_fujinet_port(void);
void bmapple2_fujinet_poll(void);
int bmapple2_fujinet_units(void);
int bmapple2_fujinet_request(int cmd, int pcount, int unit, const uint8_t *params,
                             const uint8_t *data, int data_len,
                             uint8_t *reply, int max, int *reply_len);
int bmapple2_fujinet_wait(double seconds);
void bmapple2_fujinet_status(char *text, size_t size);

#endif /* BMAPPLE2_PORT_H_ */
