//
// test_display.cpp
//
// Tests how frames are paced and which buffer they are drawn into
// (src/kms/pi4/display.cpp, or with PI5 defined src/kms/pi5/display.cpp) on
// the PC, against a simulated display: a buffer is never drawn into while it
// is on screen or about to be, frames are shown in order, frames in time
// keep the display's rate, and those that take a little too long aren't
// slowed down further.
//
//   tools/pi4kms/run_tests.sh
//
// This file is part of BMApple2, a bare metal Apple II and IIgs emulator for
// the Raspberry Pi. See LICENSE for licensing details.
//

#define private public
#include "display.h"
#undef private

#include <circle/stub.h>
#include <stdio.h>

using namespace kms;

// ---- The simulated display: 50 Hz ----

static const double Period = 20000.0;
double g_now = 0.0;
static unsigned g_frames = 0;
static uint64_t g_on_screen = 0, g_next = 0;
static bool g_has_next = false;
static uint64_t g_drawing = 0;   // the buffer being drawn into
static uint64_t g_high = 0;      // the upper half of PC addresses (Pi 4 planes have 32 bits)
static int g_last_shown = 0;
static int g_torn = 0, g_out_of_order = 0;

void Pass(double microseconds) {
  double end = g_now + microseconds;
  while ((unsigned)(end / Period) > g_frames) {
    g_frames++;
    if (g_has_next) {
      g_on_screen = g_next;
      g_has_next = false;
    }
    int number = g_on_screen != 0 ? *(int *)g_on_screen : 0;
    g_out_of_order += number < g_last_shown;
    g_last_shown = number;
    g_torn += g_drawing != 0 && g_on_screen == g_drawing;
  }
  g_now = end;
}

Hvs::Hvs(void) {
  m_nWidth = 1920;
  m_nHeight = 1080;
#ifdef PI5
  m_nFirmwareAddress = 0;
  m_nFirmwarePitch = 0;
  m_bD = true;
#endif
}
bool Hvs::Attach(void) { return true; }
bool Hvs::Show(const Plane *plane) {
#ifdef PI5
  g_next = plane != 0 ? plane->address : 0;
#else
  g_next = plane != 0 ? g_high | plane->bus_address : 0;
#endif
  g_has_next = true;
  return true;
}
unsigned Hvs::FrameCount(void) const { return g_frames & 63; }
bool Hvs::WaitForChange(unsigned from, unsigned) const {
  while (FrameCount() == from) {
    Pass(50);
  }
  return true;
}
void Hvs::Restore(void) {}

ModeSetter::ModeSetter(void) {}
void ModeSetter::SetPort(unsigned) {}
bool ModeSetter::Current(Timing *) { return false; }
const Edid &ModeSetter::GetEdid(void) { return m_Edid; }
bool ModeSetter::Set(Hvs &, const Timing &, unsigned, void (*)(void *), void *) { return false; }
#ifdef PI5
void ModeSetter::SetAudioClock(const Timing &, unsigned) {}
#endif

// ---- The tests ----

static int g_failed = 0;

// COUNT frames that take WORK to WORK + SPREAD microseconds each, 1500 of
// them drawing: their rate must be LOW to HIGH percent of the display's.
static void Run(Display &display, const char *name, double work, int spread, bool wait,
                int count, double low, double high) {
  static int number = 0;
  double start = g_now;
  g_torn = g_out_of_order = 0;
  for (int i = 0; i < count; i++) {
    Pass(work - 1500 + (spread != 0 ? rand() % spread : 0));
    unsigned pitch;
    uint32_t *buffer = display.BeginFrame(&pitch);
    if (buffer == 0) {
      g_failed++;
      printf("FAIL  %s: no buffer\n", name);
      return;
    }
    g_drawing = (uint64_t)(uintptr_t)buffer;
    g_high = g_drawing & 0xFFFFFFFF00000000ull;
    g_torn += g_on_screen == g_drawing || (g_has_next && g_next == g_drawing);
    Pass(1000);
    *(int *)buffer = ++number;
    Pass(500);
    g_drawing = 0;
    display.EndFrame(wait);
  }
  double rate = count / ((g_now - start) / Period) * 100.0;
  bool ok = rate >= low && rate <= high && g_torn == 0 && g_out_of_order == 0;
  printf("%s  %s: %.1f%% of the display's rate, %d torn, %d out of order\n",
         ok ? "PASS" : "FAIL", name, rate, g_torn, g_out_of_order);
  g_failed += !ok;
}

int main(void) {
  Display display;
  if (!display.Attach() || !display.SetPicture(704, 462, 0, 0, 1371, 1080, false) ||
      display.m_nBuffers != 3) {
    printf("FAIL  three buffers for the Apple's picture\n");
    return 1;
  }
  Run(display, "10 ms a frame", 10000, 0, true, 500, 99, 100.5);
  Run(display, "22 ms a frame", 22000, 0, true, 500, 90, 91.5);
  Run(display, "12 to 27 ms a frame", 12000, 15000, true, 2000, 95, 100.1);
  Run(display, "5 ms a frame, without waiting", 5000, 0, false, 2000, 395, 405);
  Run(display, "10 ms a frame after that", 10000, 0, true, 500, 99, 100.5);
  display.m_nBuffers = 2;   // three don't fit (a big picture on the Pi 5)
  Run(display, "two buffers, 10 ms a frame", 10000, 0, true, 500, 99, 100.5);
  Run(display, "two buffers, 22 ms a frame", 22000, 0, true, 500, 90, 91.5);
  printf("\n%s\n", g_failed != 0 ? "Pacing tests FAILED." : "All pacing tests passed.");
  return g_failed != 0;
}
