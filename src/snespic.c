// snespic.c -- see snespic.h. Palette RGB values are the usual
// TMS9918A approximations (same table the list-replay tools use);
// with an F18A the kernel loads its palette and colours land closer,
// the quantiser's choices are unchanged (stock path is the baseline).
#include "snespic.h"
#include <string.h>

#if defined(__arm__) || defined(__ARM_ARCH)
#define HOT __attribute__((section(".time_critical.snespic")))
#else
#define HOT
#endif

// Coleco colours 1..15 (0 unused/backdrop). Mutable: with an F18A
// the plugin loads an adaptive palette into the chip and mirrors it
// here so the quantiser chooses against the colours actually shown.
static const uint8_t stock_pal[16][3] = {
    {0, 0, 0},       {0, 0, 0},       {33, 200, 66},   {94, 220, 120},
    {84, 85, 237},   {125, 118, 252}, {212, 82, 77},   {66, 235, 245},
    {252, 85, 84},   {255, 121, 120}, {212, 193, 84},  {230, 206, 128},
{33, 176, 59},   {201, 91, 186},  {204, 204, 204}, {255, 255, 255}};
static uint8_t pal[16][3];

static uint8_t lut444[4096];
static int lut_ready;

static void rgb565(uint16_t p, int *r, int *g, int *b) {
  int r5 = p >> 11 & 31, g6 = p >> 5 & 63, b5 = p & 31;
  *r = (r5 << 3) | (r5 >> 2);
  *g = (g6 << 2) | (g6 >> 4);
  *b = (b5 << 3) | (b5 >> 2);
}
static inline int dist2(int r, int g, int b, int c) {
  int dr = r - pal[c][0], dg = g - pal[c][1], db = b - pal[c][2];
  // Slight green weight, as eyes (and MSE checks) prefer.
  return dr * dr + 2 * dg * dg + db * db;
}

