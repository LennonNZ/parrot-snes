# SNES 0.2.5 — picture scale option 10–100%, default 70% (simulator)

Craig: automatically add an option to change scaling from 10 to
100, default 70.

- Menu shows `Scale 70%  Left/Right 6/9  3=+10`; ROM info screen
  shows the same option. Left/Right or keypad 6/9 changes scale by
  1% (clamped 10–100), keypad 3 adds 10% and wraps 100→10. The
  same keypad controls work during play, with a brief `SCALE n%`
  label at the bottom (no fps/name overlay).
- Default is 70%. The choice persists as plain text
  `scale=70` in `/SNES/SNES.CFG` (created on first run, updated
  0.5 s after the last change so rapid 6/9 presses write once;
  also flushed when leaving play). A `SNES_SCALE_PCT` test-build
  define still overrides and is not persisted.
- Geometry/quantiser already accepted any integer scale; host
  test now covers 10/11/37/50/70/71/99/100% geometry, black
  borders and the 2-colours-per-8x1 law.

- Verified: host test all ok (incl. 10..100 scales); cart build
  CLOCK 200/XIP, SNES 0.2.5, 257,680 bytes RAM free; simulator
  --headless --strict fresh card: menu Scale 70% -> Right/9/6/3
  -> 81% -> info 81% -> SF2 player select Ryu vs Ken fight ->
  keypad 3/6/9 in play 91/90/91% with SCALE label; SNES.CFG
  persisted scale=91 and a second run on the same card opened
  at Scale 91%. 4,296 lists, kernel list check 0 truncating.
  Video/contact in your_files. Simulator only; real cart pending.

# SNES 0.2.4 — picture scale 100/90/80/70/50% (simulator)

Craig: try reducing scaling to 90/80/70/50%, see if it runs
better, show videos.

- Keypad 3 cycles scale during play (info screen shows current).
  Centred active picture 256x192 / 230x173 / 205x154 / 179x134 /
  128x96, black borders. Only active pixels/segments are sampled,
  hashed, quantised and encoded; after a 90-list full-screen
  transition (borders clear) the PCM diff scan and HUD priority
  cover only active tiles. 90/80% nearest-x + vertical blend
  (bilinear ate the saving), 70/50% bilinear. Core still renders
  256x224: scale saves picture pipeline + VRAM diff, not core CPU.
- Host bench (test/scale_bench.c, detailed moving frame,
  hash+quantise+encode): 100% 1.44 ms/frame, 2724 changed
  4-byte chunks; 90% ~1.45 ms (no CPU saving), 2276 chunks
  (-16%); 80% 1.14 ms (-21%), 1829 (-33%); 70% 0.97 ms (-33%),
  1414 (-48%); 50% 0.52 ms (-64%), 689 (-75%). Chunks/176 slots
  = lists for a full-motion frame to converge: 15.5 / 12.9 /
  10.4 / 8.0 / 3.9.
- Simulator SF2, same 72 s script to Ryu vs Chun-Li fight at
  every scale, --headless --strict clean, 4176 lists, kernel
  list check 0 truncating, audio identical (mean -28.7 dB,
  peak -11.2 dB). Useful (VRAM-changing) PCM slots in the fight
  40-72 s: 100% 76.6%, 90% 72.4%, 80% 66.6%, 70% 60.3%,
  50% 47.8% -- less diff demand, faster convergence, less
  tearing. Videos per scale + combined compare in your_files.
- Verdict: 90% barely helps; 80% is the sweet spot (noticeably
  less tearing, picture still big); 70% clearly smoother;
  50% fastest convergence but small. Real-cart fps still
  Craig's test -- simulator/host numbers are not cart speed.
- 250 MHz: not in this build. SDK CLOCK.md says 200 MHz is the
  offered ceiling, 250 needs a voltage raise beyond 1.10 V that
  it will not guess (DVDD recommended max 1.16 V, regulator
  +-3%, watchdog reboot does not reset POWMAN voltage), plus
  PSRAM at clk_sys/3. Bus loops are simulated at 250, but no
  voltage is proven safe for this board; research ongoing,
  nothing to try on Craig's cart yet.

# SNES 0.2.3 — F18A adaptive palette (simulator-emulated)

Craig: add F18A support and emulate it; keep v0.2.2 YARG-way audio;
speed the processor safely per SDK.

- F18A/Pico9918 detected by the existing kernel probe: palette
  registers 2..15 become a median-cut adaptive palette for the
  scene (RGB444, index-matched to the previous palette to limit
  churn), checked ~1/s, switched only on >=18% sampled MSE gain
  with ~3 s cooldown. New kernel list command 5 (blank part:
  unlock, VR47 palette load, relock; skipped on stock chip, so
  stock lists are unchanged). Quantiser mirrors the loaded palette.
  Stock palette restored on return to menu. ECM not used (256-tile
  cap vs 768-segment bitmap).
- Simulator F18A emulation: SNES_FORCE_F18A define (sim has no
  kernel probe), host model + kernel_list_check + make-mp4 all
  model command 5 and render with the loaded palette.
