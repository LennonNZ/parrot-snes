// snespic.h -- 256x224 RGB565 -> Coleco 256x192 colour rows.
// Vertical scale 224->192 with linear blend of the two nearest source
// lines (every source line contributes; cropping 16 top/bottom would
// eat SF2's health bars, crop-bottom-heavy would eat the floor HUD).
// Per 8x1 segment: error-optimal-ish pair choice -- candidates are the
// distinct nearest-Coleco colours present in the segment (via an
// RGB444 LUT), every pair is scored by summed squared RGB error, each
// pixel takes the nearer of the winning pair. The resulting row has
// <=2 colours per segment, so frame.h's frame_encode_row recovers the
// pair exactly. No dither/saturation tricks (measured worse in the
// YouTube plugin: more MSE and more VRAM churn).
// Plain C, host-testable (test/host_test.c).
#pragma once
#include <stdint.h>

void snespic_init(void); // build RGB444 -> Coleco colour LUT (4K SRAM)
// Quantise output row y (0..191) of fb (256x224 RGB565, pitch 256)
// into row[256] of Coleco colour numbers 1..15.
void snespic_row(const uint16_t *fb, int y, uint8_t row[256]);
// As above, with previous segment colour pairs (32 bytes, high/low
// nibbles, 0 = black) for temporal hysteresis: a previous pair whose
// error is within 12% of optimal is kept, cutting colour-table churn
// (tearing/diff lag) during motion. prev may be NULL.
void snespic_row_prev(const uint16_t *fb, int y, uint8_t row[256],
                      const uint8_t prev[32]);
// Centred picture geometry for scale_pct (any integer 10..100). The
// scaled row functions only sample/quantise the active rectangle;
// outside it is black. That is the point: fewer active pixels means
// less quantiser CPU and fewer VRAM diff bytes, not a full-size
// picture with borders painted over it afterwards.
void snespic_scale_geometry(int scale_pct, int *x0, int *y0, int *w,
                            int *h);
void snespic_row_prev_scaled(const uint16_t *fb, int y, int scale_pct,
                             uint8_t row[256], const uint8_t prev[32]);
uint32_t snespic_row_hash_scaled(const uint16_t *fb, int y,
                                 int scale_pct);
// Cheap hash of the source lines feeding output row y, for dirty-skip:
// if unchanged since last frame, the encoded row is unchanged too.
uint32_t snespic_row_hash(const uint16_t *fb, int y);
// Nearest Coleco colour for one RGB565 pixel (LUT path).
uint8_t snespic_nearest(uint16_t rgb565);
// F18A adaptive palette: 16 entries RGB444 (0 and 1 stay black --
// 1 is the backdrop/encode black, 2..15 are the adaptive colours).
void snespic_stock_palette(uint16_t out[16]);
void snespic_set_palette(const uint16_t pal444[16]); // rebuild LUT
// Median-cut palette for fb, index-matched to cur to limit churn.
// Returns % MSE improvement over cur on sampled pixels (<=0: keep cur).
int snespic_adaptive_palette(const uint16_t *fb, const uint16_t cur[16],
                             uint16_t out[16]);
