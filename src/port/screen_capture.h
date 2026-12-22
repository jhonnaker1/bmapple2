/*
 * screen_capture.h - PNG captures of the Apple's picture (screen_capture.c).
 *
 * The request functions for the web UI are from BMA800XL's
 * screen_capture_request.h.
 *
 * This file is part of BMApple2, a bare metal Apple II and IIgs emulator for
 * the Raspberry Pi. See LICENSE for licensing details.
 */

#ifndef BMAPPLE2_SCREEN_CAPTURE_H
#define BMAPPLE2_SCREEN_CAPTURE_H

/* "000001-name.png", with the name of the disk (screen_capture.c). */
#define BMAPPLE2_CAPTURE_NUMBER_WIDTH 6
#define BMAPPLE2_CAPTURE_NUMBER_MAX 999999U
#define BMAPPLE2_CAPTURE_LABEL_MAX 40
#define BMAPPLE2_CAPTURE_FILENAME_MAX \
	(BMAPPLE2_CAPTURE_NUMBER_WIDTH + 1 + BMAPPLE2_CAPTURE_LABEL_MAX + 4)

#ifdef __cplusplus
extern "C" {
#endif

/* The key (Print Screen, Shift+F10): a capture before the next frame. */
void bmapple2_capture_key(void);
/* Between frames, and while a menu waits: takes the captures asked for. */
void bmapple2_do_captures(void);

/* For the web UI, which runs on another core. Only the caller whose request
   was accepted (not 0) may collect its result; with TIMEOUT it gives up. */
enum bmapple2_capture_result {
	BMAPPLE2_CAPTURE_PENDING, BMAPPLE2_CAPTURE_SAVED,
	BMAPPLE2_CAPTURE_FAILED, BMAPPLE2_CAPTURE_TIMED_OUT
};
int bmapple2_request_screen_capture(void);
enum bmapple2_capture_result
bmapple2_screen_capture_result(char name[BMAPPLE2_CAPTURE_FILENAME_MAX], int timeout);

#ifdef __cplusplus
}
#endif

#endif
