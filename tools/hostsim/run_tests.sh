#!/bin/bash
#
# run_tests.sh
#
# BMA800XL - A bare metal Atari 800XL emulator for Raspberry Pi
# Copyright (C) 2026 aminch <https://github.com/aminch>
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
# Modified for BMApple2.
#
# Runs the emulator port on the PC (see host_sim.c) through a set of
# scripted tests and checks the results.
#
#   tools/hostsim/run_tests.sh
#   BMAPPLE2_ROMS=/path/to/roms tools/hostsim/run_tests.sh
#
# The tests run a small stand-in ROM (make_test_rom.py), which KEGS runs as
# an Apple IIe, since the real ROMs can't be shipped. With BMAPPLE2_ROMS set
# to a folder holding a real IIgs ROM (ROM.01 or ROM.03, as in the SD card's
# roms folder), the IIgs is tested too. Output, including screenshots
# (.ppm), goes to tools/hostsim/out/.
#

set -u

HERE=$(cd "$(dirname "$0")" && pwd)
OUT=$HERE/out
SIM=$HERE/build/bmapple2_sim

make -s -C "$HERE" -j"$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2)" || exit 1

rm -rf "$OUT"
mkdir -p "$OUT/testroms"
python3 "$HERE/make_test_rom.py" "$OUT/testroms" > /dev/null || exit 1

FAILED=0
pass() { echo "PASS  $1"; }
fail() { echo "FAIL  $1: $2"; FAILED=$((FAILED + 1)); }

# run NAME REFRESH ROMS CMDLINE SCRIPT: runs the simulator in out/NAME, a
# stand-in SD card with ROMS as its roms folder.
run() {
    local name=$1 refresh=$2 roms=$3 cmdline=$4 script=$5
    mkdir -p "$OUT/$name"
    ln -s "$roms" "$OUT/$name/roms"
    (cd "$OUT/$name" && printf "$script" | BMAPPLE2_REFRESH=$refresh \
        BMAPPLE2_CMDLINE="root=. $cmdline" "$SIM" > log.txt 2>&1)
}

# check_log NAME REGEX MESSAGE: the log must contain REGEX
check_log() {
    if grep -Eq "$2" "$OUT/$1/log.txt"; then
        pass "$1: $3"
    else
        fail "$1" "$3 (see out/$1/log.txt)"
    fi
}

# no_underruns NAME: the sound output never ran dry
no_underruns() {
    if grep -q "audio underrun" "$OUT/$1/log.txt"; then
        fail "$1" "audio underrun (see out/$1/log.txt)"
    else
        pass "$1: no audio underruns"
    fi
}

# check_audio NAME: no underruns, sound was made, every frame presented
check_audio() {
    local log=$OUT/$1/log.txt line frame presented changes
    no_underruns "$1"
    line=$(grep "frames presented" "$log" | tail -1)
    frame=$(echo "$line" | sed 's/.*frame \([0-9]*\):.*/\1/')
    presented=$(echo "$line" | sed 's/.*: \([0-9]*\) frames presented/\1/')
    if [ -n "$frame" ] && [ "${presented:-0}" -ge "$frame" ]; then
        pass "$1: no dropped frames ($presented/$frame)"
    else
        fail "$1" "frames presented: $line"
    fi
    changes=$(grep "changing samples" "$log" | tail -1 | sed 's/.*changing samples \([0-9]*\).*/\1/')
    if [ "${changes:-0}" -gt 0 ]; then
        pass "$1: sound output"
    else
        fail "$1" "no sound reached the output"
    fi
}

# same NAME A B / differ NAME A B: compare two screenshots of out/NAME,
# leaving out the top 100 lines, where the test ROM counts frames.
screens_equal() {
    python3 - "$1" "$2" <<'EOF'
import sys
def body(path):
    data = open(path, 'rb').read()
    fields, pos = [], 0
    while len(fields) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        end = pos
        while not data[end:end + 1].isspace():
            end += 1
        fields.append(data[pos:end])
        pos = end
    width = int(fields[1])
    return data[pos + 1 + 100 * width * 3:]
sys.exit(0 if body(sys.argv[1]) == body(sys.argv[2]) else 1)
EOF
}
same() {
    if [ -f "$OUT/$1/$2.ppm" ] && [ -f "$OUT/$1/$3.ppm" ] && screens_equal "$OUT/$1/$2.ppm" "$OUT/$1/$3.ppm"; then
        pass "$1: $2 and $3 are the same"
    else
        fail "$1" "$2 and $3 differ"
    fi
}
differ() {
    if [ -f "$OUT/$1/$2.ppm" ] && [ -f "$OUT/$1/$3.ppm" ] && ! screens_equal "$OUT/$1/$2.ppm" "$OUT/$1/$3.ppm"; then
        pass "$1: $2 and $3 differ"
    else
        fail "$1" "$2 and $3 should differ"
    fi
}

# has_colour NAME FILE R G B MESSAGE: the screenshot has a pixel of that colour
has_colour() {
    if python3 - "$OUT/$1/$2.ppm" "$3" "$4" "$5" <<'EOF'
import sys
data = open(sys.argv[1], 'rb').read()
fields, pos = [], 0
while len(fields) < 4:
    while data[pos:pos + 1].isspace():
        pos += 1
    end = pos
    while not data[end:end + 1].isspace():
        end += 1
    fields.append(data[pos:end])
    pos = end
pixels = data[pos + 1:]
want = bytes(int(v) for v in sys.argv[2:5])
sys.exit(0 if any(pixels[i:i + 3] == want for i in range(0, len(pixels), 3)) else 1)
EOF
    then
        pass "$1: $6"
    else
        fail "$1" "$6 (no $3,$4,$5 pixel in $2.ppm)"
    fi
}

TESTROMS=$OUT/testroms

# USB HID usages used below.
F10=0x43 DOWN=0x51 ENTER=0x28 ESC=0x29 POWER=0x66

echo "Sockets"
# On the Pi the C library's socket calls hold its open files' lock while
# they wait, and can't be made non-blocking: the port (and its copy of
# KEGS's modem driver) must use host_tcp_* instead.
if grep -nE '(^|[^_a-zA-Z])(connect|recv|send|socket|accept|bind|listen|gethostbyname|getaddrinfo)\(' "$HERE/../../src/port/"*.c > /dev/null; then
    fail sockets "src/port calls the C library's sockets (use host_tcp_*)"
else
    pass "sockets: the port uses host_tcp_*, not the C library's sockets"
fi
if grep -q "scc_socket_driver.c" "$HERE/../../src/port/kegs.mk" && \
   grep -A40 "^KEGS_SRCS" "$HERE/../../src/port/kegs.mk" | grep -q "scc_socket_driver.c"; then
    fail sockets "KEGS's own scc_socket_driver.c is built (src/port's copy replaces it)"
else
    pass "sockets: KEGS's scc_socket_driver.c is replaced by src/port's"
fi

echo "Boot, locked to a 60 Hz display"
run boot 60 "$TESTROMS" "" '120 shot a.ppm\n121 shot b.ppm\n600 audio\n601 quit\n'
check_log boot "machine 59\.9[0-9] Hz, synchronised to the display" "locked to 60 Hz"
check_log boot "created .*config\.kegs" "a new card gets a config.kegs"
check_log boot "Read: 32768 bytes of ROM" "the stand-in IIe ROM was loaded"
check_audio boot
if cmp -s "$OUT/boot/a.ppm" "$OUT/boot/b.ppm"; then
    fail boot "the frame counter didn't move from one frame to the next"
