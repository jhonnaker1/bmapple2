#!/usr/bin/env python3
#
# Makes a 256 KB ProDOS-order hard disk image whose boot block tests the
# disk, for the host simulator's tests (run_tests.sh). Booted from slot 7, it
# writes blocks 2 to 129 one after another, each filled with its number,
# reads them back and compares them, and then fills block 1 with $A5 if all
# were right. It uses ProDOS's block calls ($C70A).
#
#   python3 make_disk_test.py make IMAGE
#   python3 make_disk_test.py check IMAGE    fails if the image isn't right
#

import sys

FIRST, LAST = 2, 129
SIZE = 512 * 512

code = bytearray()
labels = {}
fixups = []


def op(*values):
    code.extend(values)


def label(name):
    labels[name] = len(code)


def branch(opcode, name):
    fixups.append((len(code) + 1, name))
    op(opcode, 0)


def call(cmd, page):
    op(0xa9, cmd, 0x85, 0x42)        # LDA #cmd, STA $42
    op(0xa9, page, 0x85, 0x45)       # LDA #page, STA $45
    op(0xa5, 0x06, 0x85, 0x46)       # LDA $06, STA $46
    op(0x20, 0x0a, 0xc7)             # JSR $C70A
    branch(0x90, 'ok%d' % len(code))  # BCC
    op(0x4c, 0x01 + labels['stop'], 0x08)  # JMP stop
    label(fixups[-1][1])


def fill():
    name = 'fill%d' % len(code)
    label(name)
    op(0x99, 0x00, 0x10, 0x99, 0x00, 0x11, 0xc8)  # STA $1000,Y, STA $1100,Y, INY
    branch(0xd0, name)               # BNE


def program():
    branch(0xd0, 'start')            # BNE, and BEQ: always
    branch(0xf0, 'start')
    label('stop')
    op(0x4c, 0x01 + labels['stop'], 0x08)  # JMP stop
    label('start')
    op(0xa9, 0x70, 0x85, 0x43)       # slot 7, drive 1
    op(0xa9, 0x00, 0x85, 0x44, 0x85, 0x47)
    op(0xa9, FIRST, 0x85, 0x06)
    label('write')
    op(0xa0, 0x00, 0xa5, 0x06)       # LDY #0, LDA $06
    fill()
    call(2, 0x10)
    op(0xe6, 0x06, 0xa5, 0x06, 0xc9, LAST + 1)  # INC $06, LDA $06, CMP
    branch(0xd0, 'write')
    op(0xa9, FIRST, 0x85, 0x06)
    label('read')
    call(1, 0x12)
    op(0xa0, 0x00, 0xa5, 0x06)
    label('compare')
    op(0xd9, 0x00, 0x12)             # CMP $1200,Y
    branch(0xd0, 'bad')
    op(0xd9, 0x00, 0x13)
    branch(0xd0, 'bad')
    op(0xc8)
    branch(0xd0, 'compare')
    op(0xe6, 0x06, 0xa5, 0x06, 0xc9, LAST + 1)
    branch(0xd0, 'read')
    op(0xa9, 0x01, 0x85, 0x06, 0xa0, 0x00, 0xa9, 0xa5)
    fill()
    call(2, 0x10)
    label('bad')
    op(0x4c, 0x01 + labels['stop'], 0x08)
    for offset, name in fixups:
        delta = labels[name] - (offset + 1)
        assert -128 <= delta <= 127, name
        code[offset] = delta & 0xff
    assert len(code) < 511
    return b'\x01' + bytes(code)


def image(done):
    data = bytearray(SIZE)
    block0 = program()
    data[:len(block0)] = block0
    if done:
        data[512:1024] = b'\xa5' * 512
        for n in range(FIRST, LAST + 1):
            data[n * 512:n * 512 + 512] = bytes([n]) * 512
    return bytes(data)


if sys.argv[1] == 'make':
    open(sys.argv[2], 'wb').write(image(False))
elif open(sys.argv[2], 'rb').read() != image(True):
    sys.exit('%s: not what the disk test should leave' % sys.argv[2])
