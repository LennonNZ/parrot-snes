// snesaudio.c -- see snesaudio.h.
//
// The YARG chain, streaming: Kaiser-windowed sinc resampler (96 taps,
// 16x oversampled kernel, fc = 0.455 * min(in,out) -- conv_emit in
// parrot-yarg), then YARG's TV voicing live: 70 Hz high-pass, +4 dB
// high shelf at 2.5 kHz, slow AGC (quiet passages lifted up to 4x),
// RMS compressor (threshold 0.14, ratio 3, makeup 3.8) and the
// 2 ms look-ahead limiter (peaks to 0.70, then full DAC swing).
// What this replaces: linear interpolation + a one-pole lowpass
// whose alpha gave ~500 Hz cutoff (not the claimed 4.5 kHz), which
// is why v0.2.1 sounded muffled and quiet (peak -11 dB, 89% of
// energy below 500 Hz on the SF2 capture).
#include "snesaudio.h"
#include <math.h>
#include <string.h>

#if defined(__arm__) || defined(__ARM_ARCH)
#define HOT __attribute__((section(".time_critical.snesaudio")))
#else
#define HOT
#endif

#define RING_CAP 8192 // ~0.76 s of DAC samples, SRAM
static uint8_t ring[RING_CAP];
static int ring_head, ring_tail; // head = write, tail = read
static uint32_t underruns;
static int peak;
static int last_level = SNESDAC_REST;

static void ring_put(uint8_t v) {
  int next = (ring_head + 1) & (RING_CAP - 1);
  if (next == ring_tail) return; // full: drop (core running too fast)
  ring[ring_head] = v;
  ring_head = next;
  int d = v - SNESDAC_REST;
  if (d < 0) d = -d;
  if (d > peak) peak = d;
}

HOT uint8_t snesaudio_next(void) {
  if (ring_tail == ring_head) {
    underruns++;
    // Faded idle gate: decay toward rest, never park at a level.
    if (last_level > SNESDAC_REST) last_level--;
    else if (last_level < SNESDAC_REST) last_level++;
    return (uint8_t)last_level;
  }
  last_level = ring[ring_tail];
  ring_tail = (ring_tail + 1) & (RING_CAP - 1);
  return (uint8_t)last_level;
}
int snesaudio_ring_level(void) {
  int n = ring_head - ring_tail;
  return n < 0 ? n + RING_CAP : n;
}
uint32_t snesaudio_underruns(void) { return underruns; }
int snesaudio_peak(void) { return peak; }
void snesaudio_flush(void) { ring_head = ring_tail = 0; }

// ---- Kaiser sinc resampler (YARG conv_emit, verbatim maths) ----
#define FIR_TAPS 96
#define FIR_OS 16
static int16_t fir[FIR_TAPS / 2 * FIR_OS + 2];
static float fir_in[2 * FIR_TAPS]; // last FIR_TAPS samples, twice
static int fir_rate;
static uint32_t in_n, out_i, out_f;

static float bessel_i0(float x) {
  float sum = 1, term = 1;
  for (int k = 1; k < 30; k++) { term *= x / (2 * k) * (x / (2 * k)); sum += term; }
  return sum;
}
static void fir_make(int rate_in) {
  fir_rate = rate_in;
  float low = rate_in < SNESDAC_RATE ? rate_in : SNESDAC_RATE;
  float fc = 0.455f * low / rate_in;
  const float beta = 5.0f, i0b = bessel_i0(beta);
  for (int k = 0; k <= FIR_TAPS / 2 * FIR_OS + 1; k++) {
    float t = (float)k / FIR_OS, u = t / (FIR_TAPS / 2);
    float w = 6.2831853f * fc * t, h = 0;
    if (u < 1) h = (k ? sinf(w) / w : 1.0f) * bessel_i0(beta * sqrtf(1 - u * u)) / i0b;
    fir[k] = (int16_t)lrintf(h * 32767);
  }
}

// ---- YARG TV voicing, live ----
typedef struct { float b0, b1, b2, a1, a2, x1, x2, y1, y2; } biquad_t;
static HOT float biquad(biquad_t *q, float x) {
  float y = q->b0 * x + q->b1 * q->x1 + q->b2 * q->x2 - q->a1 * q->y1 - q->a2 * q->y2;
  q->x2 = q->x1; q->x1 = x; q->y2 = q->y1; q->y1 = y;
  return y;
}
static biquad_t hp, hs;
static float agc_gain, agc_target, agc_ss;
static int agc_n;
static float comp_env, comp_gain;
static int comp_tick;
#define LA 21 // limiter look-ahead, 2 ms
static float ahead[LA + 1], need[LA + 1], lim_gain;
static uint32_t out_count;
static int lim_busy;

static void voicing_init(void) {
  // 70 Hz high-pass (YARG biquad_highpass)
  float w = 6.2831853f * 70.0f / SNESDAC_RATE, c = cosf(w);
  float al = sinf(w) / 1.4142f, a0 = 1 + al;
  hp = (biquad_t){(1 + c) / 2 / a0, -(1 + c) / a0, (1 + c) / 2 / a0,
                  -2 * c / a0, (1 - al) / a0, 0, 0, 0, 0};
  // +4 dB high shelf at 2.5 kHz (YARG biquad_highshelf)
  float a = powf(10, 4.0f / 40);
  w = 6.2831853f * 2500.0f / SNESDAC_RATE; c = cosf(w);
  float k = 2 * sqrtf(a) * sinf(w) / 1.4f, a0s = (a + 1) - (a - 1) * c + k;
  hs = (biquad_t){a * ((a + 1) + (a - 1) * c + k) / a0s,
                  -2 * a * ((a - 1) + (a + 1) * c) / a0s,
                  a * ((a + 1) + (a - 1) * c - k) / a0s,
                  2 * ((a - 1) - (a + 1) * c) / a0s,
                  ((a + 1) - (a - 1) * c - k) / a0s, 0, 0, 0, 0};
  agc_gain = agc_target = 1; agc_ss = 0; agc_n = 0;
  comp_env = 0; comp_gain = 3.8f; comp_tick = 0;
  memset(ahead, 0, sizeof ahead);
  for (int i = 0; i <= LA; i++) need[i] = 1;
  lim_gain = 1; lim_busy = 0; out_count = 0;
}