else
    pass "boot: a new frame every display refresh"
fi

echo "Sound on a 60 Hz display, at 44.1 and 48 kHz"
# The IIe's 59.92 Hz locked to 60 Hz runs 0.13% fast: the sound must be
# slowed to fit, never cut off with the buffer full (which clicks), at the
# VideoCore's 44.1 kHz and the Pi 4 and 5's 48 kHz. (Dropping a frame of
# sound now and then filled it within a minute.)
for rate in 44100 48000; do
    BMAPPLE2_SIM_RATE=$rate run sound$rate 60 "$TESTROMS" "" '2400 audio\n2401 quit\n'
    line=$(grep "audio written" "$OUT/sound$rate/log.txt" | tail -1)
    max=$(echo "$line" | sed 's/.*after write max \([0-9]*\).*/\1/')
    cap=$(grep "sound open" "$OUT/sound$rate/log.txt" | head -1 | sed 's/.*, \([0-9]*\) frames.*/\1/')
    if [ -n "$max" ] && [ -n "$cap" ] && [ "$max" -le $((cap * 90 / 100)) ]; then
        pass "sound$rate: the sound buffer never fills ($max of $cap)"
    else
        fail sound$rate "the sound buffer filled: $line (capacity $cap)"
    fi
    check_audio sound$rate
done

echo "On a 50 Hz display"
run timer 50 "$TESTROMS" "" '600 audio\n601 quit\n'
check_log timer "timer paced" "falls back to timer pacing"
no_underruns timer

echo "Keyboard"
run keys 60 "$TESTROMS" "" '120 shot idle.ppm\n130 key 0x04 1\n140 shot a.ppm\n141 key 0x04 0\n150 shot idle2.ppm\n151 quit\n'
differ keys idle a
same keys idle idle2
# Caps Lock locks, as the Apple's key does: pressed and let go, it stays
# down for KEGS ($C025 bit 2) with the keyboard's light on; pressed and let
# go again, it's up and the light off.
run capslock 60 "$TESTROMS" "" '120 c025\n130 key 0x39 1\n135 key 0x39 0\n140 c025\n150 key 0x39 1\n155 key 0x39 0\n160 c025\n161 quit\n'
# Bit 2 of each reading (bit 5 is the IIgs's "modifier changed" latch).
caps=""
for v in $(grep "c025" "$OUT/capslock/log.txt" | awk '{print $NF}'); do
    caps="$caps$(( (0x$v >> 2) & 1 )) "
done
if [ "$caps" = "0 1 0 " ] && grep -q "frame 13[0-9]: Caps Lock light on" "$OUT/capslock/log.txt" \
   && grep -q "frame 15[0-9]: Caps Lock light off" "$OUT/capslock/log.txt"; then
    pass "capslock: a press locks it on (light on), the next lets it up (light off)"
else
    fail capslock "Caps Lock in \$C025 went $caps (expected 0 1 0), or the light didn't follow (see out/capslock/log.txt)"
fi
# Gamepad X is button 0, as A is, typing nothing; Y button 1. With
# pad_keys=1, X types Space and is no button.
# The stand-in ROM shows the buttons: X's screen must be A's (button 0,
# no key typed).
padx_script='120 pad 0 0\n125 shot idle.ppm\n130 pad 0 0x0004\n135 buttons\n140 shot x.ppm\n141 pad 0 0x0008\n145 buttons\n146 pad 0 0\n150 shot idle2.ppm\n160 pad 0 0x0001\n170 shot a.ppm\n171 pad 0 0\n172 quit\n'
run padx 60 "$TESTROMS" "" "$padx_script"
same padx a x
check_log padx "frame 135: buttons 1$" "X is button 0"
check_log padx "frame 145: buttons 2$" "Y is button 1"
run padkeys 60 "$TESTROMS" "pad_keys=1" "$padx_script"
differ padkeys idle x
same padkeys idle idle2
check_log padkeys "frame 135: buttons 0$" "with pad_keys=1, X types Space and is no button"

echo "Joysticks: analog stick, D-pad, GPIO"
# Full left on the stick, the D-pad and a GPIO joystick all read paddle 0
# as 0; half way on the stick reads in between. Fire is button 0.
run joy 60 "$TESTROMS" "" '120 pad 0 0\n120 axis 0 32768 32768\n140 shot centre.ppm\n150 axis 0 0 32768\n170 shot stick.ppm\n175 axis 0 16384 32768\n190 shot half.ppm\n200 axis 0 32768 32768\n200 pad 0 0x4000\n220 shot dpad.ppm\n230 pad 0 0\n230 gpio 0 0x04\n250 shot gpio.ppm\n260 gpio 0 0x10\n280 shot fire.ppm\n290 gpio 0 0\n310 shot centre2.ppm\n311 quit\n'
differ joy centre stick
differ joy stick half
differ joy centre half
same joy stick dpad
same joy dpad gpio
differ joy centre fire
same joy centre centre2

echo "Menu (F10)"
# Down four times (past Reset, Restart and Machine) to Video, which opens.
run menu 60 "$TESTROMS" "" "120 shot before.ppm\n130 key $F10 1\n131 key $F10 0\n150 shot menu.ppm\n160 key $DOWN 1\n161 key $DOWN 0\n162 key $DOWN 1\n163 key $DOWN 0\n164 key $DOWN 1\n165 key $DOWN 0\n166 key $DOWN 1\n167 key $DOWN 0\n170 key $ENTER 1\n171 key $ENTER 0\n190 shot video.ppm\n200 key $F10 1\n201 key $F10 0\n230 shot after.ppm\n231 quit\n"
has_colour menu menu 255 129 0 "the menu shows its selection bar"
differ menu menu video
same menu before after

echo "Screen size"
# Menu, Video, Screen Size, down two from 100% to 90%: saved as scale=0.90
# (for a TV that cuts off the edges).
run size 60 "$TESTROMS" "" "130 key $F10 1\n131 key $F10 0\n140 key $DOWN 1\n141 key $DOWN 0\n142 key $DOWN 1\n143 key $DOWN 0\n144 key $DOWN 1\n145 key $DOWN 0\n146 key $DOWN 1\n147 key $DOWN 0\n150 key $ENTER 1\n151 key $ENTER 0\n160 key $DOWN 1\n161 key $DOWN 0\n170 key $ENTER 1\n171 key $ENTER 0\n180 key $DOWN 1\n181 key $DOWN 0\n182 key $DOWN 1\n183 key $DOWN 0\n190 key $ENTER 1\n191 key $ENTER 0\n200 shot video.ppm\n201 quit\n"
if grep -q "^scale=0.90" "$OUT/size/bmapple2.cfg" 2>/dev/null; then
    pass "size: Video > Screen Size 90% saved as scale=0.90"
else
    fail size "scale=0.90 not in bmapple2.cfg (see out/size/log.txt)"
fi

echo "GPIO joysticks in the menu"
# Down four times and fire on GPIO joystick 1: the same page as Down and
# Enter on the keyboard (Video).
run gpiomenu 60 "$TESTROMS" "gpio_joysticks=1" "130 key $F10 1\n131 key $F10 0\n136 shot menu.ppm\n140 gpio 0 0x02\n142 gpio 0 0\n146 gpio 0 0x02\n148 gpio 0 0\n152 gpio 0 0x02\n154 gpio 0 0\n158 gpio 0 0x02\n160 gpio 0 0\n170 gpio 0 0x10\n172 gpio 0 0\n190 shot gpio.ppm\n191 quit\n"
run keymenu 60 "$TESTROMS" "gpio_joysticks=1" "130 key $F10 1\n131 key $F10 0\n140 key $DOWN 1\n141 key $DOWN 0\n146 key $DOWN 1\n147 key $DOWN 0\n152 key $DOWN 1\n153 key $DOWN 0\n158 key $DOWN 1\n159 key $DOWN 0\n170 key $ENTER 1\n171 key $ENTER 0\n190 shot keys.ppm\n191 quit\n"
cp "$OUT/keymenu/keys.ppm" "$OUT/gpiomenu/keys.ppm" 2>/dev/null
differ gpiomenu menu gpio
same gpiomenu gpio keys

