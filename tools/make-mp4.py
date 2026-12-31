#!/usr/bin/env python3
"""make-mp4.py -- simulator lists.bin + WAV -> MP4 with sound + contact sheet.

Adapted from parrot-youtube/tools/direct-harness/make-mp4.py (recipe:
replay lists.bin through a Python VDP model, render 256x192 at 10 fps,
pipe rawvideo to ffmpeg with the sim WAV). The VDP model (lists2.py in
that harness, kept in /tmp there) is inlined here so this tool is
self-contained in-tree.

Usage:
  python3 tools/make-mp4.py OUTDIR/lists.bin SOUND.wav OUT.mp4 [SECONDS]
Writes OUT.mp4 and OUT-contact.png (6 stage frames) beside it.
"""
import subprocess
import sys

import numpy as np
from PIL import Image

PAL = np.array(
    [[0, 0, 0], [0, 0, 0], [33, 200, 66], [94, 220, 120], [84, 85, 237],
     [125, 118, 252], [212, 82, 77], [66, 235, 245], [252, 85, 84],
     [255, 121, 120], [212, 193, 84], [230, 206, 128], [33, 176, 59],
     [201, 91, 186], [204, 204, 204], [255, 255, 255]], dtype=np.uint8)


def records(path):
    d = open(path, 'rb').read()
    i = 0
    while i + 9 <= len(d):
        kernel = chr(d[i])
        ln = d[i + 3] | d[i + 4] << 8
        ms = d[i + 5] | d[i + 6] << 8 | d[i + 7] << 16
        flags = d[i + 8]
        yield ms, kernel, flags, d[i + 9:i + 9 + ln]
        i += 9 + ln


class VDP:
    def __init__(self):
        self.vram = bytearray(0x4000)
        self.vram[0x1B00] = 0xD0
        self.reg = bytearray([0x02, 0xE0, 0x06, 0xFF, 0x03, 0x36, 0x07, 0x01])
        self.pal = PAL.copy()  # F18A palette emulation (cmd 5)

    def apply(self, s):
        i = 0
        vblank = True
        while i < len(s):
            op = s[i]
            if op == 1:  # VRAM run
                a = (s[i + 1] | s[i + 2] << 8) & 0x3FFF
                n = s[i + 3]
                for k in range(n):
                    self.vram[(a + k) & 0x3FFF] = s[i + 4 + k]
                i += 4 + n
            elif op == 2:  # PSG
                i += 2 + s[i + 1]
            elif op == 3:
                if vblank:  # VDP register
                    self.reg[s[i + 2] & 7] = s[i + 1]
                    i += 3
                else:  # AY writes (active part)
                    i += 2 + 2 * s[i + 1]
            elif op == 4:
                if vblank:  # AY writes (blank part)
                    i += 2 + 2 * s[i + 1]
                else:  # sample stream: 176 slots of 9B + 20 tail bytes
                    sn = s[i + 1]
                    i += 2
                    for _ in range(sn):
                        a = (s[i + 3] | s[i + 4] << 8) & 0x3FFF
                        self.vram[a:a + 4] = s[i + 5:i + 9]
                        i += 9
                    i += 20
                    break
            elif op == 5 and vblank:  # F18A palette load
                for k in range(16):
                    self.pal[k] = [(s[i + 1 + 2 * k] & 15) * 17,
                                   (s[i + 2 + 2 * k] >> 4) * 17,
                                   (s[i + 2 + 2 * k] & 15) * 17]
                i += 33
            elif op == 0:
                i += 1
                if vblank:
                    vblank = False
                else:
                    break
            else:
                raise ValueError(f'op {op} at {i}')

    def pic(self):
        v = np.frombuffer(bytes(self.vram), dtype=np.uint8)
        names = v[0x1800:0x1800 + 768].reshape(24, 32).astype(int)
        y = np.arange(192)
        third = (y >> 6)[:, None]
        line = (y & 7)[:, None]
        name_row = np.repeat(names, 8, axis=0)
        t = ((third << 8) | name_row) * 8 + line
        pat = v[t]
        col = v[0x2000 + t]
        bits = ((pat[:, :, None] >> (7 - np.arange(8))) & 1).astype(bool)
        pix = np.where(bits, (col >> 4)[:, :, None],
                       (col & 15)[:, :, None]).reshape(192, 256)
        pix[pix == 0] = self.reg[7] & 15
        return pix


def main():
    lists_bin, wav, out_mp4 = sys.argv[1], sys.argv[2], sys.argv[3]
    recs = list(records(lists_bin))
    end = float(sys.argv[4]) if len(sys.argv) > 4 else \
        (recs[-1][0] / 1000.0 if recs else 10.0)
    print(f'{len(recs)} lists, {end:.1f}s')
    # Contact sheet: 6 evenly spaced stage frames.
    v = VDP()
    idx = 0
    stages = []
    for j in range(6):
        t = end * 1000 * (j + 0.5) / 6
        while idx < len(recs) and recs[idx][0] <= t:
            v.apply(recs[idx][3])
            idx += 1
        stages.append(Image.fromarray(v.pal[v.pic()]))
    contact = Image.new('RGB', (768, 384))
    for j, im in enumerate(stages):
        contact.paste(im.resize((256, 192), Image.NEAREST),
                      ((j % 3) * 256, (j // 3) * 192))
    contact_path = out_mp4.rsplit('.', 1)[0] + '-contact.png'
    contact.save(contact_path)
    print('contact sheet', contact_path)
    # MP4 at 10 fps with the sim WAV.
    v = VDP()
    idx = 0
    ff = subprocess.Popen(
        ['ffmpeg', '-y', '-v', 'error', '-f', 'rawvideo', '-pix_fmt',
         'rgb24', '-s', '256x192', '-r', '10', '-i', '-', '-i', wav,
         '-t', str(end), '-vf', 'scale=768:576:flags=neighbor',
         '-c:v', 'libx264', '-pix_fmt', 'yuv420p', '-crf', '18',
         '-c:a', 'aac', '-b:a', '128k', '-shortest', out_mp4],
        stdin=subprocess.PIPE)
    for f in range(int(end * 10)):
        t = f * 100
        while idx < len(recs) and recs[idx][0] <= t:
            v.apply(recs[idx][3])
            idx += 1
        ff.stdin.write(v.pal[v.pic()].tobytes())
    ff.stdin.close()
    ff.wait()
    print('mp4', out_mp4, 'ffmpeg', ff.returncode)
    return ff.returncode


if __name__ == '__main__':
    sys.exit(main())
