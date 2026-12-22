// The little of Circle that src/kms/*/display.cpp uses, for the PC
// (test_display.cpp).
//
// This file is part of BMApple2, a bare metal Apple II and IIgs emulator for
// the Raspberry Pi. See LICENSE for licensing details.

#ifndef BMAPPLE2_TEST_CIRCLE_STUB_H_
#define BMAPPLE2_TEST_CIRCLE_STUB_H_

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef uintptr_t uintptr;
typedef uint64_t u64;

enum { LogNotice, LogWarning, LogError, HEAP_DMA30 };
#define CLOCKHZ 1000000
#define BUS_ADDRESS(address) (address)

extern double g_now;           // microseconds
void Pass(double microseconds);

struct CLogger {
  static CLogger *Get(void) { static CLogger logger; return &logger; }
  void Write(const char *, int, const char *, ...) {}
};
struct CMemorySystem {
  static void *HeapAllocate(size_t size, int) { return malloc(size); }
  static void HeapFree(void *block) { free(block); }
};
struct CTimer {
  static u64 GetClockTicks64(void) { return (u64)g_now; }
};
struct CScheduler {
  static CScheduler *Get(void) { static CScheduler scheduler; return &scheduler; }
  void Yield(void) { Pass(50); }
};
inline void CleanAndInvalidateDataCacheRange(uintptr, size_t) {}

#endif