echo "Gamepad opens the menu"
run padmenu 60 "$TESTROMS" "" '120 pad 0 0\n130 pad 0 0x0100\n135 pad 0 0\n150 shot menu.ppm\n151 quit\n'
has_colour padmenu menu 255 129 0 "Home opens the menu"

echo "The power key (Pi 400: Fn+F10) shuts down"
run powerkey 60 "$TESTROMS" "" "150 key $POWER 1\n152 key $POWER 0\n250 quit\n"
check_log powerkey "Shutting down" "the power key while playing"
check_log powerkey "power off requested" "the power key powers off"
run powerkeymenu 60 "$TESTROMS" "" "150 key $F10 1\n152 key $F10 0\n180 key $POWER 1\n182 key $POWER 0\n250 quit\n"
check_log powerkeymenu "power off requested" "the power key in the menu powers off"

echo "Web UI requests"
run reboot 60 "$TESTROMS" "" '120 webui reboot\n200 quit\n'
check_log reboot "reboot requested" "reboots"
run coldstart 60 "$TESTROMS" "" '120 webui coldstart\n200 quit\n'
check_log coldstart "Web UI: restart" "restarts the machine"

echo "Web UI starts disk images from the right slot"
mkdir -p "$OUT/disks"
python3 - "$OUT/disks" <<'EOF'
import sys
d = sys.argv[1]
for name, size in (('game.dsk', 143360), ('disk.po', 819200), ('hard.hdv', 4 * 1024 * 1024)):
    with open(d + '/' + name, 'wb') as f:
        f.truncate(size)
# A WOZ 2 header and the start of its INFO chunk: disk type 2, a 3.5" disk.
woz = bytearray(b'WOZ2\xff\n\r\n' + bytes(4) + b'INFO' + (60).to_bytes(4, 'little') + bytes(60))
woz[21] = 2
open(d + '/disk35.woz', 'wb').write(woz)
EOF
run start 60 "$TESTROMS" "" "120 run $OUT/disks/game.dsk\n200 run $OUT/disks/disk.po\n280 run $OUT/disks/hard.hdv\n360 run $OUT/disks/disk35.woz\n440 quit\n"
check_log start "starting .*game\.dsk from slot 6" "a 5.25\" disk goes in slot 6"
check_log start "starting .*disk\.po from slot 5" "an 800K disk goes in slot 5"
check_log start "starting .*hard\.hdv from slot 7" "a hard disk goes in slot 7"
check_log start "starting .*disk35\.woz from slot 5" "a 3.5\" WOZ disk goes in slot 5"
check_log start "Inserting disk .*hard\.hdv.* in slot 7" "KEGS mounts it"

echo "USB sticks"
# Stick 1 is the folder usb/. KEGS's file browser lists it as the folder
# USB: in the card's top folder while it is in (fswrap.c, as on the Pi), and
# /USB:/x is the stick's x. A hard disk on the stick and a 5.25" disk on
# the card, from config.kegs: pulling the stick out ejects the first only,
# and config.kegs keeps both for the next boot.
mkdir -p "$OUT/usbsticks/usb/games" "$OUT/usbsticks/disks"
head -c 4194304 /dev/zero > "$OUT/usbsticks/usb/hard.hdv"
head -c 143360 /dev/zero > "$OUT/usbsticks/disks/game.dsk"
printf 's6d1 = disks/game.dsk\ns7d1 = usb/hard.hdv\n' > "$OUT/usbsticks/config.kegs"
BMAPPLE2_USB=1 run usbsticks 60 "$TESTROMS" "" '100 ls .\n101 stat ./USB:\n102 stat ./USB:/hard.hdv\n103 ls ./USB:/\n104 stat ./USB2:\n300 usb 1 0\n360 ls .\n361 stat ./USB:\n400 quit\n'
check_log usbsticks "ls \.:.* disks.* USB:$" "the card's top folder lists the stick as USB:"
check_log usbsticks "stat \./USB:: dir" "USB: is a folder"
check_log usbsticks "stat \./USB:/hard\.hdv: file" "and /USB:/hard.hdv the stick's file"
check_log usbsticks "ls \./USB:/:.* games" "USB: lists the stick's files"
check_log usbsticks "stat \./USB2:: missing" "USB2:, with no second stick, isn't there"
check_log usbsticks "Inserting disk .*hard\.hdv.* in slot 7" "a hard disk on the stick is mounted"
check_log usbsticks "Ejecting dsk: usb/hard\\.hdv" "pulling the stick out ejects its disk"
check_log usbsticks "USB stick USB: removed: 1 ejected" "and not the card's"
check_log usbsticks "frame 360: ls \.: [^U]*$" "and USB: is gone from the listing"
check_log usbsticks "frame 361: stat \./USB:: missing" "and from stat()"
if grep -q "^s7d1 = usb/hard.hdv" "$OUT/usbsticks/config.kegs" 2>/dev/null; then
    pass "usbsticks: config.kegs keeps the stick's disk for the next boot"
else
    fail usbsticks "the stick's disk was taken out of config.kegs"
fi

echo "ROMs made from MAME's ROM chips"
# Stand-in chips: the IIgs ROM 3's 341-0728 and 341-0748 (each half of the
# second marked), and the IIe's three. Only the arrangement is checked.
mkdir -p "$OUT/mameroms"
python3 - "$OUT/mameroms" <<'EOF'
import sys
d = sys.argv[1] + '/'
open(d + '341-0728', 'wb').write(b'\x28' * 0x20000)
open(d + '341-0748', 'wb').write(b'\x48' * 0x10000 + b'\x49' * 0x10000)
open(d + '342-0304-a.e10', 'wb').write(b'\xcd' * 0x2000)
open(d + '342-0303-a.e8', 'wb').write(b'\xef' * 0x2000)
open(d + '341-0027-a.p5', 'wb').write(b'\x27' * 0x100)
EOF
run mame 60 "$OUT/mameroms" "" '100 quit\n'
check_log mame "made .*roms/ROM\.03" "ROM.03 made"
check_log mame "made .*roms/APPLE2E\.ROM" "APPLE2E.ROM made"
if python3 - "$OUT/mameroms" <<'EOF'
import sys
d = sys.argv[1] + '/'
gs = open(d + 'ROM.03', 'rb').read()
e = open(d + 'APPLE2E.ROM', 'rb').read()
ok = (gs == b'\x28' * 0x20000 + b'\x49' * 0x10000 + b'\x48' * 0x10000 and
      e == bytes(0x600) + b'\x27' * 0x100 + bytes(0x4000 - 0x700) + b'\xcd' * 0x2000 + b'\xef' * 0x2000)
sys.exit(0 if ok else 1)
EOF
then
    pass "mame: the chips are where KEGS expects them"
else
    fail mame "ROM.03 or APPLE2E.ROM is laid out wrong"
fi

