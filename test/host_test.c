// host_test.c -- frontend unit tests (no cart, no ROM files):
// header parsing, quantiser segment law, resampler levels/rate,
// stub core frame+audio contract. Build:
//   cc -O2 -I src test/host_test.c src/snespic.c src/snesaudio.c \
//      src/snescore_stub.c -o /tmp/snes-host-test && /tmp/snes-host-test
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "romhdr.h"
#include "snespic.h"
#include "snesaudio.h"
#include "snescore.h"

static int fails;
#define CHECK(cond, msg) do { \
  if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg); fails++; } \
  else printf("ok   %s\n", msg); } while (0)

static void make_rom(uint8_t *rom, uint32_t len, int hirom) {
  memset(rom, 0, len);
  uint8_t *h = rom + (hirom ? 0xFFC0 : 0x7FC0);
  memcpy(h, hirom ? "TEST HIROM GAME      " : "TEST LOROM GAME      ", 21);
  h[0x15] = hirom ? 0x21 : 0x20;
  h[0x16] = 2;    // ROM+RAM+battery
  h[0x17] = 11;   // 2 MB claim
  h[0x18] = 3;    // 8 KB SRAM
  h[0x19] = 1;    // US
  h[0x1C] = 0x34; h[0x1D] = 0x12;
  h[0x1E] = 0xCB; h[0x1F] = 0xED; // complement pair
  h[0x3C] = 0x00; h[0x3D] = 0x80; // reset vector
}

static int16_t audio_buf[534 * 2 * 4];
static int audio_frames;
static void audio_cb(void *ctx, const int16_t *s, int frames) {
  (void)ctx;
  memcpy(audio_buf + audio_frames * 2, s, frames * 4);
  audio_frames += frames;
}