- Verified: SF2 script 90 s stock vs F18A, both --headless
  --strict clean, 5,251 lists, 0 truncating; F18A run 14 palette
  loads (pre-cooldown build), audio identical (peak 0.271 both,
  v0.2.2 chain untouched). Compare video/contact in your_files.
  Real F18A cart still Craig's test.
- Speed: already at the SDK ceiling -- CLOCK 200 in
  cvcart_plugin (150 default; 200 = +33%, PSRAM 100 MHz, XIP
  clk/3, voltage left at 1.10 V). SDK CLOCK.md: 250 MHz needs a
  voltage raise it won't guess, so not done. Hot core/frontend
  code already SRAM-pinned, cvxip_fast() first in main.

# SNES 0.2.2 — audio fixed the YARG way (simulator)

Craig: fix audio like YARG, listen. Root cause found by measuring
the v0.2.1 capture: linear interpolation + a one-pole lowpass whose
alpha gave ~500 Hz cutoff (comment claimed 4.5 kHz) — 89% of energy
below 500 Hz, peak -11.2 dB, RMS -34.8 dB. Muffled and quiet.

- Replaced with YARG's chain streaming (src/snesaudio.c): Kaiser
  sinc resampler (96 taps, 16x kernel, fc 0.455*min(in,out), YARG
  conv_emit maths), 70 Hz high-pass, +4 dB shelf at 2.5 kHz, slow
  AGC (quarter-second RMS, cap 4x, slewed), RMS compressor
  (thr 0.14, ratio 3, makeup 3.8), 2 ms look-ahead limiter to a
  0.92 ceiling. Faded idle gate on underrun kept.
- Rate declared 32,000 Hz (was 32,040): 534 frames per Coleco TV
  frame must yield 179.39 DAC samples or the ring slowly drains.
- Verified: host tests pass (peak 118/127, no rails); cart build
  CLOCK 200 XIP, 208,384 bytes, 287,820 RAM free; simulator
  --headless --strict SF2 script to actual fight/KO, kernel list
  check 0 truncating. Measured on the capture (loudest 10 s):
  energy above 1 kHz 1.9% -> 21.4%, RMS -34.8 -> -30.4 dB overall,
  no dropouts after music starts, no rail samples. Peak -11.1 dB
  is the simulator PSG model's ceiling, same as before.
  Real-cart audio still Craig's test.

# SNES 0.2.1 — dots/tearing/speed fixes (simulator)

Craig: dots at the bottom, slight tearing, maybe a little slow;
remove fps/name overlay top.

- Dots were the button overlay: one "." per unpressed button at
  y=184. Overlay is now off by default, top fps/name overlay
  removed entirely, # toggles a pressed-buttons-only readout
  (no dots).
- Tearing: picture diff was band-ordered (scattered thirds,
  pattern before colour) and lists could publish mid-quantise
  (partial frame). Now coherent top-to-bottom pattern+colour
  sweep with HUD (top two tile rows) priority slots every list,
  no publish until the frame is fully quantised, canonical
  colour-pair order + uniform-segment encoding + quantiser
  temporal hysteresis to cut VRAM churn. The 704 B/list
  (42 KB/s) diff ceiling remains: full-screen scrolling still
  converges over several lists, now as a sweep instead of patches.
- Speed: system/APU/DMA/cart/input core files moved into SRAM
  with CPU/SPC/PPU/DSP (menu entries moved to PSRAM to pay;
  292,664 bytes RAM free below 0x2007EC00), per-frame main
  functions in SRAM, APU catchup fixed-point instead of a double
  add every 2 master cycles, quantiser distance table
  (<=64 dist2/segment instead of up to 576) + shift expansion.
- Verified: cart build CLOCK 200 XIP, image 201,984 bytes;
  simulator --headless --strict SF2 script info -> Capcom ->
  title -> select Ryu -> VS Dhalsim -> fight, no dots, no top
  overlay; kernel list check 0 truncating; WAV peak -11.4 dBFS,
  82 s with sound; host tests pass. Real-cart fps still Craig's
  test (simulator clock is not cart speed).

# SNES 0.2.0 — LakeSnes core, Street Fighter II playable (simulator)

Craig approved building/running the cloned LakeSnes code
2027-01-01. Real core integrated behind `src/snescore.h`
(`src/snescore_lakesnes.c`, vendored MIT core in
`src/vendor/lakesnes` with LICENSE.txt; `snes_other.c` not linked).
No ROM bundled; Craig's Street Fighter II (USA).sfc used only on a
/tmp test card.

- Surgeries: PPU `pixelBuffer` (956 KiB) removed — PPU writes
  RGB565 directly into the 256x224 frontend framebuffer, hi-res
  subpixels averaged; cart borrows PSRAM ROM (non-power-of-two
  images mirrored in PSRAM) + frontend SRAM buffer, dirty-tracked;
  hot CPU/SPC/PPU/DSP objects renamed to `.time_critical.*` SRAM
  sections (`tools/lakesnes-to-ram.py`); PPU pixels rendered every
  second frame (30 fps publish ceiling), logic/audio every frame.