static void build_lut(void) {
  for (int i = 0; i < 4096; i++) {
    int r = (i >> 8 & 15) * 17, g = (i >> 4 & 15) * 17, b = (i & 15) * 17;
    int best = 1, bd = 1 << 30;
    for (int c = 1; c < 16; c++) {
      int d = dist2(r, g, b, c);
      if (d < bd) { bd = d; best = c; }
    }
    lut444[i] = (uint8_t)best;
  }
  lut_ready = 1;
}
void snespic_stock_palette(uint16_t out[16]) {
  for (int i = 0; i < 16; i++)
    out[i] = (uint16_t)(((stock_pal[i][0] >> 4) << 8) |
                        ((stock_pal[i][1] >> 4) << 4) |
                        (stock_pal[i][2] >> 4));
}
void snespic_set_palette(const uint16_t pal444[16]) {
  for (int i = 0; i < 16; i++) {
    pal[i][0] = (uint8_t)((pal444[i] >> 8 & 15) * 17);
    pal[i][1] = (uint8_t)((pal444[i] >> 4 & 15) * 17);
    pal[i][2] = (uint8_t)((pal444[i] & 15) * 17);
  }
  build_lut();
}
void snespic_init(void) {
  if (lut_ready) return;
  memcpy(pal, stock_pal, sizeof pal);
  build_lut();
}
// Median-cut over sampled RGB444 pixels into 14 boxes (indices 2..15).
typedef struct { uint16_t c; uint16_t n; } bin_t;
static bin_t bins[4096];
static int box_chan;
static int bin_cmp(const void *a, const void *b) {
  int ca = ((const bin_t *)a)->c, cb = ((const bin_t *)b)->c;
  int va = box_chan == 0 ? ca >> 8 & 15 : box_chan == 1 ? ca >> 4 & 15 : ca & 15;
  int vb = box_chan == 0 ? cb >> 8 & 15 : box_chan == 1 ? cb >> 4 & 15 : cb & 15;
  return va - vb;
}
#include <stdlib.h>
static uint32_t pal_error(const uint16_t p[16]) {
  uint64_t err = 0;
  for (int i = 0; bins[i].n; i++) {
    int r = (bins[i].c >> 8 & 15) * 17, g = (bins[i].c >> 4 & 15) * 17,
        b = (bins[i].c & 15) * 17, best = 1 << 30;
    for (int k = 1; k < 16; k++) {
      int dr = r - (p[k] >> 8 & 15) * 17, dg = g - (p[k] >> 4 & 15) * 17,
          db = b - (p[k] & 15) * 17;
      int d = dr * dr + 2 * dg * dg + db * db;
      if (d < best) best = d;
    }
    err += (uint64_t)best * bins[i].n;
  }
  return err > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)err;
}
int snespic_adaptive_palette(const uint16_t *fb, const uint16_t cur[16],
                             uint16_t out[16]) {
  static uint16_t hist[4096];
  memset(hist, 0, sizeof hist);
  for (int y = 0; y < 224; y += 2)
    for (int x = 0; x < 256; x += 2) {
      uint16_t px = fb[y * 256 + x];
      hist[((px >> 4) & 0xF00) | ((px >> 3) & 0xF0) | ((px >> 1) & 0xF)]++;
    }
  int nb = 0;
  for (int i = 0; i < 4096; i++)
    if (hist[i]) { bins[nb].c = (uint16_t)i; bins[nb].n = hist[i]; nb++; }
  bins[nb].n = 0;
  if (nb < 15) { memcpy(out, cur, 32); return 0; }
  typedef struct { int lo, hi; uint32_t n; } box_t;
  box_t box[14] = {{0, nb, 0}};
  for (int i = 0; i < nb; i++) box[0].n += bins[i].n;
  int nbox = 1;
  while (nbox < 14) {
    int bi = -1; uint32_t bs = 0; int bchan = 0;
    for (int i = 0; i < nbox; i++) {
      if (box[i].hi - box[i].lo < 2) continue;
      int mn[3] = {15, 15, 15}, mx[3] = {0, 0, 0};
      for (int j = box[i].lo; j < box[i].hi; j++)
        for (int ch = 0; ch < 3; ch++) {
          int v = ch == 0 ? bins[j].c >> 8 & 15 : ch == 1 ? bins[j].c >> 4 & 15 : bins[j].c & 15;
          if (v < mn[ch]) mn[ch] = v;
          if (v > mx[ch]) mx[ch] = v;
        }
      int ch = 0;
      for (int k = 1; k < 3; k++) if (mx[k] - mn[k] > mx[ch] - mn[ch]) ch = k;
      uint32_t score = box[i].n * (uint32_t)(mx[ch] - mn[ch] + 1);
      if (score > bs) { bs = score; bi = i; bchan = ch; }
    }
    if (bi < 0) break;
    box_chan = bchan;
    qsort(bins + box[bi].lo, box[bi].hi - box[bi].lo, sizeof(bin_t), bin_cmp);
    uint32_t half = box[bi].n / 2, acc = 0;
    int mid = box[bi].lo;
    while (mid < box[bi].hi - 1 && acc < half) acc += bins[mid++].n;
    box[nbox] = (box_t){mid, box[bi].hi, box[bi].n - acc};
    box[bi].hi = mid; box[bi].n = acc;
    nbox++;
  }
  uint16_t cand[16] = {0, 0};
  for (int i = 0; i < nbox; i++) {
    uint32_t sr = 0, sg = 0, sb = 0;
    for (int j = box[i].lo; j < box[i].hi; j++) {
      sr += (uint32_t)(bins[j].c >> 8 & 15) * bins[j].n;
      sg += (uint32_t)(bins[j].c >> 4 & 15) * bins[j].n;
      sb += (uint32_t)(bins[j].c & 15) * bins[j].n;
    }
    uint32_t n = box[i].n ? box[i].n : 1;
    cand[2 + i] = (uint16_t)(((sr / n) << 8) | ((sg / n) << 4) | (sb / n));
  }
  for (int i = 2 + nbox; i < 16; i++) cand[i] = cur[i];
  // Greedy index matching to cur: old indices stay roughly right
  // while the VRAM diff converges after a palette switch.
  out[0] = out[1] = 0;
  int used[16] = {0};
  for (int i = 2; i < 16; i++) {
    int best = -1, bd = 1 << 30;
    for (int j = 2; j < 16; j++) {
      if (used[j]) continue;
      int dr = (int)(cur[i] >> 8 & 15) - (cand[j] >> 8 & 15);
      int dg = (int)(cur[i] >> 4 & 15) - (cand[j] >> 4 & 15);
      int db = (int)(cur[i] & 15) - (cand[j] & 15);
      int d = dr * dr + 2 * dg * dg + db * db;
      if (d < bd) { bd = d; best = j; }
    }
    used[best] = 1; out[i] = cand[best];
  }
  uint32_t ecur = pal_error(cur), enew = pal_error(out);
  if (!ecur || enew >= ecur) return 0;
  return (int)((uint64_t)(ecur - enew) * 100 / ecur);
}