echo "Settings are saved"
# Menu, Video, CRT Effect (on, three down past Monitor, Screen Size and
# Frame Lock), close.
run settings 60 "$TESTROMS" "" "120 key $F10 1\n121 key $F10 0\n130 key $DOWN 1\n131 key $DOWN 0\n132 key $DOWN 1\n133 key $DOWN 0\n134 key $DOWN 1\n135 key $DOWN 0\n136 key $DOWN 1\n137 key $DOWN 0\n140 key $ENTER 1\n141 key $ENTER 0\n150 key $DOWN 1\n151 key $DOWN 0\n152 key $DOWN 1\n153 key $DOWN 0\n154 key $DOWN 1\n155 key $DOWN 0\n160 key $ENTER 1\n161 key $ENTER 0\n170 key $F10 1\n171 key $F10 0\n200 quit\n"
if grep -q "^crt_shader=1" "$OUT/settings/bmapple2.cfg" 2>/dev/null; then
    pass "settings: Video > CRT Effect saved to bmapple2.cfg"
else
    fail settings "crt_shader=1 not in bmapple2.cfg"
fi

echo "Wi-Fi settings keep the key"
# wpa_supplicant.conf with a key worked out from the password (64 hex
# digits, not in quotes), then one with a password that has a " in it.
# Menu, Network (six down), Wi-Fi Country (four down), Return twice: the
# country is saved again, and the key must be written back as it was.
wifi_keys() {
    local f=120 k script=""
    for k in F10 DOWN DOWN DOWN DOWN DOWN DOWN ENTER DOWN DOWN DOWN DOWN ENTER ENTER; do
        eval "k=\$$k"
        script="$script$f key $k 1\n$((f + 1)) key $k 0\n"
        f=$((f + 10))
    done
    printf '%s' "${script}400 quit\n"
}
HEXKEY=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef
mkdir -p "$OUT/wifihex" "$OUT/wifiquote"
printf '# original\ncountry=GB\n\nnetwork={\n\tssid="home"\n\tpsk=%s\n\tkey_mgmt=WPA-PSK\n}\n' "$HEXKEY" > "$OUT/wifihex/wpa_supplicant.conf"
printf '# original\ncountry=GB\n\nnetwork={\n\tssid="home"\n\tpsk="say "hi" 123"\n\tkey_mgmt=WPA-PSK\n}\n' > "$OUT/wifiquote/wpa_supplicant.conf"
run wifihex 60 "$TESTROMS" "" "$(wifi_keys)"
run wifiquote 60 "$TESTROMS" "" "$(wifi_keys)"
for name in wifihex wifiquote; do
    if grep -q '^# original' "$OUT/$name/wpa_supplicant.conf"; then
        fail $name "wpa_supplicant.conf wasn't written again (the menu keys missed)"
    fi
done
if grep -q "^	psk=$HEXKEY\$" "$OUT/wifihex/wpa_supplicant.conf" && \
   grep -q '^country=GB' "$OUT/wifihex/wpa_supplicant.conf"; then
    pass "wifihex: a 64-digit key is written back whole, without quotes"
else
    fail wifihex "the key was changed (see out/wifihex/wpa_supplicant.conf)"
fi
if grep -q '^	psk="say "hi" 123"$' "$OUT/wifiquote/wpa_supplicant.conf"; then
    pass "wifiquote: a password with a \" in it is written back whole"
else
    fail wifiquote "the password was changed (see out/wifiquote/wpa_supplicant.conf)"
fi

echo "Esc in the Machine menu goes back to the menu"
# Menu, Machine (three down), Esc, then Video (one down) and its CRT
# Effect (three down): saved only if the menu stayed open.
esc_keys() {
    local f=120 k script=""
    for k in F10 DOWN DOWN DOWN ENTER ESC DOWN ENTER DOWN DOWN DOWN ENTER; do
        eval "k=\$$k"
        script="$script$f key $k 1\n$((f + 1)) key $k 0\n"
        f=$((f + 10))
    done
    printf '%s' "${script}400 quit\n"
}
ESC=0x29 run machineesc 60 "$TESTROMS" "" "$(ESC=0x29 esc_keys)"
if grep -q "^crt_shader=1" "$OUT/machineesc/bmapple2.cfg" 2>/dev/null; then
    pass "machineesc: the menu stays open"
else
    fail machineesc "the menu closed (crt_shader=1 not in bmapple2.cfg)"
fi

echo "Disks from the web UI"
# Put in and taken out without a restart, also while the menu is open; an
# image is only ever in one drive, however its path is written.
D=$OUT/webdisks
mkdir -p "$D/disks"
head -c 143360 /dev/zero > "$D/disks/one.dsk"
head -c 143360 /dev/zero > "$D/disks/two.dsk"
head -c 819200 /dev/zero > "$D/disks/big.po"
head -c 4194304 /dev/zero > "$D/disks/hard.hdv"
printf 's6d1 = disks/one.dsk\n' > "$D/config.kegs"
run webdisks 60 "$TESTROMS" "" "100 drives\n110 insert 6 2 ./disks/two.dsk\n111 insert 5 1 ./disks/big.po\n112 insert 7 3 ./disks/hard.hdv\n120 drives\n130 insert 6 2 ./disks/one.dsk\n140 drives\n150 eject 7 3\n151 insert 6 1 ./disks/gone.dsk\n152 insert 6 3 ./disks/two.dsk\n160 drives\n170 key $F10 1\n171 key $F10 0\n180 eject 6 2\n200 drives\n220 key $DOWN 1\n221 key $DOWN 0\n230 shot menu.ppm\n240 key $F10 1\n241 key $F10 0\n300 quit\n"
check_log webdisks "drives s5d1= s5d2= s6d1=disks/one\.dsk s6d2= fujinet=0" "the drives are listed"
check_log webdisks "drives s5d1=\./disks/big\.po s5d2= s6d1=disks/one\.dsk s6d2=\./disks/two\.dsk s7d3=\./disks/hard\.hdv fujinet=0" "disks go in slots 5, 6 and 7"
check_log webdisks "drives s5d1=\./disks/big\.po s5d2= s6d1= s6d2=\./disks/one\.dsk s7d3=" "an image put in another drive leaves the first"
check_log webdisks "drives s5d1=\./disks/big\.po s5d2= s6d1= s6d2=\./disks/one\.dsk fujinet=0" "a hard disk is ejected; a missing file changes nothing"
check_log webdisks "insert request: refused" "a drive the slot hasn't got is refused"
check_log webdisks "frame 20[0-9]: drives s5d1=\./disks/big\.po s5d2= s6d1= s6d2= fujinet=0" "a disk is ejected while the menu is open"
if grep -q "^s5d1 = \./disks/big\.po" "$D/config.kegs" && grep -q "^s6d2 = #" "$D/config.kegs"; then
    pass "webdisks: config.kegs has them for the next boot"
else
    fail webdisks "config.kegs isn't up to date (see out/webdisks/config.kegs)"
fi

