//
// test_layout.cpp
//
// Tests where the Apple's picture goes on the display and the size the CRT
// shader draws at (src/av/layout.h) on the PC: on 16:9, 16:10, 5:4 and 4:3
// displays the picture fits, is centred and keeps its shape.
//
//   tools/pi4scaler/run_tests.sh
//
// This file is part of BMApple2, a bare metal Apple II and IIgs emulator for
// the Raspberry Pi. See LICENSE for licensing details.
//

#include "../../src/av/layout.h"

#include <math.h>
#include <stdio.h>

static int g_failed = 0;

static void Expect(const char *name, unsigned dest_w, unsigned dest_h, unsigned view_h,
                   unsigned max_h, unsigned w, unsigned h, bool sharp) {
  unsigned got_w, got_h;
  bool got_sharp;
  CrtDrawSize(dest_w, dest_h, view_h, max_h, &got_w, &got_h, &got_sharp);
  bool ok = got_w == w && got_h == h && got_sharp == sharp;
  printf("%s  %s: drawn at %ux%u, enlarged %s\n", ok ? "PASS" : "FAIL", name, got_w, got_h,
         got_sharp ? "sharply" : "smoothly");
  if (!ok) {
    printf("      wanted %ux%u, %s\n", w, h, sharp ? "sharply" : "smoothly");
    g_failed++;
  }
}

// The picture must be W x H at X, Y, with REPEAT lines to one of the view.
static void ExpectAt(const char *name, unsigned display_w, unsigned display_h,
                     unsigned view_w, unsigned view_h, double aspect, double scale, bool sharp,
                     unsigned x, unsigned y, unsigned w, unsigned h, unsigned repeat) {
  PictureLayout l = LayOutPicture(display_w, display_h, view_w, view_h, aspect, scale, sharp);
  bool ok = l.x == x && l.y == y && l.w == w && l.h == h && l.repeat == repeat;
  printf("%s  %s: %ux%u at %u,%u x%u\n", ok ? "PASS" : "FAIL", name, l.w, l.h, l.x, l.y,
         l.repeat);
  if (!ok) {
    printf("      wanted %ux%u at %u,%u x%u\n", w, h, x, y, repeat);
    g_failed++;
  }
}

// The Apple's picture, and others, on every display: on it,
// centred, and its shape kept to within a pixel's rounding.
static void EveryDisplay(void) {
  static const unsigned displays[][2] = {{1280, 720},  {1920, 1080}, {1920, 1200},
                                         {1280, 1024}, {1024, 768},  {3840, 2160},
                                         {1680, 1050}, {1366, 768},  {720, 576}};
  static const struct { unsigned w, h; double aspect; } views[] = {
      {704, 462, 704 * 5.0 / 6 / 462}, {640, 400, 1.6}, {640, 480, 4.0 / 3}, {832, 552, 4.0 / 3}};
  static const double scales[] = {1.0, 0.95, 0.9, 0.8, 0.5};
  int bad = 0;
  for (auto &d : displays) {
    for (auto &v : views) {
      for (double scale : scales) {
        for (int sharp = 0; sharp < 2; sharp++) {
          PictureLayout l = LayOutPicture(d[0], d[1], v.w, v.h, v.aspect, scale, sharp != 0);
          bool ok = l.x + l.w <= d[0] && l.y + l.h <= d[1] && l.x == (d[0] - l.w) / 2 &&
                    l.y == (d[1] - l.h) / 2 &&
                    fabs((double)l.w / l.h - v.aspect) <= (v.aspect + 1.0) / l.h + 1e-9;
          if (!ok) {
            printf("FAIL  %ux%u on %ux%u, %s, scale %.2f: %ux%u at %u,%u\n", v.w, v.h, d[0],
                   d[1], sharp ? "sharp" : "filtered", scale, l.w, l.h, l.x, l.y);
            bad++;
          }
        }
      }
    }
  }
  g_failed += bad;
  if (bad == 0) {
    printf("PASS  every picture on every display: on it, centred, its shape kept\n");
  }
}

int main(void) {
  // 704x462: KEGS's window, its pixels 5/6 as wide as they are high. Every
  // 16:9, 16:10, 4:3 and 5:4 display is at least as wide as it (1.27 to 1).
  const double apple = 704 * 5.0 / 6 / 462, wide = 1.6;
  ExpectAt("the Apple on 1920x1080, filtered", 1920, 1080, 704, 462, apple, 1.0, false,
           274, 0, 1371, 1080, 1);
  ExpectAt("the Apple on 1920x1080, sharp", 1920, 1080, 704, 462, apple, 1.0, true,
           373, 78, 1173, 924, 2);
  ExpectAt("the Apple on 1280x720, sharp", 1280, 720, 704, 462, apple, 1.0, true,
           346, 129, 587, 462, 1);
  ExpectAt("the Apple on 1920x1080 at 90%", 1920, 1080, 704, 462, apple, 0.9, false,
           343, 54, 1234, 972, 1);
  // Too wide for the display: made smaller, not squashed.
  ExpectAt("the Apple on 1280x1024, filtered", 1280, 1024, 704, 462, apple, 1.0, false,
           0, 8, 1280, 1008, 1);
  ExpectAt("a 16:10 picture on 1280x1024, sharp", 1280, 1024, 640, 400, wide, 1.0, true,
           0, 112, 1280, 800, 2);
  ExpectAt("no picture", 1280, 720, 0, 0, 1.0, 1.0, true, 0, 0, 1, 1, 1);
  EveryDisplay();

  Expect("462 lines on 1080", 1371, 1080, 462, 1080, 1371, 1080, true);
  Expect("462 lines on 1200", 1524, 1200, 462, 1080, 762, 600, true);
  Expect("462 lines on 2160", 2743, 2160, 462, 1080, 1371, 1080, true);
  // Curved and smooth, drawn by the ARM: 720 lines at most.
  Expect("462 lines on 720, ARM curved", 914, 720, 462, 720, 914, 720, true);
  Expect("462 lines on 1080, ARM curved", 1371, 1080, 462, 720, 914, 720, false);

  // Any size: never more than the limit, never larger than shown, and
  // when it is made smaller, with 1.2 lines drawn to one of the view.
  bool sane = true;
  for (unsigned dest = 200; dest <= 2160; dest++) {
    for (unsigned view = 200; view <= 600; view += 8) {
      for (unsigned max = 720; max <= 1080; max += 360) {
        unsigned w, h;
        bool sharp;
        CrtDrawSize(dest * 4 / 3, dest, view, max, &w, &h, &sharp);
        if (h > max || h > dest || w > dest * 4 / 3 || w == 0 ||
            (dest > max && h * 5 < view * 6 && h != max)) {
          sane = false;
        }
      }
    }
  }
  printf("%s  every height from 200 to 2160 lines\n", sane ? "PASS" : "FAIL");
  if (!sane) {
    g_failed++;
  }
  printf("\n%s\n", g_failed ? "Layout tests FAILED." : "All layout tests passed.");
  return g_failed ? 1 : 0;
}