uint8_t snespic_nearest(uint16_t p) {
  if (!lut_ready) snespic_init();
  int idx = ((p >> 4) & 0xF00) | ((p >> 3) & 0xF0) | ((p >> 1) & 0xF);
  return lut444[idx];
}

// Source line position for output row y, in 1/256 line units.
static void src_pos(int y, int *y0, int *frac) {
  // Centre-aligned scale: src = (y + 0.5) * 224/192 - 0.5
  int pos = ((2 * y + 1) * 224 * 128) / 192 - 128;
  if (pos < 0) pos = 0;
  if (pos > 223 * 256) pos = 223 * 256;
  *y0 = pos >> 8;
  *frac = pos & 255;
}

void snespic_scale_geometry(int scale_pct, int *x0, int *y0, int *w,
                            int *h) {
  if (scale_pct < 10) scale_pct = 10;
  if (scale_pct > 100) scale_pct = 100;
  *w = (256 * scale_pct + 50) / 100;
  *h = (192 * scale_pct + 50) / 100;
  *x0 = (256 - *w) / 2;
  *y0 = (192 - *h) / 2;
}

// Source position (1/256 pixel units) for active output coordinate
// i of n, centre-aligned over the full 256x224 source.
static void src_pos_scaled(int i, int n, int src_n, int *p0, int *frac) {
  int pos = ((2 * i + 1) * src_n * 128) / n - 128;
  if (pos < 0) pos = 0;
  if (pos > (src_n - 1) * 256) pos = (src_n - 1) * 256;
  *p0 = pos >> 8;
  *frac = pos & 255;
}

HOT uint32_t snespic_row_hash(const uint16_t *fb, int y) {
  int y0, frac;
  src_pos(y, &y0, &frac);
  const uint16_t *a = fb + y0 * 256;
  const uint16_t *b = fb + (y0 < 223 ? y0 + 1 : y0) * 256;
  uint32_t h = 2166136261u ^ (uint32_t)(y0 << 8 | frac);
  for (int x = 0; x < 256; x += 2) {
    uint32_t wa, wb;
    __builtin_memcpy(&wa, a + x, 4);
    __builtin_memcpy(&wb, b + x, 4);
    h = (h ^ wa) * 16777619u;
    h = (h ^ wb) * 16777619u;
  }
  return h;
}

// Cached source-x mapping per scale: src_pos_scaled does a division,
// and doing that per pixel per row ate the whole scaling saving
// (90% measured slower than 100% before this cache).
static int xmap_scale, xmap_sx[256], xmap_fx[256];
static void ensure_xmap(int scale_pct, int w) {
  if (xmap_scale == scale_pct) return;
  for (int i = 0; i < w; i++)
    src_pos_scaled(i, w, 256, &xmap_sx[i], &xmap_fx[i]);
  xmap_scale = scale_pct;
}

HOT uint32_t snespic_row_hash_scaled(const uint16_t *fb, int y,
                                     int scale_pct) {
  if (scale_pct >= 100) return snespic_row_hash(fb, y);
  int x0, y0, w, hgt;
  snespic_scale_geometry(scale_pct, &x0, &y0, &w, &hgt);
  uint32_t h = 2166136261u ^ (uint32_t)(scale_pct << 16 | y);
  if (y < y0 || y >= y0 + hgt) return h; // border row: constant
  int sy, fy;
  src_pos_scaled(y - y0, hgt, 224, &sy, &fy);
  const uint16_t *a = fb + sy * 256;
  const uint16_t *b = fb + (sy < 223 ? sy + 1 : sy) * 256;
  h ^= (uint32_t)(sy << 8 | fy);
  // Sample the source columns this scaled row actually uses (every
  // second active pixel, as the 100% hash samples every second x).
  ensure_xmap(scale_pct, w);
  for (int i = 0; i < w; i += 2) {
    int sx = xmap_sx[i];
    if (scale_pct >= 80 && xmap_fx[i] >= 128 && sx < 255) sx++;
    h = (h ^ (uint32_t)(a[sx] | (uint32_t)b[sx] << 16)) * 16777619u;
    if (scale_pct < 80 && sx < 255)
      h = (h ^ (uint32_t)(a[sx + 1] | (uint32_t)b[sx + 1] << 16)) *
          16777619u;
  }
  return h;
}

HOT static void quantise_segments(const uint8_t rgb[256][3], int tx_lo,
                                  int tx_hi, uint8_t row[256],
                                  const uint8_t prev[32]);

