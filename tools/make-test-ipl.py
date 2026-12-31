#!/usr/bin/env python3
# make-test-ipl.py -- synthetic SF-7000 test material, all original:
#
#   IPL.ROM   an 8K IPL ROM written for this plugin's tests. It sets up
#             the VDP text screen, spins the drive up, reads track 0
#             sector 1 to FF00 through the uPD765, checks "SYS:" and
#             jumps to FF20, as the real IPL does. Its bytes sum to 0
#             modulo 256, as the real one's self-test expects.
#   test.sf7  a 160K system disk: "SYS:" boot sector that loads the
#             rest of itself, prints, echoes the SC-3000 keyboard,
#             reads track 5, and on W writes+reads back track 39.
#   test.sc   a tiny SC-3000 cartridge that prints and echoes keys.
#
# No Sega code or data is in any of it. Usage:
#   tools/make-test-ipl.py OUTDIR
import os
import sys

# ---- a 5x7 font in 8x8 cells, for the characters the tests print ----
GLYPHS = {
    ' ': ["....."] * 7,
    'A': [".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],
    'B': ["####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."],
    'C': [".####", "#....", "#....", "#....", "#....", "#....", ".####"],
    'D': ["####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####."],
    'E': ["#####", "#....", "#....", "####.", "#....", "#....", "#####"],
    'F': ["#####", "#....", "#....", "####.", "#....", "#....", "#...."],
    'G': [".####", "#....", "#....", "#.###", "#...#", "#...#", ".###."],
    'H': ["#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],
    'I': [".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."],
    'J': ["..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."],
    'K': ["#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"],
    'L': ["#....", "#....", "#....", "#....", "#....", "#....", "#####"],
    'M': ["#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"],
    'N': ["#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#", "#...#"],
    'O': [".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],
    'P': ["####.", "#...#", "#...#", "####.", "#....", "#....", "#...."],
    'Q': [".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"],
    'R': ["####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"],
    'S': [".####", "#....", "#....", ".###.", "....#", "....#", "####."],
    'T': ["#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."],
    'U': ["#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],
    'V': ["#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."],
    'W': ["#...#", "#...#", "#...#", "#.#.#", "#.#.#", "##.##", "#...#"],
    'X': ["#...#", ".#.#.", "..#..", "..#..", "..#..", ".#.#.", "#...#"],
    'Y': ["#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."],
    'Z': ["#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"],
    '0': [".###.", "#..##", "#.#.#", "##..#", "#...#", "#...#", ".###."],
    '1': ["..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."],
    '2': [".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"],
    '3': ["#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###."],
    '4': ["...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."],
    '5': ["#####", "#....", "####.", "....#", "....#", "#...#", ".###."],
    '6': [".###.", "#....", "#....", "####.", "#...#", "#...#", ".###."],
    '7': ["#####", "....#", "...#.", "..#..", "..#..", "..#..", "..#.."],
    '8': [".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."],
    '9': [".###.", "#...#", "#...#", ".####", "....#", "....#", ".###."],
    ':': [".....", "..#..", "..#..", ".....", "..#..", "..#..", "....."],
    '.': ["....."] * 6 + ["..#.."],
    '-': [".....", ".....", ".....", "#####", ".....", ".....", "....."],
    '/': ["....#", "....#", "...#.", "..#..", ".#...", "#....", "#...."],
    '!': ["..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.."],
    '?': [".###.", "#...#", "....#", "..##.", "..#..", ".....", "..#.."],
    '(': ["...#.", "..#..", ".#...", ".#...", ".#...", "..#..", "...#."],
    ')': [".#...", "..#..", "...#.", "...#.", "...#.", "..#..", ".#..."],
    "'": ["..#..", "..#..", ".#...", ".....", ".....", ".....", "....."],
    '+': [".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."],
    '=': [".....", ".....", "#####", ".....", "#####", ".....", "....."],
    '*': [".....", "#.#.#", ".###.", "#####", ".###.", "#.#.#", "....."],
    '#': [".#.#.", ".#.#.", "#####", ".#.#.", "#####", ".#.#.", ".#.#."],
    ',': ["....."] * 5 + ["..#..", ".#..."],
    ';': [".....", "..#..", "..#..", ".....", "..#..", "..#..", ".#..."],
    '<': ["...#.", "..#..", ".#...", "#....", ".#...", "..#..", "...#."],
    '>': [".#...", "..#..", "...#.", "....#", "...#.", "..#..", ".#..."],
    '_': ["....."] * 6 + ["#####"],
    '%': ["##..#", "##.#.", "....#", "...#.", "..#..", ".#...", "#..##"],
}

def font_bytes():
    out = bytearray(128 * 8)
    for ch, rows in GLYPHS.items():
        base = ord(ch) * 8
        for r, row in enumerate(rows):
            bits = 0
            for i, c in enumerate(row):
                if c == '#':
                    bits |= 0x80 >> (i + 1)
            out[base + r] = bits
    return bytes(out)

# ---- a tiny Z80 assembler: only what the test programs use ----
class Asm:
    def __init__(self, org):
        self.org = org
        self.code = bytearray()
        self.labels = {}
        self.fixups = []          # (pos, kind, label)

    @property
    def pc(self):
        return self.org + len(self.code)

    def label(self, name):
        self.labels[name] = self.pc

    def db(self, *vals):
        for v in vals:
            if isinstance(v, str):
                self.code += v.encode()
            elif isinstance(v, (bytes, bytearray)):
                self.code += v
            else:
                self.code.append(v & 0xFF)

    def op(self, *vals):
        self.db(*vals)

    def jr(self, cond, name):
        self.code.append({'': 0x18, 'nz': 0x20, 'z': 0x28, 'nc': 0x30, 'c': 0x38}[cond])
        self.fixups.append((len(self.code), 'jr', name))
        self.code.append(0)

    def djnz(self, name):
        self.code.append(0x10)
        self.fixups.append((len(self.code), 'jr', name))
        self.code.append(0)

    def jp(self, name):
        self.code.append(0xC3)
        self.fixups.append((len(self.code), 'dw', name))
        self.code += b'\0\0'

    def call(self, name):
        self.code.append(0xCD)
        self.fixups.append((len(self.code), 'dw', name))
        self.code += b'\0\0'

    def ld16(self, opcode, val):
        self.code.append(opcode)
        if isinstance(val, str):
            self.fixups.append((len(self.code), 'dw', val))
            self.code += b'\0\0'
        else:
            self.code += bytes((val & 0xFF, (val >> 8) & 0xFF))

    def ld_hl(self, v): self.ld16(0x21, v)
    def ld_de(self, v): self.ld16(0x11, v)
    def ld_bc(self, v): self.ld16(0x01, v)
    def ld_sp(self, v): self.ld16(0x31, v)

    def finish(self):
        for pos, kind, name in self.fixups:
            target = self.labels[name]
            if kind == 'jr':
                rel = target - (self.org + pos + 1)
                assert -128 <= rel <= 127, (name, rel)
                self.code[pos] = rel & 0xFF
            else:
                self.code[pos] = target & 0xFF
                self.code[pos + 1] = (target >> 8) & 0xFF
        return bytes(self.code)

# Shared routines, emitted into each program. Ports: VDP BE/BF, PSG 7F,
# SC-3000 keyboard PPI DC-DF, SF-7000 FDC E0/E1, its PPI E4-E7.
# Variables: cursor (2 bytes) at VAR, scratch after it.
VAR = 0xC000

def emit_vdp(a, font_label):
    a.label('vdp_init')
    a.ld_hl('vdp_regs')
    a.op(0x06, 8)                       # ld b,8
    a.op(0x0E, 0x80)                    # ld c,80h (register number)
    a.label('vdp_reg')
    a.op(0x7E)                          # ld a,(hl)
    a.op(0xD3, 0xBF)                    # out (BF),a
    a.op(0x79)                          # ld a,c
    a.op(0xD3, 0xBF)
    a.op(0x23, 0x0C)                    # inc hl / inc c
    a.djnz('vdp_reg')
    # font to VRAM 0000
    a.op(0x3E, 0x00, 0xD3, 0xBF, 0x3E, 0x40, 0xD3, 0xBF)
    a.ld_hl(font_label); a.ld_bc(1024)
    a.label('vdp_font')
    a.op(0x7E, 0xD3, 0xBE, 0x23, 0x0B)  # ld a,(hl) out inc hl dec bc
    a.op(0x78, 0xB1)                    # ld a,b / or c
    a.jr('nz', 'vdp_font')
    # name table 1800: spaces
    a.op(0x3E, 0x00, 0xD3, 0xBF, 0x3E, 0x58, 0xD3, 0xBF)
    a.ld_bc(960)
    a.label('vdp_clear')
    a.op(0x3E, 0x20, 0xD3, 0xBE, 0x0B)
    a.op(0x78, 0xB1)
    a.jr('nz', 'vdp_clear')
    a.ld_hl(0x1800 + 41)                # cursor: row 1, col 1
    a.op(0x22, VAR & 0xFF, VAR >> 8)    # ld (VAR),hl
    a.op(0xC9)                          # ret
    a.label('vdp_regs')
    a.db(0x00, 0xD0, 0x06, 0x00, 0x00, 0x36, 0x07, 0xF4)

def emit_print(a):
    # print: HL -> zero-terminated string; cursor advances, \n new line.
    a.label('print')
    a.op(0x7E)                          # ld a,(hl)
    a.op(0xB7)                          # or a
    a.op(0xC8)                          # ret z
    a.op(0x23)                          # inc hl
    a.op(0xFE, 0x0A)                    # cp 10
    a.jr('z', 'print_nl')
    a.op(0x47)                          # ld b,a (the char)
    a.op(0xE5)                          # push hl
    a.op(0x2A, VAR & 0xFF, VAR >> 8)    # ld hl,(VAR)
    a.op(0x7D, 0xD3, 0xBF)              # ld a,l / out (BF),a
    a.op(0x7C, 0xF6, 0x40, 0xD3, 0xBF)  # ld a,h / or 40 / out
    a.op(0x78, 0xD3, 0xBE)              # ld a,b / out (BE),a
    a.op(0x2A, VAR & 0xFF, VAR >> 8)
    a.op(0x23)                          # inc hl
    a.op(0x22, VAR & 0xFF, VAR >> 8)
    a.op(0xE1)                          # pop hl
    a.jr('', 'print')
    a.label('print_nl')
    a.op(0xE5)
    a.op(0x2A, VAR & 0xFF, VAR >> 8)
    # cursor += 40 - ((cursor - 1801) % 40): the next row's column 1
    a.ld_bc(0x1801)
    a.op(0xB7, 0xED, 0x42)              # or a / sbc hl,bc
    a.ld_bc(40)
    a.label('print_nl_loop')
    a.op(0xB7, 0xED, 0x42)              # sbc hl,bc
    a.jr('nc', 'print_nl_loop')
    a.op(0x09)                          # add hl,bc: the remainder
    a.op(0x3E, 40, 0x95)                # ld a,40 / sub l
    a.op(0x5F, 0x16, 0x00)              # ld e,a / ld d,0
    a.op(0x2A, VAR & 0xFF, VAR >> 8)
    a.op(0x19)                          # add hl,de
    a.op(0x22, VAR & 0xFF, VAR >> 8)
    a.op(0xE1)
    a.jr('', 'print')

def emit_fdc(a):
    # fdc_out: A -> FIFO, waiting for RQM with DIO low.
    a.label('fdc_out')
    a.op(0xF5)
    a.label('fdc_out_wait')
    a.op(0xDB, 0xE0, 0xE6, 0xC0, 0xFE, 0x80)
    a.jr('nz', 'fdc_out_wait')
    a.op(0xF1, 0xD3, 0xE1, 0xC9)
    # fdc_in: A <- FIFO, waiting for RQM with DIO high.
    a.label('fdc_in')
    a.label('fdc_in_wait')
    a.op(0xDB, 0xE0, 0xE6, 0xC0, 0xFE, 0xC0)
    a.jr('nz', 'fdc_in_wait')
    a.op(0xDB, 0xE1, 0xC9)
    # fdc_tc: pulse TC (SF PPI PC2), then read 7 result bytes to VAR+16.
    a.label('fdc_tc')
    a.op(0x3E, 0xA4, 0xD3, 0xE6, 0x3E, 0xA0, 0xD3, 0xE6)
    a.ld_hl(VAR + 16); a.op(0x06, 7)
    a.label('fdc_result')
    a.op(0xC5)                          # push bc
    a.call('fdc_in')
    a.op(0xC1)                          # pop bc
    a.op(0x77, 0x23)                    # ld (hl),a / inc hl
    a.djnz('fdc_result')
    a.op(0xC9)
    # fdc_sense: SENSE INTERRUPT STATUS, answer to VAR+16 (1 or 2 bytes:
    # read one, and a second unless it is the invalid 80h).
    a.label('fdc_sense')
    a.op(0x3E, 0x08); a.call('fdc_out')
    a.call('fdc_in')
    a.op(0x32, (VAR + 16) & 0xFF, (VAR + 16) >> 8)
    a.op(0xFE, 0x80, 0xC8)              # cp 80 / ret z
    a.call('fdc_in')
    a.op(0x32, (VAR + 17) & 0xFF, (VAR + 17) >> 8)
    a.op(0xC9)

def emit_read_sector(a):
    # read_sector: B=track, C=sector, HL=dest. One sector, then TC.
    a.label('read_sector')
    a.op(0xE5, 0xC5)                    # push hl / push bc
    a.op(0x3E, 0x46); a.call('fdc_out') # READ DATA, MFM
    a.op(0x3E, 0x00); a.call('fdc_out') # unit 0 head 0
    a.op(0xC1, 0xC5)                    # pop bc / push bc
    a.op(0x78); a.call('fdc_out')       # C = track
    a.op(0x3E, 0x00); a.call('fdc_out') # H
    a.op(0xC1)                          # pop bc
    a.op(0x79); a.call('fdc_out')       # R = sector
    a.op(0x3E, 0x01); a.call('fdc_out') # N
    a.op(0x79); a.call('fdc_out')       # EOT = sector
    a.op(0x3E, 0x0E); a.call('fdc_out') # GPL
    a.op(0x3E, 0xFF); a.call('fdc_out') # DTL
    a.op(0xE1)                          # pop hl
    a.op(0x06, 0)                       # 256 bytes
    a.label('read_data')
    a.op(0xC5, 0xE5)
    a.call('fdc_in')
    a.op(0xE1, 0xC1)
    a.op(0x77, 0x23)
    a.djnz('read_data')
    a.jp('fdc_tc')

def build_ipl():
    a = Asm(0x0000)
    a.op(0xF3)                          # di
    a.ld_sp(0xD000)
    a.call('vdp_init')
    a.ld_hl('msg_title'); a.call('print')
    a.ld_hl('msg_ipl'); a.call('print')
    # SF-7000 PPI: PA in, PB out, PC out; PC=A0: motor on, in use,
    # IPL in, strobe idle, READY.
    a.op(0x3E, 0x90, 0xD3, 0xE7)
    a.op(0x3E, 0xA0, 0xD3, 0xE6)
    # drain the reset senses, specify, recalibrate, seek 0
    for _ in range(4):
        a.call('fdc_sense')
    a.op(0x3E, 0x03); a.call('fdc_out')
    a.op(0x3E, 0xDF); a.call('fdc_out')
    a.op(0x3E, 0x02); a.call('fdc_out')
    a.op(0x3E, 0x07); a.call('fdc_out')
    a.op(0x3E, 0x00); a.call('fdc_out')
    a.call('fdc_sense')
    a.op(0x3E, 0x0F); a.call('fdc_out')
    a.op(0x3E, 0x00); a.call('fdc_out')
    a.op(0x3E, 0x00); a.call('fdc_out')
    a.call('fdc_sense')
    # wait for two INDEX pulses (PA bit 2), with a long timeout
    a.ld_hl('msg_spin'); a.call('print')
    a.ld_bc(0)
    a.op(0x06, 2)                       # two pulses wanted... b is the count
    a.label('spin_wait_low')
    a.op(0xDB, 0xE4, 0xE6, 0x04)
    a.jr('nz', 'spin_wait_low')
    a.label('spin_wait_high')
    a.op(0xDB, 0xE4, 0xE6, 0x04)
    a.jr('z', 'spin_wait_high')
    a.djnz('spin_wait_low')
    # read track 0 sector 1 to FF00
    a.ld_hl('msg_load'); a.call('print')
    a.op(0x06, 0, 0x0E, 1)              # b=track 0, c=sector 1
    a.ld_hl(0xFF00)
    a.call('read_sector')
    # "SYS:" ?
    a.ld_hl(0xFF00); a.ld_de('sys_magic'); a.op(0x06, 4)
    a.label('sys_check')
    a.op(0x1A)                          # ld a,(de)
    a.op(0xBE)                          # cp (hl)
    a.jr('nz', 'no_sys')
    a.op(0x23, 0x13)
    a.djnz('sys_check')
    a.ld_hl('msg_boot'); a.call('print')
    a.op(0x3E, 0x9F, 0xD3, 0x7F)        # PSG: quiet
    a.jp('boot_entry')
    a.label('no_sys')
    a.ld_hl('msg_nosys'); a.call('print')
    a.label('halt_loop')
    a.jr('', 'halt_loop')
    a.label('boot_entry')
    a.op(0xC3, 0x20, 0xFF)              # jp FF20
    emit_vdp(a, 'font')
    emit_print(a)
    emit_fdc(a)
    emit_read_sector(a)
    a.label('msg_title'); a.db("SC-3000 SF-7000 TEST IPL\n", 0)
    a.label('msg_ipl'); a.db("SYNTHETIC IPL, NO SEGA CODE\n", 0)
    a.label('msg_spin'); a.db("SPINNING UP...\n", 0)
    a.label('msg_load'); a.db("LOADING SYS DISK...\n", 0)
    a.label('msg_boot'); a.db("SYS DISK FOUND, BOOTING\n", 0)
    a.label('msg_nosys'); a.db("NO SYS: DISK IN DRIVE\n", 0)
    a.label('sys_magic'); a.db("SYS:")
    a.label('font'); a.db(font_bytes())
    code = a.finish()
    assert len(code) <= 8192, len(code)
    rom = bytearray(8192)
    rom[:len(code)] = code
    rom[8191] = (-sum(rom[:8191])) & 0xFF   # the IPL self-test checksum
    assert sum(rom) & 0xFF == 0
    return bytes(rom)

# Keyboard matrix, inverted from src/keys.h: [row][bit] -> char, for
# port A (8 bits) and port B (4 bits).
LETTERS = [0x02,0x43,0x23,0x22,0x21,0x32,0x42,0x52,0x07,0x62,0x06,0x16,0x63,
           0x53,0x17,0x27,0x01,0x31,0x12,0x41,0x61,0x33,0x11,0x13,0x51,0x03]
DIGITS = [0x00,0x10,0x20,0x30,0x40,0x50,0x60,0x80,0x90,0xA0]
SPECIALS = {0x56:'\n', 0x14:' ', 0xB0:'-', 0xC0:'^', 0x47:'[', 0x46:']',
            0x26:';', 0x36:':', 0x05:',', 0x15:'.', 0x25:'/'}

def key_tables():
    pa = [[' ']*8 for _ in range(8)]
    pb = [[' ']*4 for _ in range(8)]
    def put(place, ch):
        row, bit = (place >> 4) & 7, place & 7
        if place & 0x80:
            if bit < 4: pb[row][bit] = ch
        else:
            pa[row][bit] = ch
    for i, place in enumerate(LETTERS):
        put(place, chr(ord('A') + i))
    for i, place in enumerate(DIGITS):
        put(place, str((i + 1) % 10))
    for place, ch in SPECIALS.items():
        put(place, ch)
    return (b''.join(''.join(r).encode() for r in pa),
            b''.join(''.join(r).encode() for r in pb))

def build_sys_main():
    # Loaded at 8000 from track 0 sectors 2-13. Font at 8800 in the image.
    a = Asm(0x8000)
    a.op(0xF3)
    a.ld_sp(0xD000)
    a.call('vdp_init')
    a.ld_hl('msg1'); a.call('print')
    a.ld_hl('msg2'); a.call('print')
    # read track 5 sector 1 to 9000 and print it
    a.op(0x3E, 0x0F); a.call('fdc_out') # SEEK
    a.op(0x3E, 0x00); a.call('fdc_out')
    a.op(0x3E, 0x05); a.call('fdc_out')
    a.call('fdc_sense')
    a.op(0x06, 5, 0x0E, 1)
    a.ld_hl(0x9000)
    a.call('read_sector')
    a.ld_hl(0x9000); a.call('print')
    a.ld_hl('msg3'); a.call('print')
    a.ld_hl('msg4'); a.call('print')
    # keyboard PPI: PA in, PB in, PC out
    a.op(0x3E, 0x92, 0xD3, 0xDF)
    # clear the previous-key state at VAR+32 (16 bytes)
    a.ld_hl(VAR + 32); a.op(0x06, 16)
    a.label('clear_prev')
    a.op(0x36, 0xFF, 0x23)
    a.djnz('clear_prev')
    a.label('key_loop')
    a.op(0x06, 0)                       # b = row
    a.label('row_loop')
    a.op(0x78, 0xD3, 0xDE)              # ld a,b / out (DE),a: pick the row
    a.op(0xDB, 0xDC)                    # in a,(DC): port A
    a.call('scan_a')
    a.op(0xDB, 0xDD)                    # in a,(DD): port B
    a.call('scan_b')
    a.op(0x04)                          # inc b
    a.op(0x78, 0xFE, 7)
    a.jr('nz', 'row_loop')
    a.jr('', 'key_loop')
    # scan_a: A = row bits (low = pressed), B = row. New presses print.
    # Previous byte for the row is at VAR+32+row.
    a.label('scan_a')
    a.op(0xC5, 0xF5)                    # push bc / push af
    a.ld_hl(VAR + 32)
    a.op(0x78, 0x85, 0x6F)              # ld a,b / add a,l / ld l,a
    a.op(0x7E)                          # ld a,(hl): previous
    a.op(0x47)                          # ld b,a: bits that were up (high)
    a.op(0xF1)                          # pop af: current
    a.op(0x77)                          # ld (hl),a: remember
    a.op(0x2F, 0xA0)                    # cpl / and b: newly pressed
    a.op(0xC1)                          # pop bc (row back in b)
    a.op(0xB7, 0xC8)                    # or a / ret z
    # for each bit: char from keytab_a + row*8 + bit
    a.op(0x0E, 0)                       # c = bit
    a.op(0x57)                          # ld d,a: the bits still to check
    a.label('scan_a_bit')
    a.op(0x7A, 0xCB, 0x3F, 0x57)        # ld a,d / srl a / ld d,a
    a.jr('nc', 'scan_a_next')
    a.op(0xD5, 0xC5)
    a.ld_hl('keytab_a')
    a.op(0x78, 0xCB, 0x27, 0xCB, 0x27, 0xCB, 0x27)  # ld a,b / sla x3: row*8
    a.op(0x81)                          # add a,c
    a.op(0x85, 0x6F)                    # add a,l / ld l,a
    a.op(0x7E)                          # ld a,(hl)
    a.call('put_char')
    a.op(0xC1, 0xD1)
    a.label('scan_a_next')
    a.op(0x0C)                          # inc c
    a.op(0x79, 0xFE, 8)
    a.jr('nz', 'scan_a_bit')
    a.op(0xC9)
    a.label('scan_b')
    a.op(0xC5, 0xF5)
    a.ld_hl(VAR + 40)
    a.op(0x78, 0x85, 0x6F)
    a.op(0x7E, 0x47)
    a.op(0xF1)
    a.op(0x77)
    a.op(0x2F, 0xA0)
    a.op(0xC1)
    a.op(0xB7, 0xC8)
    a.op(0x0E, 0)
    a.op(0x57)
    a.label('scan_b_bit')
    a.op(0x7A, 0xCB, 0x3F, 0x57)
    a.jr('nc', 'scan_b_next')
    a.op(0xD5, 0xC5)
    a.ld_hl('keytab_b')
    a.op(0x78, 0xCB, 0x27, 0xCB, 0x27)  # row*4
    a.op(0x81, 0x85, 0x6F)
    a.op(0x7E)
    a.call('put_char')
    a.op(0xC1, 0xD1)
    a.label('scan_b_next')
    a.op(0x0C)
    a.op(0x79, 0xFE, 4)
    a.jr('nz', 'scan_b_bit')
    a.op(0xC9)
    # put_char: A = char. W runs the write test after echoing.
    a.label('put_char')
    a.op(0xF5)
    a.ld_hl(VAR + 64)                   # a one-char string
    a.op(0x77, 0x23, 0x36, 0)
    a.ld_hl(VAR + 64); a.call('print')
    a.op(0xF1)
    a.op(0xFE, ord('W'))
    a.jr('z', 'write_test')
    a.op(0xC9)
    # write_test: pattern to track 39 sector 16, read back, compare.
    a.label('write_test')
    a.ld_hl('msg_write'); a.call('print')
    a.ld_hl(0x9200); a.op(0x06, 0)
    a.label('pattern')
    a.op(0x78, 0xEE, 0xA5, 0x77, 0x23, 0x04)  # ld a,b xor A5 ld (hl),a inc hl inc b
    a.op(0x78, 0xB7)
    a.jr('nz', 'pattern')
    a.op(0x3E, 0x0F); a.call('fdc_out') # SEEK 39
    a.op(0x3E, 0x00); a.call('fdc_out')
    a.op(0x3E, 39); a.call('fdc_out')
    a.call('fdc_sense')
    a.op(0x3E, 0x45); a.call('fdc_out') # WRITE DATA, MFM
    a.op(0x3E, 0x00); a.call('fdc_out')
    a.op(0x3E, 39); a.call('fdc_out')
    a.op(0x3E, 0x00); a.call('fdc_out')
    a.op(0x3E, 16); a.call('fdc_out')
    a.op(0x3E, 0x01); a.call('fdc_out')
    a.op(0x3E, 16); a.call('fdc_out')
    a.op(0x3E, 0x0E); a.call('fdc_out')
    a.op(0x3E, 0xFF); a.call('fdc_out')
    a.ld_hl(0x9200); a.op(0x06, 0)
    a.label('write_data')
    a.op(0xC5, 0xE5)
    a.op(0x7E); a.call('fdc_out')
    a.op(0xE1, 0xC1)
    a.op(0x23)
    a.djnz('write_data')
    a.call('fdc_tc')
    a.op(0x06, 39, 0x0E, 16)
    a.ld_hl(0x9300)
    a.call('read_sector')
    a.ld_hl(0x9200); a.ld_de(0x9300); a.op(0x06, 0)
    a.label('compare')
    a.op(0x1A, 0xBE)
    a.jr('nz', 'write_fail')
    a.op(0x23, 0x13)
    a.djnz('compare')
    a.ld_hl('msg_wok'); a.call('print')
    a.op(0xC9)
    a.label('write_fail')
    a.ld_hl('msg_wfail'); a.call('print')
    a.op(0xC9)
    a.labels['font'] = 0x8800           # loaded with the code, sectors 10-13
    emit_vdp(a, 'font')
    emit_print(a)
    emit_fdc(a)
    emit_read_sector(a)
    a.label('msg1'); a.db("SYS DISK BOOTED OK\n", 0)
    a.label('msg2'); a.db("SF-7000 FDC SECTOR READ OK\n", 0)
    a.label('msg3'); a.db("TYPE - KEYS ECHO HERE:\n", 0)
    a.label('msg4'); a.db("W WRITES+READS TRACK 39\n", 0)
    a.label('msg_write'); a.db("\nWRITING TRACK 39...\n", 0)
    a.label('msg_wok'); a.db("WRITE+READ TRACK 39 OK\n", 0)
    a.label('msg_wfail'); a.db("WRITE+READ TRACK 39 FAIL\n", 0)
    pa, pb = key_tables()
    while a.pc % 256:
        a.db(0)
    a.label('keytab_a'); a.db(pa)
    a.label('keytab_b'); a.db(pb)
    code = a.finish()
    # pad to the font at 8800 (sectors 2-9 code, 10-13 font)
    assert len(code) <= 0x800, len(code)
    return code.ljust(0x800, b'\0') + font_bytes()

def build_boot_sector():
    # "SYS:" + name, code at offset 20: load sectors 2-9 to 8000, jump.
    # It runs at FF20 with the IPL's stack and PPI state.
    a = Asm(0xFF20)
    a.op(0x3E, 0x46); a.call('fdc_out')
    a.op(0x3E, 0x00); a.call('fdc_out')
    a.op(0x3E, 0x00); a.call('fdc_out') # C
    a.op(0x3E, 0x00); a.call('fdc_out') # H
    a.op(0x3E, 0x02); a.call('fdc_out') # R
    a.op(0x3E, 0x01); a.call('fdc_out') # N
    a.op(0x3E, 13); a.call('fdc_out')   # EOT
    a.op(0x3E, 0x0E); a.call('fdc_out')
    a.op(0x3E, 0xFF); a.call('fdc_out')
    a.ld_hl(0x8000); a.ld_bc(12 * 256)
    a.label('load')
    a.op(0xC5, 0xE5)
    a.call('fdc_in')
    a.op(0xE1, 0xC1)
    a.op(0x77, 0x23, 0x0B)
    a.op(0x78, 0xB1)
    a.jr('nz', 'load')
    a.call('fdc_tc')
    a.op(0xC3, 0x00, 0x80)              # jp 8000
    emit_fdc(a)
    code = a.finish()
    sector = bytearray(256)
    sector[0:4] = b'SYS:'
    name = b'TEST DISK'
    sector[4:4 + len(name)] = name
    for i in range(4 + len(name), 0x20):
        sector[i] = 0x20
    assert len(code) <= 256 - 0x20, len(code)
    sector[0x20:0x20 + len(code)] = code
    return bytes(sector)

def build_disk():
    img = bytearray(40 * 16 * 256)
    img[0:256] = build_boot_sector()
    main = build_sys_main()             # sectors 2-13
    img[256:256 + len(main)] = main
    msg = b"TRACK 5 SECTOR 1 READ OK\n\0"
    off = (5 * 16 + 0) * 256
    img[off:off + len(msg)] = msg
    return bytes(img)

def build_sc_cart():
    a = Asm(0x0000)
    a.op(0xF3)
    a.ld_sp(0xDFF0)
    a.call('vdp_init')
    a.ld_hl('msg'); a.call('print')
    a.op(0x3E, 0x92, 0xD3, 0xDF)
    a.label('loop')
    a.jr('', 'loop')
    emit_vdp(a, 'font')
    emit_print(a)
    a.label('msg'); a.db("SC-3000 CART OK\n", 0)
    a.label('font'); a.db(font_bytes())
    code = a.finish()
    return code.ljust(32768, b'\xFF')

def main():
    out = sys.argv[1] if len(sys.argv) > 1 else '.'
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, 'IPL.ROM'), 'wb') as f:
        f.write(build_ipl())
    disk = build_disk()
    for name in ('test.sf7', 'test.dsk'):
        with open(os.path.join(out, name), 'wb') as f:
            f.write(disk)
    with open(os.path.join(out, 'test.sc'), 'wb') as f:
        f.write(build_sc_cart())
    print(f"IPL.ROM (8K), test.sf7/test.dsk (160K), test.sc (32K) in {out}")

if __name__ == '__main__':
    main()
