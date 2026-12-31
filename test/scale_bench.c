// scale_bench.c -- host benchmark for picture scale 100/90/80/70/50:
// hash + quantise + frame-encode a detailed moving frame, and count
// changed 4-byte VRAM chunks (the PCM list diff unit, 176/list).
// Host CPU ratios, not cart fps: the SNES core itself is unchanged
// by scale, so this isolates the picture pipeline saving.
//   cc -O3 -I src test/scale_bench.c src/snespic.c -o /tmp/scale-bench
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "frame.h"
#include "snespic.h"

const uint8_t cvfont[95][8] = {{0}};

static uint16_t frames[8][256 * 224];
static uint8_t prev_want[2 * FRAME_TABLE];

static double now_s(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(void) {
  // Detailed synthetic scene: gradients, blocks, diagonal stripes,
  // shifted per frame so every row is dirty (scrolling fight).
  for (int f = 0; f < 8; f++)
    for (int y = 0; y < 224; y++)
      for (int x = 0; x < 256; x++) {
        int sx = x + f * 3, sy = y + f;
        int r = (sx * 31 / 256) ^ ((sy >> 4) & 7);
        int g = (sy * 63 / 224) ^ ((sx >> 5) & 15);
        int b = ((sx + sy) >> 2) & 31;
        if (((sx >> 3) + (sy >> 3)) & 1) { r = 31 - r; b = 31 - b; }
        if ((sx + sy) % 37 < 3) { r = 31; g = 63; b = 31; }
        frames[f][y * 256 + x] =
            (uint16_t)((r << 11) | (g << 5) | b);
      }
  snespic_init();
  static const int scales[5] = {100, 90, 80, 70, 50};
  printf("scale  active     area  quantise+hash+encode   changed chunks/frame  lists to converge\n");
  for (int si = 0; si < 5; si++) {
    int pct = scales[si], x0, y0, w, h;
    snespic_scale_geometry(pct, &x0, &y0, &w, &h);
    memset(frame_want, 0, sizeof frame_want);
    static uint32_t hashes[192];
    memset(hashes, 0, sizeof hashes);
    uint8_t row[256];
    long chunks = 0;
    int iters = 240;
    double t0 = now_s();
    for (int it = 0; it < iters; it++) {
      const uint16_t *fb = frames[it & 7];
      memcpy(prev_want, frame_want, sizeof prev_want);
      for (int y = 0; y < 192; y++) {
        uint32_t hh = snespic_row_hash_scaled(fb, y, pct);
        if (hh == hashes[y]) continue; // main.c dirty-skip (borders)
        hashes[y] = hh;
        uint8_t prev[32];
        for (int tx = 0; tx < 32; tx++)
          prev[tx] = frame_want[FRAME_TABLE + (y / 8 * 32 + tx) * 8 +
                                (y & 7)];
        snespic_row_prev_scaled(fb, y, pct, row, prev);
        frame_encode_row_range(y, row, x0 / 8, (x0 + w - 1) / 8 + 1);
      }
      if (it >= 8) // steady state only
        for (int i = 0; i < 2 * FRAME_TABLE; i += 4)
          if (memcmp(frame_want + i, prev_want + i, 4)) chunks++;
    }
    double dt = now_s() - t0;
    double ms = dt * 1000.0 / iters;
    double ch = (double)chunks / (iters - 8);
    printf("%4d%%  %3dx%-3d  %5.1f%%  %8.3f ms/frame      %8.0f            %5.2f\n",
           pct, w, h, 100.0 * w * h / (256 * 192), ms, ch, ch / 176.0);
  }
  return 0;
}