HOT void snespic_row_prev(const uint16_t *fb, int y, uint8_t row[256],
                         const uint8_t prev[32]) {
  if (!lut_ready) snespic_init();
  int y0, frac;
  src_pos(y, &y0, &frac);
  const uint16_t *la = fb + y0 * 256;
  const uint16_t *lb = fb + (y0 < 223 ? y0 + 1 : y0) * 256;
  // Blend the two source lines into RGB triples once per row.
  static uint8_t rgb[256][3];
  for (int x = 0; x < 256; x++) {
    int r0, g0, b0, r1, g1, b1;
    rgb565(la[x], &r0, &g0, &b0);
    if (frac) {
      rgb565(lb[x], &r1, &g1, &b1);
      rgb[x][0] = (uint8_t)((r0 * (256 - frac) + r1 * frac) >> 8);
      rgb[x][1] = (uint8_t)((g0 * (256 - frac) + g1 * frac) >> 8);
      rgb[x][2] = (uint8_t)((b0 * (256 - frac) + b1 * frac) >> 8);
    } else {
      rgb[x][0] = (uint8_t)r0; rgb[x][1] = (uint8_t)g0; rgb[x][2] = (uint8_t)b0;
    }
  }
  quantise_segments(rgb, 0, 32, row, prev);
}

// Segment pair-choice over tx in [tx_lo,tx_hi); rgb is the blended
// row. Split out so scaled rows quantise only active segments.
HOT static void quantise_segments(const uint8_t rgb[256][3], int tx_lo,
                                  int tx_hi, uint8_t row[256],
                                  const uint8_t prev[32]) {
  for (int tx = tx_lo; tx < tx_hi; tx++) {
    // Candidates: distinct LUT colours in this segment.
    uint8_t cand[8];
    int nc = 0;
    for (int b = 0; b < 8; b++) {
      int x = tx * 8 + b;
      int idx = ((rgb[x][0] >> 4) << 8) | ((rgb[x][1] >> 4) << 4) |
                (rgb[x][2] >> 4);
      uint8_t c = lut444[idx];
      int seen = 0;
      for (int i = 0; i < nc; i++) seen |= cand[i] == c;
      if (!seen) cand[nc++] = c;
    }
    if (nc == 1 && !prev) {
      memset(row + tx * 8, cand[0], 8);
      continue;
    }
    int prev1 = -1, prev2 = -1;
    if (prev) {
      int pc[2] = {prev[tx] >> 4, prev[tx] & 15};
      for (int k = 0; k < 2; k++) {
        int c = pc[k] ? pc[k] : 1;
        int j;
        for (j = 0; j < nc; j++) if (cand[j] == c) break;
        if (j == nc && nc < 8) cand[nc++] = (uint8_t)c;
        if (k == 0) prev1 = j < nc ? j : -1;
        else prev2 = j < nc ? j : -1;
      }
    }
    // Score every pair (and single) by summed nearest-of-pair error.
    // Distances pixel x candidate are computed once (<=64 dist2 per
    // segment instead of up to 576 recomputed inside the pair loops).
    int dist[8][8];
    for (int b = 0; b < 8; b++) {
      int x = tx * 8 + b;
      for (int i = 0; i < nc; i++)
        dist[b][i] = dist2(rgb[x][0], rgb[x][1], rgb[x][2], cand[i]);
    }
    int best1 = 0, best2 = 0, best_err = 1 << 30;
    for (int i = 0; i < nc; i++)
      for (int j = i; j < nc; j++) {
        int err = 0;
        for (int b = 0; b < 8; b++) {
          int d1 = dist[b][i], d2 = dist[b][j];
          err += d1 < d2 ? d1 : d2;
          if (err >= best_err) break;
        }
        if (err < best_err) {
          best_err = err; best1 = i; best2 = j;
        }
      }
    if (prev1 >= 0 && prev2 >= 0 &&
        !(prev1 == best1 && prev2 == best2)) {
      int err = 0;
      for (int b = 0; b < 8; b++) {
        int d1 = dist[b][prev1], d2 = dist[b][prev2];
        err += d1 < d2 ? d1 : d2;
      }
      if (err <= best_err + best_err / 8 + 64) {
        best1 = prev1; best2 = prev2;
      }
    }
    for (int b = 0; b < 8; b++)
      row[tx * 8 + b] =
          (uint8_t)(dist[b][best1] <= dist[b][best2] ? cand[best1]
                                                     : cand[best2]);
  }
}

