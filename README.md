# SNES (Parrot Cart) — v0.2.5, LakeSnes core

A Parrot Cart SNES plugin: menu, SD loader, LakeSnes core (MIT,
vendored), picture and audio pipeline, input. Street Fighter II
(USA) is simulator-verified into an actual fight. No ROM is bundled.

Put `.sfc` / `.smc` / `.zip` files in `/SNES` on the card (subfolders
are scanned too), or press A on one in the cart menu to launch it
directly. Picking a ROM loads it into PSRAM (512-byte copier header
stripped; zip via the SDK's swzip), shows its parsed internal header
(title, LoROM/HiROM, ROM/SRAM size, region, checksum pair), then fire
plays it. Battery saves (`.sav` beside the ROM) load/save through
the core API (dirty-tracked SRAM writes).

## Controls

- Menu: stick up/down + fire (or USB pad South / keyboard Enter);
  picture scale option 10–100% (default 70%): Left/Right or keypad
  6/9 changes by 1%, keypad 3 adds 10% (wraps 100→10). The choice
  persists in `/SNES/SNES.CFG` (`scale=70`) and is shown in the
  menu and on the ROM info screen, where the same keys adjust it
- Play: Coleco stick = d-pad, left fire = B, right fire = A,
  keypad 1=Y 2=X 3=picture scale +10% (10–100%, wraps) 6/9=scale −1/+1% 4=L 5=R 7=Select 8=Start 0=reset core #=pressed-buttons overlay (off by default, no fps/name overlay; a brief SCALE % label shows when scale changes)
  *=back to list
- USB pad: d-pad/left stick, South=B East=A West=Y North=X, L/R,
  Plus=Start Minus=Select. Pad 2 = player 2. (No console controller 2:
  it costs 179 Z80 cycles at list start and would shift the sample
  stream; player 2 is a second USB pad.)
- USB keyboard: arrows, Z=B X=A A=Y S=X Q=L W=R Enter=Start
  Shift=Select Esc=menu
- RESET, or both fires + * held: back to the cart menu
- F18A (adaptive palette) / SGM badges show in the menu when the kernel probes find them

## How it works / limits (honest)

- CLOCK 200 + XIP plugin (a real 65816+PPU+SPC700/DSP core will not
  fit SRAM beside the frame tables); hot frontend functions are pinned
  to SRAM (`.time_critical.*`), `cvxip_fast()` first in `main()`.
- Custom kernel grafted from parrot-youtube/YARG: sample-stream audio
  (command 4 in the active part, 176+4 slots, 10,749 Hz gapless DAC),
  coherent top-to-bottom picture slots with HUD priority
  (704 B/list ≈ 42 KB/s VRAM diff — the full-screen-motion ceiling),
  F18A/SGM probes, blank_guard resync.
- Picture: core framebuffer 256x224 RGB565, vertically scaled to
  256x192 with line blending (all lines contribute; top health bars
  survive), per-8x1-segment error-optimal-ish Coleco colour pair
  choice, dirty-row skip, published at 30 fps so the diff converges;
  audio runs every frame and never waits for picture. Picture
  scale is any integer 10–100%, default 70%, persisted in
  `/SNES/SNES.CFG` (centred, black borders):
  only the active rectangle is sampled/quantised/encoded and,
  after a short full-screen transition, only its tiles are
  diff-scanned, so smaller scales cost less quantiser CPU and send
  fewer VRAM diff bytes (less tearing/lag). The SNES core itself
  still renders 256x224, so scale does not speed the core. Two colours per
  8x1 segment is the TMS9918A law — fidelity is limited by that.
  With an F18A/Pico9918 (kernel probe), the 14 usable palette
  registers become an adaptive median-cut palette for the current
  scene (checked ~1/s, switched in blanking via kernel list command
  5, ~3 s cooldown, stock palette restored for the menu); without
  one the stock palette/quantiser path is unchanged. ECM tile modes
  were not used: they cap at 256 tiles vs the Graphics II bitmap's
  768 unique segments.
- Audio: core stereo int16, 534 frames/frame, downmixed and run
  through YARG's chain live: Kaiser sinc resample to the 10,749 Hz
  DAC stream, 70 Hz high-pass, +4 dB shelf at 2.5 kHz, slow AGC,
  RMS compressor, 2 ms look-ahead limiter (0.92 ceiling). Rate is
  declared 32,000 Hz so 534 frames yield the 179.39 samples a Coleco
  frame consumes; at 32,040 the ring slowly drained.
- Caps: ROM ≤ 4 MB (ExHiROM/6 MB games out of scope for now), zip
  ≤ 2 MB staging, SRAM save ≤ 128 KB. Enhancement chips (Super FX,
  SA-1, DSP-1…) out of scope unless named later.
- PSRAM map: ROM 0x000000 (4 MB), zip staging 0x400000 (2 MB),
  WRAM 0x600000 (128K), VRAM 0x620000 (64K), SRAM 0x630000 (128K),
  framebuffer 0x650000 (112K), core scratch 0x670000–0x800000.
- Core: LakeSnes via `src/snescore.h`. Surgeries: PPU writes
  RGB565 straight into the frontend framebuffer (956 KiB
  pixelBuffer removed), cart borrows PSRAM ROM + frontend SRAM
  (no copy/expansion malloc), `snes_other.c` not linked, hot
  CPU/SPC/PPU/DSP code in SRAM (`.time_critical`, objcopy rename),
  PPU pixels rendered every second frame (picture publishes at
  30 fps anyway); logic/audio every frame. Core structs
  (WRAM/VRAM/APU RAM) heap in SRAM, ~269 KB of 281,856 free.
- Simulator `--headless --strict` clean = ready for Craig's cart,
  never "works": USB pads, F18A, SGM, XIP cache and SD timing need a
  real-cart verdict, pending.

## Building

```sh
. ~/workspace/parrot-ps1/toolchain-env.sh   # Craig's VM toolchain
cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
ninja -C build        # -> build/SNES.CVP, copy to SNES-vX.Y.Z.CVP fresh
```

Tests: `test/host_test.c` (header/quantiser/resampler/stub contract),
`test/kernel_list_check.py <lists.bin>` (kernel-faithful list walk —
the simulator model alone missed the AY command-number trap in YARG),
`sim/run.sh src --headless --strict --card <card> …`, and
`tools/make-mp4.py <lists.bin> <sound.wav> <out.mp4>` for
video-with-sound + contact sheet.

## Credits

- Parrot Cart plugin template and SDK, Parrot Cart contributors, MIT:
  <https://github.com/plasticbugs/parrot-plugin-template>
- Custom kernel, frame diff, DAC table and sample-stream list code
  grafted from Craig's parrot-youtube v0.7.0 / parrot-yarg plugins
  (MIT, Muse for Craig) — see THIRD-PARTY.md
- LakeSnes SNES core, MIT, Copyright (c) 2021-2023 angelo_wf and
  contributors: <https://github.com/elzo-d/LakeSnes> (vendored in
  `src/vendor/lakesnes` with LICENSE.txt; local surgeries noted in
  README/RELEASE_NOTES)
- TinyUSB (MIT), Raspberry Pi Pico SDK (BSD 3-Clause)

## License

MIT. See LICENSE and THIRD-PARTY.md. No games/ROMs/BIOS in this repo
or in the .CVP.
