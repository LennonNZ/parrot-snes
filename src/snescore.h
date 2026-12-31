// snescore.h -- the integration API between the Parrot Cart SNES
// frontend (src/main.c: menu, SD, picture quantise, DAC audio, input)
// and an SNES core. v0.1.0 ships src/snescore_stub.c, an animated test
// pattern + tone loop that proves the pipeline end to end. A real core
// (LakeSnes, pending Craig's approval to build/run cloned code -- see
// README/RELEASE_NOTES) drops in behind this same header: replace the
// stub .c in CMakeLists, keep main.c untouched if possible.
//
// Memory ownership (frontend allocates, core borrows; see main.c PSRAM
// map): ROM is a PSRAM pointer, loaded once, NO copy by the core.
// WRAM 128K, VRAM 64K, SRAM (battery) up to 128K are PSRAM buffers the
// frontend hands over at init so the core never mallocs big state and
// never duplicates the ROM (the two LakeSnes surgeries that matter:
// its PPU pixelBuffer and its cart ROM copy must both go).
//
// Video: core renders 256x224 RGB565 into cfg.framebuffer (PSRAM,
// pitch 256) during run_frame(), OR calls cfg.video_line per scanline
// if it renders line by line (preferred for a real PPU: no 112K
// round-trip, frontend can quantise rows as they land in a later
// version). v0.1 frontend quantises the framebuffer after run_frame,
// vertically scaling 224 -> 192 (all lines contribute; SF2 health
// bars at the top survive). 512-wide hi-res/interlace is out of scope.
//
// Audio: core calls cfg.audio with interleaved stereo int16 at
// SNESCORE_AUDIO_RATE. NTSC: 534 stereo frames per emulated frame
// (32040 Hz). Frontend downmixes, resamples to the 10,749 Hz DAC
// sample stream, limits, and never lets picture work starve it.
//
// Input: frontend calls set_button / set_buttons before run_frame.
// Button indices match the LakeSnes snes_setButton surface.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "romhdr.h"

#define SNESCORE_WIDTH 256
#define SNESCORE_HEIGHT 224
#define SNESCORE_AUDIO_RATE 32040   // 534 * 60 NTSC (approx; DSP is 32000)
#define SNESCORE_AUDIO_FRAMES 534   // stereo frames per NTSC frame

enum {
  SNES_BTN_B = 0, SNES_BTN_Y, SNES_BTN_SELECT, SNES_BTN_START,
  SNES_BTN_UP, SNES_BTN_DOWN, SNES_BTN_LEFT, SNES_BTN_RIGHT,
  SNES_BTN_A, SNES_BTN_X, SNES_BTN_L, SNES_BTN_R, SNES_BTN_COUNT
};
#define SNES_BTN_MASK(b) (1u << (b))

typedef struct {
  // Borrowed PSRAM buffers (frontend-owned, fixed offsets in main.c).
  uint8_t *wram;        // 128K
  uint8_t *vram;        // 64K
  uint8_t *sram;        // 128K cap; only info.sram_bytes used
  uint16_t *framebuffer; // 256x224 RGB565, pitch SNESCORE_WIDTH
  // Called from run_frame with stereo int16 (frames = sample pairs).
  void (*audio)(void *ctx, const int16_t *stereo, int frames);
  // Optional per-scanline video (256 RGB565 pixels). NULL in v0.1:
  // core must fill framebuffer instead. A real PPU port should use
  // this and stop writing a full framebuffer.
  void (*video_line)(void *ctx, int y, const uint16_t *line565);
  void *ctx;
} snescore_cfg_t;

// Once at startup. Returns 0 on success.
int snescore_init(const snescore_cfg_t *cfg);
// Borrow rom[0..len) in PSRAM (copier header already stripped).
// info is the frontend's parsed header; core may re-derive its own
// mapping from rom+len but must not copy the image. 0 = ok.
int snescore_load_rom(const uint8_t *rom, uint32_t len,
                      const snes_rom_info_t *info);
void snescore_reset(void);
// Run one NTSC frame: fill framebuffer (or video_line calls), emit
// ~534 stereo audio frames via cfg.audio, sample buttons as last set.
void snescore_run_frame(void);
void snescore_set_button(int player, int button, bool pressed);
void snescore_set_buttons(int player, uint16_t mask); // SNES_BTN_MASK bits
uint16_t snescore_buttons(int player);
// Battery save: frontend loads .sav into cfg.sram before load_rom and
// writes it back on exit when snescore_sram_dirty(). Stub: never dirty
// unless a button combo writes it (see stub). Real core: set dirty on
// SRAM writes, or frontend saves unconditionally when sram_bytes > 0.
bool snescore_sram_dirty(void);
void snescore_sram_clean(void);
const char *snescore_name(void);     // e.g. "STUB (no core yet)"
bool snescore_is_stub(void);
uint32_t snescore_frame_count(void);