echo "Profiles"
# boot N SCRIPT: a boot of the card in out/profiles, its log in logN.txt.
boot() {
    (cd "$OUT/profiles" && printf "$2" | BMAPPLE2_REFRESH=60 BMAPPLE2_CMDLINE="root=." "$SIM" > "log$1.txt" 2>&1)
}
# press FRAME USAGE...: presses the keys, ten frames apart.
press() {
    local f=$1 k; shift
    for k in "$@"; do printf '%d key %s 1\\n%d key %s 0\\n' "$f" "$k" "$((f + 1))" "$k"; f=$((f + 10)); done
}
P=$OUT/profiles UP=0x52
mkdir -p "$P/disks"
ln -s "$TESTROMS" "$P/roms"
head -c 143360 /dev/zero > "$P/disks/main.dsk"
head -c 143360 /dev/zero > "$P/disks/game.dsk"
printf 'webui=0\nvolume=60\n' > "$P/bmapple2.cfg"
printf 's6d1 = disks/main.dsk\n' > "$P/config.kegs"
cp "$P/bmapple2.cfg" "$P/before.cfg"
# Menu, Profiles (seven down), New from Current Settings, a name.
TO_PROFILES="$F10 $DOWN $DOWN $DOWN $DOWN $DOWN $DOWN $DOWN $ENTER"
boot 1 "$(press 120 $TO_PROFILES $DOWN)\n218 shot menu.ppm\n$(press 220 $ENTER)\n240 type My Game\n$(press 300 $ENTER)\n500 quit\n"
cp "$P/config.kegs" "$P/before.kegs"
if grep -q "reboot requested" "$P/log1.txt" && grep -q "^profile=my-game" "$P/profiles/active.txt" 2>/dev/null &&
   grep -q "^name=My Game" "$P/profiles/my-game/profile.txt"; then
    pass "profiles: a new one is made and rebooted into"
else
    fail profiles "no new profile (see out/profiles/log1.txt)"
fi
G=$P/profiles/my-game
if grep -q "^volume=60" "$G/bmapple2.cfg" 2>/dev/null && ! grep -q "^webui" "$G/bmapple2.cfg" &&
   grep -q "^s6d1 = disks/main.dsk" "$G/config.kegs" 2>/dev/null && cmp -s "$P/bmapple2.cfg" "$P/before.cfg"; then
    pass "profiles: it has the settings and disks, without the shared ones, and Main's are untouched"
else
    fail profiles "wrong settings in the new profile or in Main's bmapple2.cfg"
fi
# In the profile: another disk, and CRT Effect on; then its page in Select.
boot 2 "100 drives\n101 insert 6 1 disks/game.dsk\n$(press 120 $F10 $DOWN $DOWN $DOWN $DOWN $ENTER $DOWN $DOWN $DOWN $ENTER $ESC)\n235 shot main.ppm\n$(press 240 $DOWN $DOWN $DOWN $ENTER $ENTER)\n295 shot select.ppm\n$(press 300 $DOWN $ENTER)\n325 shot page.ppm\n330 quit\n"
if grep -q "drives .*s6d1=disks/main.dsk" "$P/log2.txt" && grep -q "^s6d1 = disks/game.dsk" "$G/config.kegs" &&
   grep -q "^crt_shader=1" "$G/bmapple2.cfg" &&
   cmp -s "$P/bmapple2.cfg" "$P/before.cfg" && cmp -s "$P/config.kegs" "$P/before.kegs"; then
    pass "profiles: a disk and a setting changed in it are only its own"
else
    fail profiles "the changes aren't only in the profile (see out/profiles/log2.txt)"
fi
# A disk put in just before the reboot is kept: Select Profile, Main (the
# first), Switch and Reboot (above Back).
boot 3 "$(press 120 $TO_PROFILES $ENTER $ENTER $UP)\n235 shot switch.ppm\n238 insert 6 2 disks/main.dsk\n$(press 240 $ENTER)\n500 quit\n"
if grep -q "reboot requested" "$P/log3.txt" && grep -q "^profile=main" "$P/profiles/active.txt" &&
   grep -q "^s6d2 = disks/main.dsk" "$G/config.kegs"; then
    pass "profiles: switching back to Main, with the last disk change kept"
else
    fail profiles "didn't switch to Main (see out/profiles/log3.txt)"
fi
# Main has its own disk again. Delete Profile, the profile, Delete This
# Profile, Yes (above No).
boot 4 "100 drives\n$(press 120 $TO_PROFILES $DOWN $DOWN $ENTER $ENTER $UP $ENTER $UP)\n275 shot delete.ppm\n$(press 280 $ENTER)\n320 quit\n"
if grep -q "drives .*s6d1=disks/main.dsk" "$P/log4.txt" && [ ! -e "$G" ] && [ -e "$P/disks/game.dsk" ] &&
   cmp -s "$P/bmapple2.cfg" "$P/before.cfg"; then
    pass "profiles: deleted, and Main's settings and the disks are still there"
else
    fail profiles "not deleted (see out/profiles/log4.txt)"
fi
# A profile that isn't there: Main starts.
printf 'profile=gone\n' > "$P/profiles/active.txt"
boot 5 "100 drives\n$(press 120 $TO_PROFILES)\n215 shot gone.ppm\n220 quit\n"
if grep -q "drives .*s6d1=disks/main.dsk" "$P/log5.txt"; then
    pass "profiles: Main starts in place of one that is gone"
else
    fail profiles "Main didn't start (see out/profiles/log5.txt)"
fi

echo "Time zones a half or three quarters of an hour off"
# timezone=330 (India): Menu, Network, Time Zone (seven down from Network),
# Return; the list opens at UTC+5:30, so one down and Return is UTC+5:45.
tz_keys() {
    local f=120 k script=""
    for k in F10 DOWN DOWN DOWN DOWN DOWN DOWN ENTER DOWN DOWN DOWN DOWN DOWN DOWN DOWN ENTER DOWN ENTER; do
        eval "k=\$$k"
        script="$script$f key $k 1\n$((f + 1)) key $k 0\n"
        f=$((f + 10))
    done
    printf '%s' "${script}400 quit\n"
}
run timezone 60 "$TESTROMS" "timezone=330" "$(tz_keys)"
if grep -q "^timezone=345" "$OUT/timezone/bmapple2.cfg" 2>/dev/null; then
    pass "timezone: UTC+5:30 is in the list, and UTC+5:45 after it"
else
    fail timezone "timezone=345 not in bmapple2.cfg"
fi

echo "The Network page's clock"
# Menu, Network, Sync Time Now (nine down from Network), a screenshot,
# Return, a screenshot: the clock line shows "(syncing)" by itself.
clock_keys() {
    local f=120 k script=""
    for k in F10 DOWN DOWN DOWN DOWN DOWN DOWN ENTER DOWN DOWN DOWN DOWN DOWN DOWN DOWN DOWN DOWN; do
        eval "k=\$$k"
        script="$script$f key $k 1\n$((f + 1)) key $k 0\n"
        f=$((f + 10))
    done
    printf '%s' "${script}$((f + 20)) shot before.ppm\n$((f + 21)) key $ENTER 1\n$((f + 22)) key $ENTER 0\n$((f + 50)) shot after.ppm\n$((f + 60)) quit\n"
}
BMAPPLE2_IP=192.168.1.50 run clock 60 "$TESTROMS" "network=wifi" "$(clock_keys)"
differ clock before after

