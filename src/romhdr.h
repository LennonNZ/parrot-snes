// romhdr.h -- SNES internal header parsing (frontend only, no core).
// Plain C, host-testable. The header sits at 0x7FC0 (LoROM) or 0xFFC0
// (HiROM) in the ROM image after any 512-byte copier header is stripped.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef struct {
  bool valid;            // a plausible header was found
  bool hirom;            // false = LoROM
  bool exhirom;          // map mode 0x25/0x35 (unsupported by frontend cap)
  char title[22];        // 21 chars, NUL-terminated, trailing spaces kept
  uint8_t map_mode;      // raw byte at +0x15 (0x20 LoROM, 0x21 HiROM, +0x10 fast)
  uint8_t cart_type;     // +0x16: 0 ROM, 1 ROM+RAM, 2 ROM+RAM+battery, 3+ coprocessor
  uint8_t rom_size_code; // +0x17: ROM bytes = 1024 << code (approx, header claim)
  uint8_t sram_size_code;// +0x18: SRAM bytes = code ? 1024 << code : 0
  uint8_t country;       // +0x19: 0 JP, 1 US, 2.. PAL regions
  uint8_t licensee;      // +0x1A
  uint8_t version;       // +0x1B
  uint16_t checksum;     // +0x1E
  uint16_t complement;   // +0x1C (checksum ^ 0xFFFF when sane)
  uint32_t rom_bytes;    // actual image length handed in
  uint32_t sram_bytes;   // decoded from sram_size_code, capped at 128K
  bool checksum_pair_ok; // complement == checksum ^ 0xFFFF
} snes_rom_info_t;

// Score one candidate header location; higher is more plausible.
static inline int snes_hdr_score(const uint8_t *rom, uint32_t len, uint32_t off,
                                 bool hirom) {
  if (len < off + 0x40) return -1000;
  const uint8_t *h = rom + off;
  int score = 0;
  // Title: mostly printable ASCII / spaces.
  for (int i = 0; i < 21; i++) {
    uint8_t c = h[i];
    if (c >= 32 && c < 127) score += 1;
    else score -= 4;
  }
  uint8_t map = h[0x15] & 0x2F; // mask fast/slow + speed bits we don't judge
  if (!hirom && (h[0x15] == 0x20 || h[0x15] == 0x30)) score += 12;
  if (hirom && (h[0x15] == 0x21 || h[0x15] == 0x31)) score += 12;
  if (hirom && (h[0x15] == 0x25 || h[0x15] == 0x35)) score += 10;
  (void)map;
  if (h[0x17] >= 8 && h[0x17] <= 13) score += 4;   // 256K..8M claim
  if (h[0x18] <= 7) score += 2;                    // SRAM code sane
  uint16_t comp = (uint16_t)(h[0x1C] | h[0x1D] << 8);
  uint16_t sum = (uint16_t)(h[0x1E] | h[0x1F] << 8);
  if ((uint16_t)(comp ^ sum) == 0xFFFF) score += 8;
  // Reset vector (emulation mode, at header +0x3C) should point into ROM.
  uint16_t reset = (uint16_t)(h[0x3C] | h[0x3D] << 8);
  if (reset >= 0x8000) score += 4;
  return score;
}

// Parse rom[0..len) (copier header already stripped). Returns info.valid.
static inline bool snes_parse_header(const uint8_t *rom, uint32_t len,
                                     snes_rom_info_t *info) {
  memset(info, 0, sizeof *info);
  info->rom_bytes = len;
  int lo = snes_hdr_score(rom, len, 0x7FC0, false);
  int hi = snes_hdr_score(rom, len, 0xFFC0, true);
  bool hirom = hi > lo;
  int best = hirom ? hi : lo;
  if (best < 20) return false;
  const uint8_t *h = rom + (hirom ? 0xFFC0 : 0x7FC0);
  info->valid = true;
  info->hirom = hirom;
  info->exhirom = (h[0x15] == 0x25 || h[0x15] == 0x35);
  memcpy(info->title, h, 21);
  info->title[21] = 0;
  for (int i = 20; i >= 0 && info->title[i] == ' '; i--) info->title[i] = 0;
  info->map_mode = h[0x15];
  info->cart_type = h[0x16];
  info->rom_size_code = h[0x17];
  info->sram_size_code = h[0x18];
  info->country = h[0x19];
  info->licensee = h[0x1A];
  info->version = h[0x1B];
  info->complement = (uint16_t)(h[0x1C] | h[0x1D] << 8);
  info->checksum = (uint16_t)(h[0x1E] | h[0x1F] << 8);
  info->checksum_pair_ok =
      (uint16_t)(info->complement ^ info->checksum) == 0xFFFF;
  info->sram_bytes =
      info->sram_size_code ? (1024u << info->sram_size_code) : 0;
  if (info->sram_bytes > 128u * 1024) info->sram_bytes = 128u * 1024;
  // Battery only when cart type says so (2,5,6,9,10...): if no battery,
  // SRAM is work RAM on the cart and need not be saved to card.
  if (!(info->cart_type == 2 || info->cart_type == 5 || info->cart_type == 6 ||
        info->cart_type >= 9))
    info->sram_bytes = info->sram_bytes; // keep size; frontend checks type
  return true;
}

static inline bool snes_has_battery(const snes_rom_info_t *i) {
  return i->sram_bytes && (i->cart_type == 2 || i->cart_type == 5 ||
                           i->cart_type == 6 || i->cart_type >= 9);
}
static inline const char *snes_map_name(const snes_rom_info_t *i) {
  if (!i->valid) return "unknown";
  if (i->exhirom) return "ExHiROM";
  return i->hirom ? "HiROM" : "LoROM";
}
static inline const char *snes_country_name(uint8_t c) {
  switch (c) {
  case 0: return "JP NTSC";
  case 1: return "US NTSC";
  case 2: return "EU PAL";
  case 3: return "SE PAL";
  case 4: return "FI PAL";
  case 5: return "DK PAL";
  case 6: return "FR PAL";
  case 7: return "NL PAL";
  case 8: return "ES PAL";
  case 9: return "DE PAL";
  case 10: return "IT PAL";
  case 11: return "HK";
  case 12: return "ID";
  case 13: return "KR";
  default: return "?";
  }
}