- Build: CLOCK 200 XIP, image 199,424 bytes, RAM free 281,856
  bytes; core heap structs ~269 KB (WRAM/VRAM/APU RAM in SRAM).
  Fresh copy `SNES-v0.2.0.CVP`.
- Simulator `--headless --strict`, scripted inputs: menu/info →
  Capcom logo → title → GAME START → player select (Ryu) → VS
  Dhalsim → actual fight, stick/fire/keypad attacks move Ryu.
  Overlay reads 59-60 fps in sim — **sim clock, not cart speed**;
  real-cart fps/audio/USB/F18A/SGM unproven until Craig tests.
  Kernel list check: 0 truncating. WAV peak -11.4 dBFS, no
  clipping, 87 s with sound in the 100 s run. Video/contact in
  `~/workspace/your_files/` (game imagery kept out of repo).
- Limits: enhancement chips out of scope; ROM ≤4 MB, zip ≤2 MB;
  two colours per 8x1 segment (TMS9918A law) — colours are
  approximate; player 2 via second USB pad only.

# SNES 0.1.0 — frontend scaffold + STUB core (simulator only)

First build. **No SNES emulation**: the core is a labelled stub
(animated test pattern + tone/music loop) behind `src/snescore.h`,
proving menu → SD load → header parse → quantise → sample-stream
audio → input end to end. LakeSnes integration is pending Craig's
approval to build/run cloned code; nothing from `core-scout/` is
built or copied. Real-cart verdict pending (simulator strict-clean
only; USB/F18A/SGM/XIP/SD timing unproven on hardware).

- Scaffold from parrot-sc3000 `tools/new-plugin.py` (generated to /tmp,
  rsynced in preserving `core-scout/`; SC-3000 leftovers removed).
  ID `craigwhitmore.snes`, CLOCK 200, XIP, features PADS KEYBOARD
  CARD PSRAM, HOME `/SNES`, OPENS `.sfc .smc .zip`, FILE `SNES.CVP`,
  fresh copy `SNES-v0.1.0.CVP`. BACK_TO_BACK without CONTROLLER2
  (179 T would shift the sample stream; player 2 = second USB pad).
- Kernel/picture/audio grafted from parrot-youtube v0.7.0 (YARG
  lineage): sample-stream command 4, 176+4 slots, 10,749 Hz,
  `pcm_table.h`, `frame.h` diff, band-ordered picture slots,
  blank_guard, F18A/SGM probe badges. Kernel list checker included
  (`test/kernel_list_check.py`); sim host model patched with
  YouTube's custom-kernel list handling so `--strict` understands
  command 4.
- Menu scans `/SNES` (recursive, sorted), launched-file support
  (`cvf_launch`/`cvsd_open_launched`, launched folder also listed),
  ROM load to PSRAM with progress, copier-header strip, zip via SDK
  swzip (first `.sfc`/`.smc` entry), SNES header parse + info screen,
  battery `.sav` load/save beside the ROM.
- Picture: 256x224 RGB565 → 256x192 vertical line-blend scale,
  per-segment error-optimal-ish colour pair, dirty-row skip, 30 fps
  publish (42 KB/s diff ceiling). Audio: 534 stereo frames/frame at
  32,040 Hz → 10,749 Hz mono DAC, limiter, faded underrun.
- Input: Coleco pad + keypad mapping, USB pads (full SNES set, 2P),
  USB keyboard; pressed-button overlay + fps overlay.
- Build: RAM free 340,152 bytes below 0x2007EC00 (XIP; code in
  flash). Image 114,944 bytes.
- Simulator evidence (Craig's Street Fighter II USA .sfc on a /tmp
  card, test only, not in repo): menu lists it (2048K), info screen
  Title "Street Fighter 2", LoROM type 0, ROM 2048 KB SRAM 0,
  US NTSC, checksum 3A88 pair ok; stub plays at 59–60 fps overlay,
  scripted stick/fire/keypad inputs move/recolour the sprite and
  show on the button overlay. `--headless --strict` clean: 831
  lists, 656 PCM sample lists at constant 59,940 T, 0 truncating
  (kernel list check passes), 0 sample-list reruns. Launched-file
  (`--open`) and zip-card runs also strict-clean. WAV: steady peak
  ~0.20, onset 0.278, no clipping, silent only in menu. Video +
  contact sheet: `screenshots/snes-v0.1.0-stub.mp4` /
  `-contact.png`. Host tests (`test/host_test.c`) all pass.

Next (needs Craig's approval first): LakeSnes integration behind
`snescore.h` — see README/THIRD-PARTY and the scout
(`~/workspace/parrot-snes-scout.md`). Known surgeries: PPU
pixelBuffer (956 KiB) must go (render scanlines into the frontend
framebuffer / video_line callback), cart ROM copy must go (borrow
the PSRAM pointer), double `apuCatchupCycles` to fixed-point, hot
core code into SRAM sections so the 16 KB XIP cache serves PSRAM.
