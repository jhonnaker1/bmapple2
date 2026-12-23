#
# Builds the PC test harness for the emulator port (see host_sim.c).
#
#   make -C tools/hostsim
#   tools/hostsim/run_tests.sh
#

ROOT := ../..
KEGS := $(ROOT)/third_party/kegs/src
ZLIB := $(ROOT)/third_party/zlib
include $(ROOT)/src/port/kegs.mk

CC ?= cc
CFLAGS = -O2 -g -std=gnu11 -I $(KEGS) -I $(ROOT)/src/port -DBMAPPLE2_HOST_LIBC

OUT := build
OBJS := $(addprefix $(OUT)/kegs/,$(KEGS_SRCS:.c=.o) $(KEGS_HOST_SRCS:.c=.o)) \
        $(OUT)/port/platform.o $(OUT)/port/keymap.o $(OUT)/port/joystick.o \
        $(OUT)/port/snddrv.o $(OUT)/port/menu.o $(OUT)/port/osd.o \
        $(OUT)/port/scc_socket_driver.o $(OUT)/port/usbsticks.o \
        $(OUT)/port/fswrap.o $(OUT)/port/imgfile.o $(OUT)/port/smartport.o $(OUT)/port/fujinet.o \
        $(OUT)/port/screen_capture.o $(OUT)/port/web_media.o \
        $(OUT)/port/menu_profiles.o $(OUT)/port/profile_summary.o \
        $(addprefix $(OUT)/bmapple2/,settings.o profiles/profile_boot.o profiles/profile_kv.o profiles/profile_store.o sdcard/sd_fs_file.o) \
        $(OUT)/sd_fs_posix.o \
        $(addprefix $(OUT)/zlib/,adler32.o crc32.o zutil.o deflate.o trees.o) \
        $(OUT)/host_sim.o $(OUT)/live.o

BMAPPLE2_HEADERS := $(ROOT)/src/settings.h $(wildcard $(ROOT)/src/profiles/*.h) \
                    $(ROOT)/src/port/profile_summary.h $(ROOT)/src/sdcard/sd_fs.h

all: $(OUT)/bmapple2_sim $(OUT)/imgfile_test

$(OUT)/imgfile_test: imgfile_test.c $(ROOT)/src/port/imgfile.c $(ROOT)/src/port/imgfile.h $(ROOT)/src/host.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Wall -Wextra -o $@ $<

$(OUT)/port/platform.o $(OUT)/port/fswrap.o $(OUT)/port/smartport.o $(OUT)/port/imgfile.o: $(ROOT)/src/port/imgfile.h

$(OUT)/bmapple2_sim: $(OBJS)
	$(CC) -o $@ $(OBJS) -lm

$(OUT)/kegs/clock.o: $(KEGS)/clock.c
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) $(KEGS_CLOCK_RENAMES) -w -c -o $@ $<

# KEGS's config.c opens config.kegs through fswrap.c, as on the Pi, for the
# profiles' own ones; it and iwm.c close the disk images through it.
$(OUT)/kegs/config.o $(OUT)/kegs/iwm.o: $(OUT)/kegs/%.o: $(KEGS)/%.c wrap_open.h
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) -include $(CURDIR)/wrap_open.h -w -c -o $@ $<

$(OUT)/kegs/%.o: $(KEGS)/%.c
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) -w -c -o $@ $<

# KEGS's code, changed: KEGS's warnings are its own.
$(OUT)/port/scc_socket_driver.o: $(ROOT)/src/port/scc_socket_driver.c $(ROOT)/src/host.h
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) -w -c -o $@ $<

$(OUT)/port/smartport.o: $(ROOT)/src/port/smartport.c $(ROOT)/src/port/bmapple2.h $(ROOT)/src/host.h
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) -w -c -o $@ $<

$(OUT)/port/%.o: $(ROOT)/src/port/%.c $(ROOT)/src/port/bmapple2.h \
                 $(ROOT)/src/port/osd.h $(ROOT)/src/port/screen_capture.h $(ROOT)/src/port/web_media.h \
                 $(BMAPPLE2_HEADERS) $(ROOT)/src/host.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Wall -Wextra -Wno-unused-parameter -c -o $@ $<

$(OUT)/port/screen_capture.o: CFLAGS += -DZ_SOLO -I $(ZLIB)

$(OUT)/zlib/%.o: $(ZLIB)/%.c
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) -DZ_SOLO -w -c -o $@ $<

$(OUT)/bmapple2/%.o: $(ROOT)/src/%.c $(BMAPPLE2_HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Wall -Wextra -c -o $@ $<

# The card is the directory the simulator runs in.
$(OUT)/sd_fs_posix.o: $(ROOT)/tools/sdcard/sd_fs_posix.c $(ROOT)/src/sdcard/sd_fs.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Wall -c -o $@ $<

$(OUT)/host_sim.o: host_sim.c live.h $(ROOT)/src/settings.h $(ROOT)/src/port/web_media.h $(ROOT)/src/host.h $(ROOT)/src/port/screen_capture.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Wall -c -o $@ $<

$(OUT)/live.o: live.c live.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Wall -Wextra -DLIVE_HTML=\"$(abspath live.html)\" -c -o $@ $<

clean:
	rm -rf $(OUT)

.PHONY: all clean
