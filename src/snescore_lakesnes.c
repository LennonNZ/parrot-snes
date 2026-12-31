// snescore_lakesnes.c -- LakeSnes (MIT, src/vendor/lakesnes) behind
// the frontend API in snescore.h. Craig approved building/running the
// cloned LakeSnes code 2027-01-01. Surgeries vs upstream: PPU writes
// RGB565 straight into the frontend framebuffer (no 956 KiB
// pixelBuffer), cart borrows the PSRAM ROM + frontend SRAM buffer
// (no ROM copy, no malloc expansion), snes_other.c not linked
// (adapter does load/buttons/samples itself). No ROM bundled.
#include "snescore.h"
#include <stdlib.h>
#include <string.h>
#include "vendor/lakesnes/snes.h"
#include "vendor/lakesnes/cart.h"
#include "vendor/lakesnes/ppu.h"
#include "vendor/lakesnes/dsp.h"
#include "vendor/lakesnes/input.h"

static snescore_cfg_t cfg;
static Snes *snes;
static uint16_t buttons[2];
static uint32_t frame_no;
static bool loaded;

int snescore_init(const snescore_cfg_t *c) {
  cfg = *c;
  if (!snes) snes = snes_init();
  if (!snes) return -1;
  ppu_setFramebuffer(snes->ppu, cfg.framebuffer);
  return 0;
}

int snescore_load_rom(const uint8_t *rom, uint32_t len,
                      const snes_rom_info_t *info) {
  if (!snes || !rom || len < 0x8000) return -1;
  // Cart reads mask with romSize-1: expand non-power-of-two images by
  // mirroring in the frontend PSRAM ROM area (cap 4 MB; the file on
  // card is untouched). SF2 USA is exactly 2 MB, no expansion.
  uint32_t pow2 = 0x8000;
  while (pow2 < len) pow2 <<= 1;
  if (pow2 > 0x400000u) return -1;
  uint32_t cur = len;
  for (uint32_t test = 0x8000; cur != pow2; test <<= 1) {
    if (cur & test) {
      memcpy((uint8_t *)rom + cur, rom + cur - test, test);
      cur += test;
    }
  }
  int type = 1; // LoROM
  if (info && info->valid && info->exhirom) type = 3;
  else if (info && info->valid && info->hirom) type = 2;
  uint32_t ram = (info && info->valid) ? info->sram_bytes : 0;
  if (ram > 128u * 1024) ram = 128u * 1024;
  // SRAM size must be power of two for cart masking; header decode is.
  cart_load_borrow(snes->cart, type, rom, pow2, cfg.sram, ram);
  snes->palTiming = info && info->valid &&
                    ((info->country >= 2 && info->country <= 12) ||
                     info->country == 17);
  loaded = true;
  cart_ram_dirty = false;
  snescore_reset();
  return 0;
}

void snescore_reset(void) {
  if (!snes) return;
  ppu_setFramebuffer(snes->ppu, cfg.framebuffer);
  snes_reset(snes, true);
  // snes_reset -> ppu_reset clears fb; framebuffer pointer survives.
  frame_no = 0;
  buttons[0] = buttons[1] = 0;
  if (snes->input1) snes->input1->currentState = 0;
  if (snes->input2) snes->input2->currentState = 0;
}

void snescore_set_button(int player, int button, bool pressed) {
  if (player < 0 || player > 1 || button < 0 || button >= SNES_BTN_COUNT)
    return;
  if (pressed) buttons[player] |= (uint16_t)SNES_BTN_MASK(button);
  else buttons[player] &= (uint16_t)~SNES_BTN_MASK(button);
  if (snes) {
    Input *in = player ? snes->input2 : snes->input1;
    if (in) in->currentState = buttons[player];
  }
}
void snescore_set_buttons(int player, uint16_t mask) {
  if (player < 0 || player > 1) return;
  buttons[player] = mask;
  if (snes) {
    Input *in = player ? snes->input2 : snes->input1;
    if (in) in->currentState = mask;
  }
}
uint16_t snescore_buttons(int player) {
  return (player >= 0 && player <= 1) ? buttons[player] : 0;
}
bool snescore_sram_dirty(void) { return cart_ram_dirty; }
void snescore_sram_clean(void) { cart_ram_dirty = false; }
const char *snescore_name(void) { return "LakeSnes"; }
bool snescore_is_stub(void) { return false; }
uint32_t snescore_frame_count(void) { return frame_no; }

void snescore_run_frame(void) {
  if (!snes || !loaded) return;
  // Picture publishes at 30 fps (704 B/list diff ceiling), so render
  // PPU pixels every second frame; logic/audio run every frame.
  ppu_setFramebuffer(snes->ppu, (frame_no & 1) ? NULL : cfg.framebuffer);
  snes_runFrame(snes);
  frame_no++;
  static int16_t samples[SNESCORE_AUDIO_FRAMES * 2];
  dsp_getSamples(snes->apu->dsp, samples, SNESCORE_AUDIO_FRAMES);
  if (cfg.audio) cfg.audio(cfg.ctx, samples, SNESCORE_AUDIO_FRAMES);
}