echo "Screen captures (Print Screen, Shift+F10, and the web UI's)"
mkdir -p "$OUT/capture/screencaptures" "$OUT/capture/disks"
echo other > "$OUT/capture/screencaptures/000007-other-game.png"
python3 -c "open('$OUT/capture/disks/My Game (Disk 1).dsk', 'wb').write(bytes(143360))"
run capture 60 "$TESTROMS" "" "300 shot clean.ppm\n300 key 0x46 1\n302 key 0x46 0\n330 key 0xe1 1\n332 key $F10 1\n334 key $F10 0\n336 key 0xe1 0\n360 run ./disks/My Game (Disk 1).dsk\n400 webui capture\n400 capture-result\n400 webui capture\n405 capture-result\n420 key $F10 1\n421 key $F10 0\n440 webui capture\n450 capture-result\n460 quit\n"
check_log capture "Screen capture saved: .*/screencaptures/000008-apple-iie\.png" "Print Screen, numbered after the highest there"
check_log capture "Screen capture saved: .*/screencaptures/000009-apple-iie\.png" "Shift+F10, the next one"
check_log capture "screen capture result: pending" "the web UI waits for the file"
check_log capture "screen capture request: busy" "one web UI request at a time"
check_log capture "screen capture result: 000010-my-game-disk-1\.png" "the web UI gets the name, with the disk's"
check_log capture "screen capture result: 000011-my-game-disk-1\.png" "one while the menu is open"
run capturegreen 60 "$TESTROMS" "monitor=green" "300 shot clean.ppm\n300 key 0x46 1\n302 key 0x46 0\n330 quit\n"
for t in capture/000008 capturegreen/000001; do
    if python3 "$HERE/check_png.py" "$OUT/${t%/*}/screencaptures/${t#*/}-apple-iie.png" "$OUT/${t%/*}/clean.ppm"; then
        pass "${t%/*}: the PNG is the Apple's picture"
    else
        fail "${t%/*}" "wrong PNG (see out/${t%/*}/screencaptures)"
    fi
done
if [ "$(cat "$OUT/capture/screencaptures/000007-other-game.png")" = other ]; then
    pass "capture: files already there are left alone"
else
    fail capture "000007-other-game.png was changed"
fi
mkdir -p "$OUT/capturefail"
touch "$OUT/capturefail/screencaptures"
run capturefail 60 "$TESTROMS" "" '300 webui capture\n300 capture-result timeout\n310 webui capture\n320 capture-result\n330 quit\n'
check_log capturefail "screen capture result: timed out" "the web UI can give up"
check_log capturefail "screen capture result: failed" "the web UI hears of a failure"
check_log capturefail "Screen capture: cannot open" "a failure is logged"

echo "Monitors"
# Every lit pixel of a green monitor is green (red and blue the same, and
# less than green); amber is red, then green, no blue; white is grey.
run green 60 "$TESTROMS" "monitor=green" '120 shot a.ppm\n121 quit\n'
run amber 60 "$TESTROMS" "monitor=amber" '120 shot a.ppm\n121 quit\n'
run white 60 "$TESTROMS" "monitor=white" '120 shot a.ppm\n121 quit\n'
for m in green amber white; do
    if python3 - "$OUT/$m/a.ppm" "$m" <<'EOF'
import sys
data = open(sys.argv[1], 'rb').read()
fields, pos = [], 0
while len(fields) < 4:
    while data[pos:pos + 1].isspace():
        pos += 1
    end = pos
    while not data[end:end + 1].isspace():
        end += 1
    fields.append(data[pos:end])
    pos = end
px = data[pos + 1:]
lit = 0
for i in range(0, len(px), 3):
    r, g, b = px[i], px[i + 1], px[i + 2]
    if r + g + b == 0:
        continue
    lit += 1
    if sys.argv[2] == 'green' and not (abs(r - b) <= 8 and g > r):
        sys.exit(1)
    if sys.argv[2] == 'amber' and not (r >= g > b and b <= 8):
        sys.exit(1)
    if sys.argv[2] == 'white' and not (abs(r - g) <= 8 and abs(g - b) <= 8):
        sys.exit(1)
sys.exit(0 if lit > 100 else 1)
EOF
    then
        pass "$m: the picture is all $m"
    else
        fail "$m" "pixels that aren't $m in out/$m/a.ppm"
    fi
done
# The monitor is chosen in the menu (Video, Monitor, Green) and kept.
run monitormenu 60 "$TESTROMS" "" "120 key $F10 1\n121 key $F10 0\n130 key $DOWN 1\n131 key $DOWN 0\n132 key $DOWN 1\n133 key $DOWN 0\n134 key $DOWN 1\n135 key $DOWN 0\n136 key $DOWN 1\n137 key $DOWN 0\n140 key $ENTER 1\n141 key $ENTER 0\n150 key $ENTER 1\n151 key $ENTER 0\n160 key $DOWN 1\n161 key $DOWN 0\n162 key $DOWN 1\n163 key $DOWN 0\n170 key $ENTER 1\n171 key $ENTER 0\n180 key $F10 1\n181 key $F10 0\n200 quit\n"
if grep -q "^monitor=green" "$OUT/monitormenu/bmapple2.cfg" 2>/dev/null; then
    pass "monitormenu: Video > Monitor > Green saved to bmapple2.cfg"
else
    fail monitormenu "monitor=green not in bmapple2.cfg"
fi

echo "Volume"
run volume0 60 "$TESTROMS" "volume=0" '600 audio\n601 quit\n'
check_log volume0 "changing samples 0" "volume=0 is silent"
check_log boot "changing samples [1-9]" "the default volume isn't"

echo "Machine choice"
# With only the IIe's ROM, machine=iigs3 falls back to the IIe.
run machine 60 "$TESTROMS" "machine=iigs3" '100 quit\n'
check_log machine "Apple IIe, ROM .*roms/ROM" "a machine without a ROM falls back to one with"