HOT static void voice(float y) {
  y = biquad(&hp, y);
  y = biquad(&hs, y);
  // Slow AGC: RMS over a quarter second, target as YARG's offline
  // pass (lift toward 0.085 RMS, exponent 0.7, cap 4x), gain slewed
  // per sample (fast down, slow up) so it cannot pump per-note.
  agc_ss += y * y;
  if (++agc_n >= SNESDAC_RATE / 4) {
    float rms = sqrtf(agc_ss / agc_n);
    agc_target = 1;
    if (rms > 0.0012f) {
      float g = powf(0.085f / rms, 0.7f);
      agc_target = g < 1 ? 1 : g > 4 ? 4 : g;
    }
    agc_ss = 0; agc_n = 0;
  }
  float slew = agc_target < agc_gain ? 1.0f / (0.05f * SNESDAC_RATE)
                                     : 1.0f / (0.5f * SNESDAC_RATE);
  agc_gain += (agc_target - agc_gain) * slew;
  y *= agc_gain;
  // RMS compressor (YARG: atk 5 ms, rel 150 ms, thr 0.14, ratio 3,
  // makeup 3.8), gain refreshed every 8 samples.
  float e = y * y;
  float atk = 1.0f - expf(-1.0f / (SNESDAC_RATE * 0.005f));
  float rel = 1.0f - expf(-1.0f / (SNESDAC_RATE * 0.150f));
  comp_env += (e > comp_env ? atk : rel) * (e - comp_env);
  if (!(comp_tick++ & 7)) {
    float over = sqrtf(comp_env) / 0.14f;
    comp_gain = 3.8f * (over > 1 ? powf(over, 1.0f / 3 - 1) : 1);
  }
  y *= comp_gain;
  // Look-ahead limiter (YARG): peaks to 0.70, then full swing.
  uint32_t at = out_count % (LA + 1);
  float ay = y < 0 ? -y : y;
  ahead[at] = y;
  need[at] = ay > 0.70f ? 0.70f / ay : 1;
  if (need[at] < 1) lim_busy = LA + 1;
  float target = 1;
  if (lim_busy) {
    lim_busy--;
    for (int d = 0; d <= LA; d++) {
      float n = need[(at + 1 + d) % (LA + 1)];
      if (n < 1) { n += (1 - n) * d / LA; if (n < target) target = n; }
    }
  }
  float lrel = 1.0f - expf(-1.0f / (SNESDAC_RATE * 0.050f));
  if (target < lim_gain) lim_gain = target;
  else { lim_gain += (1 - lim_gain) * lrel; if (lim_gain > target) lim_gain = target; }
  if (out_count++ < LA) return;
  // 0.92 ceiling: near-full swing without parking on the DAC rails.
  float o = ahead[(at + 1) % (LA + 1)] * lim_gain * (0.92f / 0.70f);
  int lv = (int)lrintf(127.5f + 127.5f * o);
  ring_put((uint8_t)(lv < 0 ? 0 : lv > 255 ? 255 : lv));
}

HOT static void emit(float mono, int rate_in) {
  uint32_t at = in_n++ % FIR_TAPS;
  fir_in[at] = fir_in[at + FIR_TAPS] = mono;
  while (in_n >= out_i + FIR_TAPS / 2 + 1) {
    const float *x = fir_in + (in_n % FIR_TAPS);
    float pos = (float)out_f * FIR_OS / SNESDAC_RATE;
    int i = (int)pos; float f = pos - i;
    float a = 0, b = 0;
    const float *q = x + FIR_TAPS / 2 - 1; const int16_t *h = fir + i;
    for (int k = 0; k < FIR_TAPS / 2; k++, q--, h += FIR_OS) { a += *q * h[0]; b += *q * h[1]; }
    float sum = a + (b - a) * f;
    a = b = 0; q = x + FIR_TAPS / 2; h = fir + FIR_OS - i - 1;
    for (int k = 0; k < FIR_TAPS / 2; k++, q++, h += FIR_OS) { a += *q * h[1]; b += *q * h[0]; }
    sum += a + (b - a) * f;
    float low = rate_in < SNESDAC_RATE ? rate_in : SNESDAC_RATE;
    voice(sum * (2 * 0.455f / 32767.0f) * low / rate_in);
    out_f += rate_in;
    out_i += out_f / SNESDAC_RATE; out_f %= SNESDAC_RATE;
  }
}

void snesaudio_init(void) {
  ring_head = ring_tail = 0;
  underruns = 0;
  peak = 0;
  last_level = SNESDAC_REST;
  fir_rate = 0; in_n = out_i = out_f = 0;
  memset(fir_in, 0, sizeof fir_in);
  voicing_init();
}

HOT void snesaudio_push(const int16_t *stereo, int frames, int in_rate) {
  if (frames <= 0 || in_rate <= 0) return;
  if (fir_rate != in_rate) {
    fir_make(in_rate);
    in_n = out_i = out_f = 0;
    memset(fir_in, 0, sizeof fir_in);
  }
  for (int i = 0; i < frames; i++)
    emit((stereo[i * 2] + stereo[i * 2 + 1]) * (0.5f / 32768.0f), in_rate);
}