HOT void snespic_row_prev_scaled(const uint16_t *fb, int y,
                                 int scale_pct, uint8_t row[256],
                                 const uint8_t prev[32]) {
  if (scale_pct >= 100) {
    snespic_row_prev(fb, y, row, prev);
    return;
  }
  if (!lut_ready) snespic_init();
  int x0, y0, w, hgt;
  snespic_scale_geometry(scale_pct, &x0, &y0, &w, &hgt);
  memset(row, 1, 256); // Coleco black border
  if (y < y0 || y >= y0 + hgt) return;
  int sy, fy;
  src_pos_scaled(y - y0, hgt, 224, &sy, &fy);
  const uint16_t *la = fb + sy * 256;
  const uint16_t *lb = fb + (sy < 223 ? sy + 1 : sy) * 256;
  static uint8_t rgb[256][3];
  memset(rgb, 0, sizeof rgb);
  // Bilinear sample only the active width: at 50% this touches a
  // quarter of the pixels the 100% path blends/quantises.
  ensure_xmap(scale_pct, w);
  if (scale_pct >= 80) {
    // 90/80%: bilinear cost ate the area saving (90% measured slower
    // than 100% on host). Nearest-x + vertical blend costs the same
    // per pixel as the 100% path, so CPU scales with area; at 70/50%
    // bilinear still wins big and keeps thin detail.
    for (int i = 0; i < w; i++) {
      int sx = xmap_sx[i] + (xmap_fx[i] >= 128 && xmap_sx[i] < 255);
      int r0, g0, b0, r1, g1, b1;
      rgb565(la[sx], &r0, &g0, &b0);
      int x = x0 + i;
      if (fy) {
        rgb565(lb[sx], &r1, &g1, &b1);
        rgb[x][0] = (uint8_t)((r0 * (256 - fy) + r1 * fy) >> 8);
        rgb[x][1] = (uint8_t)((g0 * (256 - fy) + g1 * fy) >> 8);
        rgb[x][2] = (uint8_t)((b0 * (256 - fy) + b1 * fy) >> 8);
      } else {
        rgb[x][0] = (uint8_t)r0;
        rgb[x][1] = (uint8_t)g0;
        rgb[x][2] = (uint8_t)b0;
      }
    }
  } else for (int i = 0; i < w; i++) {
    int sx = xmap_sx[i], fx = xmap_fx[i];
    int sx1 = sx < 255 ? sx + 1 : sx;
    uint16_t p0 = la[sx], p1 = la[sx1], p2 = lb[sx], p3 = lb[sx1];
    int w0 = (256 - fx) * (256 - fy), w1 = fx * (256 - fy);
    int w2 = (256 - fx) * fy, w3 = fx * fy;
    int x = x0 + i;
    rgb[x][0] = (uint8_t)((((p0 >> 11) & 31) * w0 + ((p1 >> 11) & 31) * w1 +
                           ((p2 >> 11) & 31) * w2 + ((p3 >> 11) & 31) * w3) >>
                          13); // 5-bit weighted sum -> 8-bit
    rgb[x][1] = (uint8_t)((((p0 >> 5) & 63) * w0 + ((p1 >> 5) & 63) * w1 +
                           ((p2 >> 5) & 63) * w2 + ((p3 >> 5) & 63) * w3) >>
                          14); // 6-bit -> 8-bit
    rgb[x][2] = (uint8_t)(((p0 & 31) * w0 + (p1 & 31) * w1 +
                           (p2 & 31) * w2 + (p3 & 31) * w3) >>
                          13);
  }
  int tx_lo = x0 / 8, tx_hi = (x0 + w + 7) / 8;
  // Partial edge segments get no hysteresis: a retained pair could
  // paint the black border pixels a non-black colour.
  int mid_lo = tx_lo, mid_hi = tx_hi;
  if (x0 % 8) {
    quantise_segments(rgb, tx_lo, tx_lo + 1, row, NULL);
    mid_lo++;
  }
  if ((x0 + w) % 8 && tx_hi - 1 >= mid_lo) {
    quantise_segments(rgb, tx_hi - 1, tx_hi, row, NULL);
    mid_hi--;
  }
  if (mid_hi > mid_lo) quantise_segments(rgb, mid_lo, mid_hi, row, prev);
}

void snespic_row(const uint16_t *fb, int y, uint8_t row[256]) {
  snespic_row_prev(fb, y, row, NULL);
}