echo "FujiNet (a stand-in, fake_fujinet.py)"
# The stand-in ROM boots slot 7 (make_test_rom.py boot7), and KEGS's s7d1
# holds local.po, whose boot block fills the screen with blocks. With
# FujiNet on, the stand-in FujiNet connects and slot 7 boots its first
# disk, whose boot block makes SmartPort calls and writes their results
# back to FujiNet (see fake_fujinet.py): a block read from its unit 2,
# the unit count (16 of KEGS's and FujiNet's 3), KEGS's s7d1 read as unit
# 4, and a control call.
FUJIPORT=19850
mkdir -p "$OUT/bootroms"
python3 "$HERE/make_test_rom.py" "$OUT/bootroms" boot7 > /dev/null
fuji_setup() {
    mkdir -p "$OUT/$1"
    python3 "$HERE/fake_fujinet.py" images "$OUT/$1" > "$OUT/$1/pattern5.hex"
    printf 's7d1 = local.po\n' > "$OUT/$1/config.kegs"
}
# local_screen NAME: TRUE if the screen is mostly blocks (local.po booted)
local_screen() {
    python3 - "$OUT/$1/a.ppm" <<'EOF'
import sys
data = open(sys.argv[1], 'rb').read().split(b'\n', 3)
px = data[3]
lit = sum(1 for i in range(0, len(px), 3) if px[i] > 128)
sys.exit(0 if lit > len(px) // 3 // 3 else 1)
EOF
}
fuji_setup fujinet
python3 "$HERE/fake_fujinet.py" serve $FUJIPORT "$OUT/fujinet" &
FUJIPID=$!
run fujinet 60 "$OUT/bootroms" "fujinet=1 fujinet_port=$FUJIPORT" '300 shot a.ppm\n301 quit\n'
wait $FUJIPID
check_log fujinet "FujiNet: connected, 3 devices" "FujiNet's units found"
if python3 - "$OUT/fujinet" <<'EOF'
import sys
d = sys.argv[1]
def block(u, b):
    return open('%s/written_%d_%d.bin' % (d, u, b), 'rb').read()
want = bytes.fromhex(open(d + '/pattern5.hex').read().strip())
assert block(2, 6) == want, 'block 5 not read back'
status = block(2, 7)
assert status[0] == 19, 'unit count %d, not 19' % status[0]
assert status[8] == 8 and status[9] == 0, 'X %d, error %d' % (status[8], status[9])
assert block(2, 8) == open(d + '/local.po', 'rb').read()[:512], "s7d1 not unit 4"
assert 'cmd 4 pcount 3 unit 3 params aa' in open(d + '/requests.txt').read()
assert 'data 0300414243' in open(d + '/requests.txt').read()
EOF
then
    pass "fujinet: booted FujiNet's disk; reads, writes, status, control reach it"
else
    fail fujinet "see out/fujinet/requests.txt"
fi
# FujiNet off: slot 7 is KEGS's alone, and boots local.po.
fuji_setup fujinet_off
run fujinet_off 60 "$OUT/bootroms" "" '300 shot a.ppm\n301 quit\n'
if local_screen fujinet_off; then
    pass "fujinet_off: slot 7 boots KEGS's s7d1"
else
    fail fujinet_off "local.po didn't boot (see out/fujinet_off/a.ppm)"
fi
# FujiNet on but not there: after fujinet_wait seconds, KEGS's s7d1.
fuji_setup fujinet_none
run fujinet_none 60 "$OUT/bootroms" "fujinet=1 fujinet_port=$FUJIPORT fujinet_wait=2" '400 shot a.ppm\n401 quit\n'
if local_screen fujinet_none; then
    pass "fujinet_none: no FujiNet, so slot 7 boots KEGS's s7d1 after the wait"
else
    fail fujinet_none "local.po didn't boot (see out/fujinet_none/a.ppm)"
fi
# FujiNet goes away at the boot block's read: the read fails (no wait for
# ever), and FujiNet's units are gone.
fuji_setup fujinet_gone
python3 "$HERE/fake_fujinet.py" serve $FUJIPORT "$OUT/fujinet_gone" vanish &
FUJIPID=$!
run fujinet_gone 60 "$OUT/bootroms" "fujinet=1 fujinet_port=$FUJIPORT" '300 shot a.ppm\n301 quit\n'
wait $FUJIPID
check_log fujinet_gone "FujiNet: FujiNet closed the connection; disconnected" "a FujiNet that goes away is let go"
check_log fujinet_gone "quit at frame 301" "and the Apple goes on"

echo "Hard disk images, read and written in big pieces (imgfile.c)"
mkdir -p "$OUT/imgfile" "$OUT/harddisk"
if (cd "$OUT/imgfile" && "$HERE/build/imgfile_test" > log.txt 2>&1); then
    grep "^PASS" "$OUT/imgfile/log.txt"
else
    grep "^FAIL" "$OUT/imgfile/log.txt"
    fail imgfile "see out/imgfile/log.txt"
fi
# A boot block that writes and reads 128 blocks (make_disk_test.py).
python3 "$HERE/make_disk_test.py" make "$OUT/harddisk/test.po"
printf 's7d1 = test.po\n' > "$OUT/harddisk/config.kegs"
run harddisk 60 "$OUT/bootroms" "" '500 webui reboot\n520 quit\n'
if python3 "$HERE/make_disk_test.py" check "$OUT/harddisk/test.po"; then
    pass "harddisk: the Apple's blocks are read and written right"
else
    fail harddisk "see out/harddisk/log.txt"
fi
check_log harddisk "Hard disk images: 129 reads in [1-9] pieces, .* 129 writes in ([1-9]|[1-3][0-9]) pieces" "in fewer, bigger pieces"

if [ -n "${BMAPPLE2_ROMS:-}" ]; then
    echo "Apple IIgs (real ROM from $BMAPPLE2_ROMS)"
    run iigs 60 "$BMAPPLE2_ROMS" "" '300 shot boot.ppm\n310 type PRINT "HELLO"\\n\n500 shot hello.ppm\n600 audio\n601 quit\n'
    check_log iigs "Read: (131072|262144) bytes of ROM" "IIgs ROM found"
    check_log iigs "machine 59\.9[0-9] Hz, synchronised to the display" "IIgs locked to 60 Hz"
    differ iigs boot hello
    no_underruns iigs

    echo "The mouse's other buttons (a IIgs)"
    # The same, with the right button and then the wheel clicked first: the
    # IIgs mouse has one button, and KEGS took the right one (as its middle)
    # as a halt into its debugger, freezing the IIgs, and the wheel (as its
    # right) as a speed change. Ignored, the IIgs runs on just the same.
    run mousebuttons 60 "$BMAPPLE2_ROMS" "" '300 mouse 0 0 2\n302 mouse 0 0 0\n304 mouse 0 0 4\n306 mouse 0 0 0\n310 type PRINT "HELLO"\\n\n500 shot hello.ppm\n501 quit\n'
    if grep -qE "Middle button pressed|Toggling g_limit_speed" "$OUT/mousebuttons/log.txt"; then
        fail mousebuttons "KEGS acted on a button (see out/mousebuttons/log.txt)"
    else
        pass "mousebuttons: the right button and the wheel reach nothing"
    fi
    cp "$OUT/iigs/hello.ppm" "$OUT/mousebuttons/plain.ppm" 2>/dev/null
    same mousebuttons hello plain

    echo "Disk activity (a IIe, its ROM made from MAME's)"
    # Booting a blank 5.25" disk: the light and S6 D1 T00 at the bottom
    # left. With the drive empty the IIe's boot ROM spins it for ever: "no
    # disk", in red. The ROMs are linked one by one, so that the IIe ROM
    # BMApple2 makes goes in the test's folder, not the ROM folder.
    for name in disk_iie disk_empty; do
        mkdir -p "$OUT/$name/roms"
        for f in "$BMAPPLE2_ROMS"/*; do ln -s "$f" "$OUT/$name/roms/" 2>/dev/null; done
    done
    python3 -c "open('$OUT/disk_iie/blank.dsk','wb').truncate(143360)"
    (cd "$OUT/disk_iie" && printf "120 run $OUT/disk_iie/blank.dsk\n140 shot disk.ppm\n141 quit\n" | \
        BMAPPLE2_REFRESH=60 BMAPPLE2_CMDLINE="root=. machine=iie" "$SIM" > log.txt 2>&1)
    (cd "$OUT/disk_empty" && printf '100 shot disk.ppm\n101 quit\n' | \
        BMAPPLE2_REFRESH=60 BMAPPLE2_CMDLINE="root=. machine=iie" "$SIM" > log.txt 2>&1)
    if grep -q "Apple IIe, ROM" "$OUT/disk_iie/log.txt"; then
        disk_colours() {
            python3 - "$1" <<'PYEOF'
import sys
data = open(sys.argv[1], 'rb').read()
parts = data.split(b'\n', 3)
w, h = map(int, parts[1].split())
px = parts[3]
red = green = 0
for y in range(h - 40, h):
    for x in range(0, 420):
        r, g, b = px[(y * w + x) * 3:(y * w + x) * 3 + 3]
        if r > 200 and g < 60 and b < 60: red += 1
        if g > 200 and r < 60 and b < 60: green += 1
print(red, green)
PYEOF
        }
        read red green <<< "$(disk_colours "$OUT/disk_iie/disk.ppm")"
        if [ "$red" -gt 0 ] && [ "$red" -lt 600 ] && [ "$green" -gt 200 ]; then
            pass "disk_iie: the light and S6 D1 T00 while booting a disk"
        else
            fail disk_iie "no disk activity shown (red $red, green $green)"
        fi
        read red green <<< "$(disk_colours "$OUT/disk_empty/disk.ppm")"
        if [ "$red" -gt 1000 ] && [ "$green" -eq 0 ]; then
            pass "disk_empty: an empty drive shown in red"
        else
            fail disk_empty "the empty drive not shown (red $red, green $green)"
        fi
    else
        echo "SKIP  disk activity: no IIe ROM (or MAME's parts for one) in BMAPPLE2_ROMS"
    fi

    echo "The virtual modem (slot 2)"
    # BASIC dials through the modem port's SCC data register ($C03A), as a
    # terminal program does, collects what comes back (the modem's CONNECT
    # and the server's WELCOME) and sends it to the server, which checks
    # it. The connection is made 120 frames late (in the background), and
    # every frame must still be shown. Then the same to a port nothing
    # listens on: NO CARRIER, and nothing stops.
    modem_basic() {
        printf '%s\n' "300 type 10 A\$=\"ATDT127.0.0.1:$1\":GOSUB 100\\n" \
            '800 type 20 B$="":FOR J=1 TO 2000:IF PEEK(49208)/2<>INT(PEEK(49208)/2) THEN B$=B$+CHR$(PEEK(49210))\n' \
            '1700 type 30 NEXT:A$=B$:GOSUB 100:END\n' \
            '2100 type 100 FOR I=1 TO LEN(A$):POKE 49210,ASC(MID$(A$,I,1)):NEXT:POKE 49210,13:RETURN\n' \
            '2900 type RUN\n' '4400 audio' '4401 webui reboot' '4500 quit'
    }
    mkdir -p "$OUT/modem/roms" "$OUT/modem_nc/roms"
    for f in "$BMAPPLE2_ROMS"/*; do
        ln -s "$f" "$OUT/modem/roms/" 2>/dev/null
        ln -s "$f" "$OUT/modem_nc/roms/" 2>/dev/null
    done
    python3 - "$OUT/modem/server.log" <<'EOF' &
import socket, sys
log = open(sys.argv[1], 'w')
s = socket.socket()
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(('127.0.0.1', 65514))
s.listen(1)
s.settimeout(60)
c, _ = s.accept()
log.write('connected\n')
log.flush()
c.sendall(b'WELCOME\r\n')
c.settimeout(60)
got = b''
while b'WELCOME' not in got:
    d = c.recv(256)
    if not d:
        break
    got += d
log.write('got back %r\n' % got)
log.flush()
# The call stays up until the Pi reboots (the test kills this then).
import time
time.sleep(120)
EOF
    server=$!
    sleep 1
    (cd "$OUT/modem" && modem_basic 65514 | BMAPPLE2_SIM_CONNECT_FRAMES=120 \
        BMAPPLE2_IP=127.0.0.1 BMAPPLE2_CMDLINE="root=." "$SIM" > log.txt 2>&1)
    kill $server 2>/dev/null
    wait $server 2>/dev/null
    check_log modem "SCC port 1 is now outgoing to 127.0.0.1:65514" "ATDT connects (in the background)"
    if grep -q "got back .*CONNECT 2400.*WELCOME" "$OUT/modem/server.log" 2>/dev/null; then
        pass "modem: the Apple got CONNECT 2400 and the server's WELCOME, and sent them back"
    else
        fail modem "the Apple didn't get CONNECT and WELCOME (see out/modem/server.log)"
    fi
    check_log modem "reboot requested .*, 0 connection\(s\) open" "a reboot closes the call first"
    (cd "$OUT/modem_nc" && modem_basic 65515 | BMAPPLE2_SIM_CONNECT_FRAMES=120 \
        BMAPPLE2_IP=127.0.0.1 BMAPPLE2_CMDLINE="root=." "$SIM" > log.txt 2>&1)
    check_log modem_nc "can't connect to 127.0.0.1:65515" "a call nobody answers fails"
    for name in modem modem_nc; do
        line=$(grep "frames presented" "$OUT/$name/log.txt" | tail -1)
        presented=$(echo "$line" | sed 's/.*: \([0-9]*\) frames presented/\1/')
        if [ "${presented:-0}" -ge 4400 ]; then
            pass "$name: the Apple kept going while dialling ($presented/4400 frames)"
        else
            fail $name "frames presented: $line"
        fi
    done

    echo "Apple IIgs: switching machines"
    # The IIgs's ROM folder with the stand-in IIe ROM added (as APPLE2E.ROM).
    mkdir -p "$OUT/bothroms"
    for f in "$BMAPPLE2_ROMS"/*; do ln -s "$f" "$OUT/bothroms/" 2>/dev/null; done
    # (rm first: it is a link to the ROM folder's own, which cp would
    # overwrite)
    rm -f "$OUT/bothroms/APPLE2E.ROM"
    cp "$TESTROMS/ROM" "$OUT/bothroms/APPLE2E.ROM"
    # Menu, Machine (three down), the IIe (last), and its saved choice.
    run switch 60 "$OUT/bothroms" "" "200 key $F10 1\n201 key $F10 0\n210 key $DOWN 1\n211 key $DOWN 0\n212 key $DOWN 1\n213 key $DOWN 0\n214 key $DOWN 1\n215 key $DOWN 0\n220 key $ENTER 1\n221 key $ENTER 0\n230 key $DOWN 1\n231 key $DOWN 0\n232 key $DOWN 1\n233 key $DOWN 0\n240 key $ENTER 1\n241 key $ENTER 0\n400 shot iie.ppm\n401 quit\n"
    check_log switch "machine Apple IIe, ROM .*APPLE2E\.ROM" "the menu switches to the IIe"
    check_log switch "Read: 32768 bytes of ROM" "KEGS loads the IIe's ROM"
    if grep -q "^machine=iie" "$OUT/switch/bmapple2.cfg" 2>/dev/null; then
        pass "switch: machine=iie saved to bmapple2.cfg"
    else
        fail switch "machine=iie not in bmapple2.cfg"
    fi

    echo "Apple IIgs starts a 5.25\" disk from the web UI"
    # A boot sector that writes BOOTED at the top left of the text screen.
    python3 - "$OUT/disks/boot.dsk" <<'EOF'
import sys
prog = []
for i, c in enumerate("BOOTED"):
    prog += [0xA9, ord(c) | 0x80, 0x8D, (0x400 + i) & 0xff, (0x400 + i) >> 8]
loop = 0x801 + len(prog)
prog += [0x4C, loop & 0xff, loop >> 8]
img = bytearray(143360)
img[:1 + len(prog)] = bytes([1] + prog)
open(sys.argv[1], 'wb').write(img)
EOF
    run iigs525 60 "$BMAPPLE2_ROMS" "" "120 run $OUT/disks/boot.dsk\n900 shot booted.ppm\n901 quit\n"
    check_log iigs525 "startup slot set back to" "the startup slot is put back"
    # BOOTED is white letters in text row 0; without it the row is blank.
    if python3 - "$OUT/iigs525/booted.ppm" <<'EOF'
import sys
data = open(sys.argv[1], 'rb').read()
fields, pos = [], 0
while len(fields) < 4:
    while data[pos:pos + 1].isspace():
        pos += 1
    end = pos
    while not data[end:end + 1].isspace():
        end += 1
    fields.append(data[pos:end])
    pos = end
w = int(fields[1])
px = data[pos + 1:]
white = sum(1 for y in range(60, 100) for x in range(30, 120)
            if px[(y * w + x) * 3:(y * w + x) * 3 + 3] == b'\xff\xff\xff')
sys.exit(0 if white > 50 else 1)
EOF
    then
        pass "iigs525: the disk started (BOOTED on the screen)"
    else
        fail iigs525 "the disk didn't start (see out/iigs525/booted.ppm)"
    fi
fi

echo
if [ $FAILED -eq 0 ]; then
    echo "All tests passed."
else
    echo "$FAILED test(s) failed."
fi
exit $((FAILED > 0))