int main(void) {
  static uint8_t rom[0x100000];
  snes_rom_info_t info;
  make_rom(rom, sizeof rom, 0);
  CHECK(snes_parse_header(rom, 0x200000, &info) && !info.hirom,
        "LoROM header parses");
  CHECK(!strcmp(info.title, "TEST LOROM GAME"), "LoROM title");
  CHECK(info.sram_bytes == 8192 && snes_has_battery(&info),
        "SRAM 8K battery");
  CHECK(info.checksum_pair_ok, "checksum pair");
  make_rom(rom, sizeof rom, 1);
  CHECK(snes_parse_header(rom, 0x200000, &info) && info.hirom,
        "HiROM header parses");
  memset(rom, 0xFF, sizeof rom);
  CHECK(!snes_parse_header(rom, sizeof rom, &info),
        "garbage header rejected");

  // Quantiser: solid red frame -> every segment <=2 colours, red-ish.
  static uint16_t fb[256 * 224];
  for (int i = 0; i < 256 * 224; i++) fb[i] = 0xF800;
  snespic_init();
  uint8_t row[256];
  snespic_row(fb, 100, row);
  int reds = 0;
  for (int x = 0; x < 256; x++) if (row[x] == 6 || row[x] == 8 || row[x] == 9) reds++;
  CHECK(reds == 256, "solid red quantises to Coleco red");
  // Gradient: segment law holds on every row.
  for (int y = 0; y < 224; y++)
    for (int x = 0; x < 256; x++)
      fb[y * 256 + x] = (uint16_t)(((x & 31) << 11) | ((y & 63) << 5) |
                                   ((x ^ y) & 31));
  int law_ok = 1;
  for (int y = 0; y < 192; y++) {
    snespic_row(fb, y, row);
    for (int tx = 0; tx < 32; tx++) {
      int seen[16] = {0}, n = 0;
      for (int b = 0; b < 8; b++)
        if (!seen[row[tx * 8 + b] & 15]) { seen[row[tx * 8 + b] & 15] = 1; n++; }
      if (n > 2) law_ok = 0;
    }
  }
  CHECK(law_ok, "2-colours-per-8x1 law on gradient");
  CHECK(snespic_row_hash(fb, 10) == snespic_row_hash(fb, 10),
        "row hash stable");
  // Scaled picture: geometry, black borders, segment law.
  {
    static const int scales[8] = {10, 11, 37, 50, 70, 71, 99, 100};
    int ok = 1;
    for (int si = 0; si < 8; si++) {
      int x0, y0, w, h;
      snespic_scale_geometry(scales[si], &x0, &y0, &w, &h);
      if (w != (256 * scales[si] + 50) / 100 ||
          h != (192 * scales[si] + 50) / 100) ok = 0;
      for (int y = 0; y < 192; y++) {
        snespic_row_prev_scaled(fb, y, scales[si], row, NULL);
        for (int x = 0; x < 256; x++)
          if ((y < y0 || y >= y0 + h || x < x0 || x >= x0 + w) &&
              row[x] != 1) ok = 0;
        for (int tx = 0; tx < 32; tx++) {
          int seen[16] = {0}, n = 0;
          for (int b = 0; b < 8; b++)
            if (!seen[row[tx * 8 + b] & 15]) {
              seen[row[tx * 8 + b] & 15] = 1; n++;
            }
          if (n > 2) ok = 0;
        }
      }
      if (snespic_row_hash_scaled(fb, 0, scales[si]) !=
          snespic_row_hash_scaled(fb, 0, scales[si])) ok = 0;
    }
    CHECK(ok, "scaled 10..100 geometry+borders+law");
  }

  // Resampler: 60 frames of 440 Hz sine at 32040 -> ~10749 samples,
  // peak in range, no clipping to rails for long.
  snesaudio_init();
  int drained = 0;
  static int16_t sine[534 * 2];
  for (int f = 0; f < 60; f++) {
    for (int i = 0; i < 534; i++) {
      double t = (f * 534 + i) / 32040.0;
      int16_t v = (int16_t)(20000 * sin(2 * 3.14159265 * 440 * t));
      sine[i * 2] = sine[i * 2 + 1] = v;
    }
    snesaudio_push(sine, 534, 32040);
    while (snesaudio_ring_level() > 4096) { snesaudio_next(); drained++; }
  }
  int got = drained + snesaudio_ring_level();
  printf("     resampler: %d samples for 1s in, peak %d\n", got,
         snesaudio_peak());
  CHECK(got > 10600 && got < 10900, "resampler rate ~10749/s");
  CHECK(snesaudio_peak() > 60 && snesaudio_peak() <= 127,
        "resampler peak sane, limited");
  int rails = 0, n = 0;
  while (snesaudio_ring_level()) {
    uint8_t v = snesaudio_next();
    if (v == 0 || v == 255) rails++;
    n++;
  }
  CHECK(rails < n / 20, "no sustained DAC clipping");
  uint8_t last = 0;
  for (int i = 0; i < 300; i++) last = snesaudio_next();
  CHECK(last == 128, "underrun decays to rest");

  // Stub core contract.
  static uint8_t wram[128 * 1024], vram[64 * 1024], sram[128 * 1024];
  snescore_cfg_t cfg = {wram, vram, sram, fb, audio_cb, NULL, NULL};
  make_rom(rom, sizeof rom, 0);
  snes_parse_header(rom, 0x200000, &info);
  CHECK(snescore_init(&cfg) == 0, "stub init");
  CHECK(snescore_load_rom(rom, 0x200000, &info) == 0, "stub load_rom");
  CHECK(snescore_is_stub(), "stub labelled stub");
  snescore_set_button(0, SNES_BTN_RIGHT, true);
  snescore_set_button(0, SNES_BTN_B, true);
  audio_frames = 0;
  for (int f = 0; f < 4; f++) snescore_run_frame();
  CHECK(audio_frames == 4 * 534, "stub emits 534 stereo frames/frame");
  int nonzero = 0;
  for (int i = 0; i < audio_frames * 2; i++) if (audio_buf[i]) nonzero++;
  CHECK(nonzero > audio_frames, "stub audio is not silence");
  int colours = 0, seen_c[65536 / 4096] = {0};
  for (int i = 0; i < 256 * 224; i++)
    if (!seen_c[fb[i] >> 12]) { seen_c[fb[i] >> 12] = 1; colours++; }
  CHECK(colours >= 6, "stub pattern has varied colours");
  CHECK(snescore_buttons(0) ==
            (SNES_BTN_MASK(SNES_BTN_RIGHT) | SNES_BTN_MASK(SNES_BTN_B)),
        "stub button state");

  printf(fails ? "HOST TEST: %d FAILURES\n" : "HOST TEST: all ok\n", fails);
  return fails ? 1 : 0;
}
