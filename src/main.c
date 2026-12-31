// Parrot SNES -- frontend v0.2.5 (LakeSnes core).
//
// Menu + SD loader + picture/audio/input pipeline for an SNES core
// behind src/snescore.h. Core: LakeSnes (MIT, src/vendor/lakesnes,
// Craig approved building/running the cloned code 2027-01-01) via
// src/snescore_lakesnes.c. No ROM is bundled; .sfc/.smc/.zip in /SNES.
//
// Grafted from parrot-youtube v0.7.0 (newest copy of the YARG lineage):
// custom kernel (src/kernel.asm -> sneskernel.h: gbkernel + SGM AY +
// sample-stream command 4 in the active part + F18A/SGM probes),
// frame.h diff, pcm_table.h DAC levels, band-ordered pcm_picture
// slots (176+4, 10,749 Hz), blank_guard resync. See THIRD-PARTY.md.
// CLOCK 200 + XIP: a real 65816+PPU+SPC700/DSP core will not fit SRAM
// beside the frame tables, so code runs from flash and hot functions
// are pinned to SRAM sections (.time_critical.*); main() calls
// cvxip_fast() first. BACK_TO_BACK without CONTROLLER2: controller 2
// costs 179 Z80 T at list start and would shift the sample stream;
// player 2 is a second USB pad instead.
//
// Controls (play): Coleco stick = d-pad, left fire = B, right fire =
// A, keypad 1=Y 2=X 3=scale+10 6/9=scale-1/+1 4=L 5=R 7=Select
// 8=Start 0=reset #=overlay
// *=back to menu. USB pad: d-pad/stick, South=B East=A West=Y
// North=X L/R, Plus=Start Minus=Select (pad 2 = player 2). USB
// keyboard: arrows, Z=B X=A A=Y S=X Q=L W=R Enter=Start Shift=Select
// Esc=menu. Menu: stick up/down + fire (or Enter/South).
// RESET / both fires + * held: back to the cart menu (kernel).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>
#include "pico/stdlib.h"
#include "cvframes.h"
#include "cvdiag.h"
#include "cvinput.h"
#include "cvsd.h"
#include "cvusb.h"
#include "cvpsram.h"
#include "cvxip.h"
#include "swzip.h"
#include "sneskernel.h"
#include "handoff.h"
#include "frame.h"
#include "pcm_table.h"
#include "snescore.h"
#include "snespic.h"
#include "snesaudio.h"

#define HOME_DIR "/SNES"
#define PCM_SLOTS 176
#define PCM_SAMPLES (PCM_SLOTS + 4)
#define PCM_RATE 10749

// ---- PSRAM map (8 MB, fixed offsets, caps documented) ----
// 0x000000 ROM image (copier header stripped)      cap 4 MB
// 0x400000 zip staging (whole .zip, swzip)         cap 2 MB
// 0x600000 WRAM 128K | 0x620000 VRAM 64K | 0x630000 SRAM save 128K
// 0x650000 framebuffer 256x224 RGB565 (112K) -> 0x66C000
// 0x670000 core scratch / audio staging            to 0x800000
// SRAM: frame_want/shown 12K, quantiser LUT 4K, DAC ring 8K, menu.
#define PS_ROM_OFF 0x000000u
#define PS_ROM_CAP 0x400000u
#define PS_ZIP_OFF 0x400000u
#define PS_ZIP_CAP 0x200000u
#define PS_WRAM_OFF 0x600000u
#define PS_VRAM_OFF 0x620000u
#define PS_SRAM_OFF 0x630000u
#define PS_FB_OFF 0x650000u
#define PS_SCRATCH_OFF 0x670000u

static uint8_t list[FRAME_LIST_MAX];
static cvin_t pad;
static fs_t fs;
static bool mounted, tried, f18a, sgm, psram_ok;
static uint8_t *psram;
static char status[80] = "starting";

enum { ST_MENU, ST_INFO, ST_PLAY, ST_ERROR };
static int state = ST_MENU;
static char error_msg[80] = "";

// ---- menu entries ----
#define MAX_ENTRIES 128
typedef struct {
  char name[56];
  char path[112];
  uint32_t size;
  bool is_zip;
} entry_t;
static entry_t *entries; // PSRAM scratch (menu only; frees 22.5 KB SRAM for hot core code)
static int nentries, sel, scroll_top;

static snes_rom_info_t rom_info;
static char rom_name[64] = "";
static char rom_path[112] = "";
static uint32_t rom_len;
static bool overlay_on = false; // clean picture by default; # toggles pressed-buttons only
#ifdef SNES_SCALE_PCT
static int scale_pct = SNES_SCALE_PCT; // test-build override, not persisted
static const bool scale_forced = true;
#else
static int scale_pct = 70; // Craig's default; /SNES/SNES.CFG overrides
static const bool scale_forced = false;
#endif
static bool scale_dirty;
static uint32_t scale_save_at_us;
static uint32_t scale_msg_until_us;
static bool scale_msg_was;
static int pic_tx0, pic_tx1 = 31, pic_ty0, pic_ty1 = 23;
static int full_diff_lists; // >0: diff whole screen (scale transition)
static uint32_t row_hash[192];
static uint16_t kb_mask; // keyboard SNES buttons held
static int fps_show;
static uint32_t fps_count, fps_window_start;

// ---- picture helpers (Coleco colour rows -> frame_want) ----
static uint8_t crow[256];
static void clear_screen(uint8_t bg) {
  memset(crow, bg, 256);
  for (int y = 0; y < 192; y++) frame_encode_row(y, crow);
}
static void text_at(int x, int y, const char *s, uint8_t fg, uint8_t bg) {
  if (y < 0 || y > 184) return;
  for (int r = 0; r < 8; r++) {
    memset(crow, bg, 256);
    frame_stamp(crow, x, r, s, fg);
    frame_encode_row(y + r, crow);
  }
}
// Stamp text over an already-quantised row band with black backing.
static void overlay_text(int y, const char *s) {
  int w = (int)strlen(s) * 6 + 4;
  for (int r = 0; r < 8 && y + r < 192; r++) {
    snespic_row_prev_scaled((const uint16_t *)(psram + PS_FB_OFF), y + r,
                                scale_pct, crow, NULL);
    memset(crow, FC_BLACK, w < 256 ? w : 256);
    frame_stamp(crow, 2, r, s, FC_WHITE);
    frame_encode_row(y + r, crow);
  }
}

static int clamp_scale(int pct) {
  return pct < 10 ? 10 : pct > 100 ? 100 : pct;
}
static void set_scale(int pct) {
  scale_pct = clamp_scale(pct);
  pct = scale_pct;
  int x0, y0, w, h;
  snespic_scale_geometry(pct, &x0, &y0, &w, &h);
  pic_tx0 = x0 / 8; pic_tx1 = (x0 + w - 1) / 8;
  pic_ty0 = y0 / 8; pic_ty1 = (y0 + h - 1) / 8;
  memset(row_hash, 0, sizeof row_hash); // requantise at new geometry
  full_diff_lists = 90; // borders/menu remnants converge, then active-only
}
static void adjust_scale(int delta, bool wrap_ten) {
  int pct = scale_pct + delta;
  if (wrap_ten) {
    if (pct > 100) pct = 10;
    if (pct < 10) pct = 100;
  }
  pct = clamp_scale(pct);
  if (pct == scale_pct) return;
  set_scale(pct);
  scale_msg_until_us = time_us_32() + 1000000;
  if (!scale_forced) {
    scale_dirty = true;
    scale_save_at_us = time_us_32() + 500000; // debounce rapid 6/9 presses
  }
}

// ---- PCM sample-stream lists (YARG/YouTube kernel, grafted) ----
// F18A adaptive palette (stock chip: never queued, kernel skips it)
static uint16_t f18a_pal[16];
static bool f18a_pal_ready, pal_pending;
static uint8_t pal_bytes[32];
static void pal_queue(const uint16_t pal444[16]) {
  for (int i = 0; i < 16; i++) {
    pal_bytes[2 * i] = (uint8_t)(pal444[i] >> 8 & 15);
    pal_bytes[2 * i + 1] = (uint8_t)(pal444[i] & 0xFF);
  }
  memcpy(f18a_pal, pal444, sizeof f18a_pal);
  snespic_set_palette(pal444);
  pal_pending = true;
}
static bool stream_on;
static int blank_guard;
static int stream_ramp;
static uint8_t next_sample(void) { return snesaudio_next(); }
static uint8_t *pcm_sample(uint8_t *p) {
  int lv = next_sample();
  if (stream_ramp < 8192) lv = PCM_REST + (lv - PCM_REST) * stream_ramp++ / 8192;
  const uint16_t a = pcm_table[lv];
  *p++ = (uint8_t)(0xD0 | (a & 15));
  *p++ = (uint8_t)(0xB0 | (a >> 4 & 15));
  *p++ = (uint8_t)(0x90 | a >> 8);
  return p;
}
// Coherent top-to-bottom diff: pattern+colour chunks for each tile in
// screen order, cursor continuing across lists. The old band order
// updated scattered thirds (pattern before colour), which read as
// tearing/patching during scrolling; this sweeps like a raster and
// keeps each tile's pattern and colour together.
static uint32_t pic_cursor; // 0..3071: ty,tx,table,half
static bool pic_quantising; // mid-quantise lists carry refresh, not partial frame
static bool pic_refreshing; // last pic_next slot rewrites frame_shown
static uint32_t pic_refresh;
static uint32_t pic_slot_index(uint32_t pos) {
  uint32_t ty = pos >> 7;          // 24 tile rows
  uint32_t tx = (pos >> 2) & 31;   // 32 tiles
  uint32_t table = (pos >> 1) & 1;
  uint32_t half = pos & 1;
  return table * FRAME_TABLE + (ty * 32 + tx) * 8 + half * 4;
}
// Active-rectangle ordinal -> table index. At <100% the diff scan
// itself shrinks with the picture (50% = 16x12 tiles = 768 slots to
// scan, not 3072), on top of fewer changed bytes to send.
static uint32_t pic_active_index(uint32_t ord) {
  uint32_t txw = (uint32_t)(pic_tx1 - pic_tx0 + 1);
  uint32_t tile = ord >> 2;
  uint32_t ty = (uint32_t)pic_ty0 + tile / txw;
  uint32_t tx = (uint32_t)pic_tx0 + tile % txw;
  uint32_t table = (ord >> 1) & 1, half = ord & 1;
  return table * FRAME_TABLE + (ty * 32 + tx) * 8 + half * 4;
}
__attribute__((section(".time_critical.main"))) static uint32_t pic_next(void) {
  static int pic_slot;
  static uint32_t top_cursor;
  int slot = pic_slot;
  pic_slot = pic_slot + 1 >= PCM_SLOTS ? 0 : pic_slot + 1;
  // Whole-screen scan at 100%, during a scale transition (borders
  // must clear), and while the button overlay (bottom border) is on.
  bool full = scale_pct >= 100 || full_diff_lists > 0 || overlay_on || scale_msg_was;
  uint32_t txw = (uint32_t)(pic_tx1 - pic_tx0 + 1);
  uint32_t total = full ? 3072
                        : txw * (uint32_t)(pic_ty1 - pic_ty0 + 1) * 4;
  uint32_t hud = full ? 256 : txw * 2 * 4; // top two active tile rows
  if (hud > total) hud = total;
  pic_refreshing = pic_quantising;
  if (pic_quantising) {
    if (pic_refresh >= total) pic_refresh = 0;
    uint32_t i = full ? pic_slot_index(pic_refresh)
                      : pic_active_index(pic_refresh);
    pic_refresh = pic_refresh + 1 >= total ? 0 : pic_refresh + 1;
    return i;
  }
  if (slot < 24) { // HUD priority: top two tile rows every list
    if (top_cursor >= hud) top_cursor = 0;
    for (uint32_t scanned = 0; scanned < hud; scanned++) {
      uint32_t pos = top_cursor;
      top_cursor = pos + 1 >= hud ? 0 : pos + 1;
      uint32_t i = full ? pic_slot_index(pos) : pic_active_index(pos);
      if (memcmp(frame_want + i, frame_shown + i, 4)) return i;
    }
  }
  if (pic_cursor >= total) pic_cursor = 0;
  for (uint32_t scanned = 0; scanned < total; scanned++) {
    uint32_t pos = pic_cursor;
    pic_cursor = pos + 1 >= total ? 0 : pos + 1;
    uint32_t i = full ? pic_slot_index(pos) : pic_active_index(pos);
    if (memcmp(frame_want + i, frame_shown + i, 4)) return i;
  }
  pic_refreshing = true;
  if (pic_refresh >= total) pic_refresh = 0;
  uint32_t i = full ? pic_slot_index(pic_refresh)
                    : pic_active_index(pic_refresh);
  pic_refresh = pic_refresh + 1 >= total ? 0 : pic_refresh + 1;
  return i;
}
__attribute__((section(".time_critical.main"))) static size_t build_pcm_list(uint8_t *out) {
  uint8_t *p = out;
  if (pal_pending) {              // F18A palette, blank part cmd 5
    *p++ = 5;
    memcpy(p, pal_bytes, 32); p += 32;
    pal_pending = false;
  }
  *p++ = 0;                       // blank part end
  *p++ = 4; *p++ = PCM_SLOTS;     // sample stream (active part cmd 4)
  for (int k = 0; k < PCM_SLOTS; k++) {
    p = pcm_sample(p);
    uint32_t i = pic_next();
    uint16_t address = (uint16_t)(i < FRAME_TABLE ? FRAME_PATTERN + i
                                                  : FRAME_COLOUR + i - FRAME_TABLE);
    *p++ = (uint8_t)address;
    *p++ = (uint8_t)(address >> 8 | 0x40);
    const uint8_t *src = pic_refreshing ? frame_shown : frame_want;
    memcpy(p, src + i, 4);
    memcpy(frame_shown + i, src + i, 4);
    p += 4;
  }
  p = pcm_sample(p);
  p = pcm_sample(p);
  static const uint8_t park[4][2] = {{0x81,0x00},{0xA1,0x00},{0xC1,0x00},{0xFF,0xFF}};
  static int park_turn;
  memcpy(p, park[park_turn++ & 3], 2); p += 2;
  p = pcm_sample(p);
  { // three AY writes, muted (SGM-safe, stock-safe; cmd is in-kernel)
    static const uint8_t ay[6] = {7, 0x3F, 8, 0, 9, 0};
    memcpy(p, ay, 6); p += 6;
  }
  p = pcm_sample(p);
  if (full_diff_lists > 0) full_diff_lists--;
  return (size_t)(p - out);
}
static void pcm_pump(void) {
  if (!stream_on || cvf_waiting()) return;
  size_t n = build_pcm_list(list);
  cvf_publish(list, n);
}
static size_t build_normal_list(uint8_t *out) {
  frame_out_t o = {out, 0, 480};
  if (pal_pending) {
    o.list[o.len++] = 5;
    memcpy(o.list + o.len, pal_bytes, 32); o.len += 32;
    o.cost += 1200;
    pal_pending = false;
  }
  o.list[o.len++] = 2;
  o.list[o.len++] = 10;
  memcpy(o.list + o.len, frame_psg_silence, 10);
  o.len += 10;
  o.cost += FRAME_PSG_T(10);
  if (blank_guard > 0) blank_guard--;
  else frame_diff(&o, FRAME_BLANK_LIMIT, 23);
  o.list[o.len++] = 0;
  o.cost += FRAME_END_T;
  frame_diff(&o, blank_guard > 0 ? FRAME_BLANK_LIMIT : FRAME_LIST_LIMIT, 31);
  o.list[o.len++] = 0;
  return o.len;
}
// Publish one normal list and wait for it to be taken (loading screens).
static void pump_normal(void) {
  size_t n = build_normal_list(list);
  while (!cvf_publish(list, n)) cvf_task(time_us_32());
}

// ---- SD helpers ----
static bool has_ext(const char *name, const char *ext) {
  size_t n = strlen(name), e = strlen(ext);
  return n > e && strcasecmp(name + n - e, ext) == 0;
}
static void scan_dir(const char *path, int depth) {
  if (!entries) return;
  static fs_dir_t dirs[3];
  if (depth > 2) return;
  fs_dir_t *dir = &dirs[depth];
  if (fs_dir_open_path(&fs, dir, path) != FS_OK) return;
  fs_file_t e;
  while (fs_dir_next(&fs, dir, &e) == 1) {
    char full[112];
    snprintf(full, sizeof full, "%s/%s", path, e.name);
    if (e.is_dir) {
      if (depth < 2 && e.name[0] != '.') scan_dir(full, depth + 1);
      continue;
    }
    bool zip = has_ext(e.name, ".zip");
    if (!zip && !has_ext(e.name, ".sfc") && !has_ext(e.name, ".smc"))
      continue;
    bool dup = false;
    for (int i = 0; i < nentries; i++)
      if (!strcasecmp(entries[i].path, full)) dup = true;
    if (dup || nentries >= MAX_ENTRIES) continue;
    entry_t *en = &entries[nentries++];
    snprintf(en->name, sizeof en->name, "%s", e.name);
    snprintf(en->path, sizeof en->path, "%s", full);
    en->size = (uint32_t)e.size;
    en->is_zip = zip;
  }
}
static void sort_entries(void) {
  for (int i = 0; i < nentries; i++)
    for (int j = i + 1; j < nentries; j++)
      if (strcasecmp(entries[j].name, entries[i].name) < 0) {
        entry_t t = entries[i]; entries[i] = entries[j]; entries[j] = t;
      }
}
// Read an opened file (fs_open done by caller) into dst with progress.
static bool read_into(fs_file_t *f, uint8_t *dst, uint32_t cap,
                      const char *verb, const char *name) {
  static uint8_t sec[512];
  uint32_t size = (uint32_t)f->size;
  if (size > cap) return false;
  if (fs_open(&fs, f) != FS_OK) return false;
  uint32_t done = 0, last_pct = 999;
  while (done < size) {
    uint32_t lba = fs_lba(&fs, done / 512);
    if (!lba || !cvsd_read(lba, sec)) return false;
    uint32_t n = size - done < 512 ? size - done : 512;
    memcpy(dst + done, sec, n);
    done += n;
    uint32_t pct = size ? done * 100 / size : 100;
    if (pct != last_pct && (pct % 5 == 0 || pct == 100)) {
      last_pct = pct;
      char line[64];
      clear_screen(FC_BLACK);
      text_at(8, 16, "SNES (LakeSnes)", FC_LYELLOW, FC_BLACK);
      snprintf(line, sizeof line, "%s %.30s", verb, name);
      text_at(8, 48, line, FC_WHITE, FC_BLACK);
      snprintf(line, sizeof line, "%lu%%  %lu / %lu KB",
               (unsigned long)pct, (unsigned long)(done / 1024),
               (unsigned long)(size / 1024));
      text_at(8, 64, line, FC_LGREEN, FC_BLACK);
      // progress bar
      memset(crow, FC_BLACK, 256);
      for (int x = 8; x < 8 + (int)(pct * 240 / 100); x++) crow[x] = FC_LGREEN;
      for (int r = 0; r < 6; r++) frame_encode_row(84 + r, crow);
      pump_normal();
      cvf_task(time_us_32());
    }
  }
  return true;
}
// Zip entry name from the central directory (swzip gives bytes, not
// names) -- adapted from parrot-sc3000 src/main.c zip_name().
static void zip_name(const uint8_t *z, uint32_t n, int i, char *out,
                     uint32_t max) {
  out[0] = 0;
  if (n < 22) return;
  uint32_t end = n - 22;
  while (memcmp(z + end, "PK\5\6", 4))
    if (!end--) return;
  uint32_t at = z[end + 16] | (uint32_t)z[end + 17] << 8 |
                (uint32_t)z[end + 18] << 16 | (uint32_t)z[end + 19] << 24;
  for (;; i--) {
    if (at > n || n - at < 46 || memcmp(z + at, "PK\1\2", 4)) return;
    const uint32_t name = z[at + 28] | z[at + 29] << 8;
    const uint32_t more = (z[at + 30] | z[at + 31] << 8) +
                          (z[at + 32] | z[at + 33] << 8);
    if (i == 0) {
      if (name > n - at - 46 || name >= max) return;
      memcpy(out, z + at + 46, name);
      out[name] = 0;
      return;
    }
    at += 46 + name + more;
  }
}

// Battery save beside the ROM/zip: <stem>.sav in the same folder.
static void sav_path(char *out, size_t cap) {
  snprintf(out, cap, "%s", rom_path);
  char *dot = strrchr(out, '.');
  if (dot) snprintf(dot, cap - (size_t)(dot - out), ".sav");
  else strncat(out, ".sav", cap - strlen(out) - 1);
}
static void sram_load(void) {
  if (!snes_has_battery(&rom_info)) return;
  memset(psram + PS_SRAM_OFF, 0, rom_info.sram_bytes);
  char path[112];
  sav_path(path, sizeof path);
  fs_file_t f;
  if (fs_find(&fs, path, &f) != FS_OK || f.is_dir) return;
  uint32_t want = rom_info.sram_bytes;
  if ((uint32_t)f.size < want) want = (uint32_t)f.size;
  fs_file_t g = f;
  g.size = want;
  read_into(&g, psram + PS_SRAM_OFF, want, "Loading save", path);
}
static void sram_save(void) {
  if (!snes_has_battery(&rom_info) || !snescore_sram_dirty()) return;
  char path[112], dir[112];
  sav_path(path, sizeof path);
  snprintf(dir, sizeof dir, "%s", path);
  char *slash = strrchr(dir, '/');
  const char *base = slash ? slash + 1 : path;
  if (slash) *slash = 0;
  uint16_t name16[64];
  int nn = 0;
  while (base[nn] && nn < 63) { name16[nn] = (uint8_t)base[nn]; nn++; }
  fs_file_t f;
  bool made;
  fs_set_writer(&fs, cvsd_write);
  if (fs_create(&fs, dir[0] ? dir : "/", name16, nn, rom_info.sram_bytes,
                &f, &made) != FS_OK)
    return;
  if (fs_open(&fs, &f) != FS_OK) return;
  static uint8_t sec[512];
  for (uint32_t off = 0; off < rom_info.sram_bytes; off += 512) {
    memset(sec, 0, 512);
    uint32_t n = rom_info.sram_bytes - off < 512
                     ? rom_info.sram_bytes - off : 512;
    memcpy(sec, psram + PS_SRAM_OFF + off, n);
    if (fs_write_sec(&fs, off / 512, sec) != FS_OK) return;
  }
  snescore_sram_clean();
}


// Picture scale persists as plain text in /SNES/SNES.CFG. The file is
// one 512-byte sector (the SDK writer's unit), e.g. "scale=70\n".
#define SCALE_CFG_PATH HOME_DIR "/SNES.CFG"
static bool scale_save(void) {
  if (scale_forced || !mounted) return false;
  static const uint16_t name16[] = {'S','N','E','S','.','C','F','G'};
  fs_file_t f;
  bool made;
  fs_set_writer(&fs, cvsd_write);
  if (fs_create(&fs, HOME_DIR, name16, 8, 512, &f, &made) != FS_OK)
    return false;
  if (fs_open(&fs, &f) != FS_OK) return false;
  static uint8_t sec[512];
  memset(sec, 0, sizeof sec);
  snprintf((char *)sec, sizeof sec, "scale=%d\n", scale_pct);
  if (fs_write_sec(&fs, 0, sec) != FS_OK) return false;
  scale_dirty = false;
  return true;
}
static void scale_load(void) {
  if (scale_forced) { set_scale(scale_pct); return; }
  scale_pct = 70;
  fs_file_t f;
  bool ok = false;
  if (fs_find(&fs, SCALE_CFG_PATH, &f) == FS_OK && !f.is_dir &&
      fs_open(&fs, &f) == FS_OK) {
    static uint8_t sec[513];
    uint32_t lba = fs_lba(&fs, 0);
    if (lba && cvsd_read(lba, sec)) {
      sec[512] = 0;
      const char *at = strstr((char *)sec, "scale=");
      if (at) {
        int pct = atoi(at + 6);
        if (pct >= 10 && pct <= 100) { scale_pct = pct; ok = true; }
      }
    }
  }
  set_scale(scale_pct);
  if (!ok) scale_save(); // first run / bad file: persist the 70% default
}
static void scale_save_if_due(void) {
  if (scale_dirty &&
      (int32_t)(time_us_32() - scale_save_at_us) >= 0)
    scale_save();
}

// Load entry/launched file into PSRAM ROM area; go to INFO or ERROR.
static void load_rom_file(fs_file_t *f, const char *path, const char *name) {
  snprintf(rom_path, sizeof rom_path, "%s", path);
  snprintf(rom_name, sizeof rom_name, "%s", name);
  uint8_t *rom = psram + PS_ROM_OFF;
  uint32_t size = (uint32_t)f->size;
  bool zip = has_ext(name, ".zip") || has_ext(path, ".zip");
  if (zip) {
    if (size > PS_ZIP_CAP) {
      snprintf(error_msg, sizeof error_msg, "Zip over 2 MB staging cap");
      state = ST_ERROR; return;
    }
    if (!read_into(f, psram + PS_ZIP_OFF, PS_ZIP_CAP, "Loading", name)) {
      snprintf(error_msg, sizeof error_msg, "Card read failed");
      state = ST_ERROR; return;
    }
    swzip_entry_t e;
    bool found = false;
    for (int i = 0; swzip_entry(psram + PS_ZIP_OFF, size, i, &e); i++) {
      char ename[128];
      zip_name(psram + PS_ZIP_OFF, size, i, ename, sizeof ename);
      if (!has_ext(ename, ".sfc") && !has_ext(ename, ".smc")) continue;
      if (!e.data || !e.usize || e.usize > PS_ROM_CAP) {
        snprintf(error_msg, sizeof error_msg, "ROM in zip over 4 MB cap");
        state = ST_ERROR; return;
      }
      clear_screen(FC_BLACK);
      text_at(8, 48, "Unzipping...", FC_WHITE, FC_BLACK);
      text_at(8, 64, ename, FC_LGREEN, FC_BLACK);
      pump_normal();
      if (!swzip_read(&e, rom)) {
        snprintf(error_msg, sizeof error_msg, "Zip is damaged");
        state = ST_ERROR; return;
      }
      size = e.usize;
      found = true;
      break;
    }
    if (!found) {
      snprintf(error_msg, sizeof error_msg, "No .sfc/.smc in zip");
      state = ST_ERROR; return;
    }
  } else {
    if (size > PS_ROM_CAP) {
      snprintf(error_msg, sizeof error_msg, "ROM over 4 MB cap");
      state = ST_ERROR; return;
    }
    if (!read_into(f, rom, PS_ROM_CAP, "Loading", name)) {
      snprintf(error_msg, sizeof error_msg, "Card read failed");
      state = ST_ERROR; return;
    }
  }
  if (size % 1024 == 512) { // 512-byte copier header
    memmove(rom, rom + 512, size - 512);
    size -= 512;
  }
  rom_len = size;
  snes_parse_header(rom, rom_len, &rom_info);
  sram_load();
  if (snescore_load_rom(rom, rom_len, &rom_info) != 0) {
    snprintf(error_msg, sizeof error_msg, "Core rejected ROM (too small?)");
    state = ST_ERROR; return;
  }
  char note[33];
  snprintf(note, sizeof note, "SNES: %.21s", rom_name);
  cvf_note(note);
  state = ST_INFO;
}

// ---- screens ----
static void render_menu(void) {
  char line[64];
  clear_screen(FC_BLACK);
  snprintf(line, sizeof line, "SNES  LakeSnes v0.2.5%s%s",
           f18a ? "  F18A" : "", sgm ? "  SGM" : "");
  text_at(8, 8, line, FC_LYELLOW, FC_BLACK);
  text_at(8, 24, "LakeSnes core - no ROM bundled", FC_GRAY, FC_BLACK);
  if (!mounted) {
    text_at(8, 48, tried ? "No SD card / no /SNES folder" : "Starting...",
            FC_WHITE, FC_BLACK);
  } else if (!nentries) {
    text_at(8, 48, "No .sfc .smc .zip in /SNES", FC_WHITE, FC_BLACK);
    text_at(8, 64, "Put ROMs there (none bundled)", FC_GRAY, FC_BLACK);
  } else {
    if (sel < scroll_top) scroll_top = sel;
    if (sel >= scroll_top + 11) scroll_top = sel - 10;
    for (int i = 0; i < 11 && scroll_top + i < nentries; i++) {
      int idx = scroll_top + i;
      snprintf(line, sizeof line, "%s %-30.30s %5luK",
               idx == sel ? ">" : " ", entries[idx].name,
               (unsigned long)(entries[idx].size / 1024));
      text_at(8, 40 + i * 10, line,
              idx == sel ? FC_LGREEN : FC_WHITE, FC_BLACK);
    }
  }
  snprintf(line, sizeof line, "Scale %d%%  Left/Right 6/9  3=+10", scale_pct);
  text_at(8, 156, line, FC_LYELLOW, FC_BLACK);
  snprintf(line, sizeof line, "%s", status);
  text_at(8, 168, line, FC_CYAN, FC_BLACK);
  text_at(8, 180, "Stick+fire pick  RESET menu", FC_GRAY, FC_BLACK);
}
static void render_info(void) {
  char line[64];
  clear_screen(FC_BLACK);
  text_at(8, 8, "SNES - LakeSnes", FC_LGREEN, FC_BLACK);
  snprintf(line, sizeof line, "File: %.34s", rom_name);
  text_at(8, 28, line, FC_WHITE, FC_BLACK);
  if (rom_info.valid) {
    snprintf(line, sizeof line, "Title: %s", rom_info.title);
    text_at(8, 44, line, FC_LGREEN, FC_BLACK);
    snprintf(line, sizeof line, "Map: %s%s  type %d",
             snes_map_name(&rom_info),
             rom_info.map_mode & 0x10 ? " fast" : "", rom_info.cart_type);
    text_at(8, 56, line, FC_WHITE, FC_BLACK);
    snprintf(line, sizeof line, "ROM: %lu KB  SRAM: %lu KB%s",
             (unsigned long)(rom_len / 1024),
             (unsigned long)(rom_info.sram_bytes / 1024),
             snes_has_battery(&rom_info) ? " battery" : "");
    text_at(8, 68, line, FC_WHITE, FC_BLACK);
    snprintf(line, sizeof line, "Region: %s  ver %d",
             snes_country_name(rom_info.country), rom_info.version);
    text_at(8, 80, line, FC_WHITE, FC_BLACK);
    snprintf(line, sizeof line, "Checksum %04X %s", rom_info.checksum,
             rom_info.checksum_pair_ok ? "(pair ok)" : "(pair BAD)");
    text_at(8, 92, line, rom_info.checksum_pair_ok ? FC_WHITE : FC_LRED,
            FC_BLACK);
  } else {
    text_at(8, 44, "No valid SNES header found", FC_LRED, FC_BLACK);
    snprintf(line, sizeof line, "ROM: %lu KB", (unsigned long)(rom_len / 1024));
    text_at(8, 56, line, FC_WHITE, FC_BLACK);
  }
  text_at(8, 116, "Fire: play", FC_LYELLOW, FC_BLACK);
  snprintf(line, sizeof line, "Scale %d%% Left/Right 6/9 3=+10", scale_pct);
  text_at(8, 128, line, FC_GRAY, FC_BLACK);
  text_at(8, 144, "* : back to list", FC_WHITE, FC_BLACK);
  snprintf(line, sizeof line, "%s%s", f18a ? "F18A " : "", sgm ? "SGM" : "");
  text_at(8, 168, line, FC_CYAN, FC_BLACK);
}
static void render_error(void) {
  clear_screen(FC_BLACK);
  text_at(8, 16, "SNES - problem", FC_LRED, FC_BLACK);
  text_at(8, 48, error_msg, FC_WHITE, FC_BLACK);
  text_at(8, 80, "Fire or *: back to list", FC_LYELLOW, FC_BLACK);
}

// ---- input mapping ----
static uint16_t usb_pad_mask(int n) {
  gamepad_t p;
  if (!cvusb_pad(n, &p)) return 0;
  uint16_t m = 0;
  if (p.buttons & GP_UP || p.ly > 1000) m |= SNES_BTN_MASK(SNES_BTN_UP);
  if (p.buttons & GP_DOWN || p.ly < -1000) m |= SNES_BTN_MASK(SNES_BTN_DOWN);
  if (p.buttons & GP_LEFT || p.lx < -1000) m |= SNES_BTN_MASK(SNES_BTN_LEFT);
  if (p.buttons & GP_RIGHT || p.lx > 1000) m |= SNES_BTN_MASK(SNES_BTN_RIGHT);
  if (p.buttons & GP_SOUTH) m |= SNES_BTN_MASK(SNES_BTN_B);
  if (p.buttons & GP_EAST) m |= SNES_BTN_MASK(SNES_BTN_A);
  if (p.buttons & GP_WEST) m |= SNES_BTN_MASK(SNES_BTN_Y);
  if (p.buttons & GP_NORTH) m |= SNES_BTN_MASK(SNES_BTN_X);
  if (p.buttons & GP_L || p.buttons & GP_ZL) m |= SNES_BTN_MASK(SNES_BTN_L);
  if (p.buttons & GP_R || p.buttons & GP_ZR) m |= SNES_BTN_MASK(SNES_BTN_R);
  if (p.buttons & GP_PLUS) m |= SNES_BTN_MASK(SNES_BTN_START);
  if (p.buttons & GP_MINUS) m |= SNES_BTN_MASK(SNES_BTN_SELECT);
  return m;
}
static uint16_t coleco_mask(void) {
  uint16_t m = 0;
  uint8_t h = pad.held;
  if (h & CVIN_UP) m |= SNES_BTN_MASK(SNES_BTN_UP);
  if (h & CVIN_DOWN) m |= SNES_BTN_MASK(SNES_BTN_DOWN);
  if (h & CVIN_LEFT) m |= SNES_BTN_MASK(SNES_BTN_LEFT);
  if (h & CVIN_RIGHT) m |= SNES_BTN_MASK(SNES_BTN_RIGHT);
  if (h & CVIN_FIRE_L) m |= SNES_BTN_MASK(SNES_BTN_B);
  if (h & CVIN_FIRE_R) m |= SNES_BTN_MASK(SNES_BTN_A);
  switch (pad.key) {
  case 1: m |= SNES_BTN_MASK(SNES_BTN_Y); break;
  case 2: m |= SNES_BTN_MASK(SNES_BTN_X); break;
  case 4: m |= SNES_BTN_MASK(SNES_BTN_L); break;
  case 5: m |= SNES_BTN_MASK(SNES_BTN_R); break;
  case 7: m |= SNES_BTN_MASK(SNES_BTN_SELECT); break;
  case 8: m |= SNES_BTN_MASK(SNES_BTN_START); break;
  default: break;
  }
  return m;
}
static void audio_cb(void *ctx, const int16_t *stereo, int frames) {
  (void)ctx;
  // 32000, not 32040: 534 frames per Coleco TV frame must yield
  // 179.39 DAC samples (180 per 59940 T list, frame 59736 T) or the
  // ring slowly drains into the faded idle gate.
  snesaudio_push(stereo, frames, 32000);
}

// ---- play one core frame ----
static int pic_div;
__attribute__((section(".time_critical.main"))) static void play_frame(void) {
  uint16_t m1 = coleco_mask() | usb_pad_mask(0) | kb_mask;
  uint16_t m2 = usb_pad_mask(1);
  snescore_set_buttons(0, m1);
  snescore_set_buttons(1, m2);
  snescore_run_frame();
  fps_count++;
  uint32_t now = time_us_32();
  if (now - fps_window_start >= 1000000) {
    fps_show = (int)fps_count;
    fps_count = 0;
    fps_window_start = now;
  }
  // Picture at 30 fps, audio every frame: the PCM list diff budget
  // (704 B/list) cannot repaint 12 KB tables at 60 fps; publishing
  // every second core frame lets the picture converge instead of
  // chasing itself (42 KB/s ceiling, see README).
  if (++pic_div & 1) { pcm_pump(); return; }
  const uint16_t *fb = (const uint16_t *)(psram + PS_FB_OFF);
  if (f18a) { // adaptive palette: check ~1/s, switch on scene change
    static int pal_div, pal_cool;
    if (!f18a_pal_ready) {
      snespic_stock_palette(f18a_pal);
      f18a_pal_ready = true;
      pal_div = 29; // first check on the next picture frame
    }
    if (++pal_div >= 30) {
      pal_div = 0;
      uint16_t cand[16];
      int gain = snespic_adaptive_palette(fb, f18a_pal, cand);
      if (pal_cool > 0) pal_cool--;
      if (gain >= 18 && (pal_cool == 0 || gain >= 45) &&
          memcmp(cand, f18a_pal, sizeof cand)) {
        pal_cool = 3; // ~3 s between switches unless a big scene change
        pal_queue(cand);
        memset(row_hash, 0, sizeof row_hash); // requantise everything
      }
    }
  }
  bool scale_msg = (int32_t)(scale_msg_until_us - time_us_32()) > 0;
  if (scale_msg_was && !scale_msg) {
    memset(row_hash + 184, 0, 8 * sizeof row_hash[0]);
    if (full_diff_lists < 30) full_diff_lists = 30;
  }
  scale_msg_was = scale_msg;
  pic_quantising = true;
  for (int y = 0; y < 192; y++) {
    bool overlay_row = (overlay_on || scale_msg) && y >= 184;
    uint32_t h = snespic_row_hash_scaled(fb, y, scale_pct);
    if (!overlay_row && h == row_hash[y]) continue; // dirty-skip
    row_hash[y] = h;
    uint8_t prev[32];
    for (int tx = 0; tx < 32; tx++)
      prev[tx] = frame_want[FRAME_TABLE + (y / 8 * 32 + tx) * 8 + (y & 7)];
    snespic_row_prev_scaled(fb, y, scale_pct, crow, prev);
    if (overlay_row || full_diff_lists > 0)
      frame_encode_row(y, crow); // transition: borders must clear in want
    else
      frame_encode_row_range(y, crow, pic_tx0, pic_tx1 + 1);
    if ((y & 31) == 31) pcm_pump(); // refresh slots only: no partial frame
  }
  if (scale_msg) {
    char msg[24];
    snprintf(msg, sizeof msg, "SCALE %d%%", scale_pct);
    overlay_text(184, msg);
  } else if (overlay_on) {
    static const char *names[12] = {"B","Y","SE","ST","U","D",
                                    "L","R","A","X","L","R"};
    char btn[64] = "";
    for (int b = 0; b < 12; b++)
      if (m1 & SNES_BTN_MASK(b)) {
        if (btn[0]) strcat(btn, " ");
        strcat(btn, names[b]);
      }
    if (btn[0]) overlay_text(184, btn);
  }
  pic_quantising = false;
  pcm_pump();
}

static void start_play(void) {
  snescore_reset();
  snesaudio_init();
  stream_ramp = 0;
  set_scale(scale_pct);
  pic_div = 1; // quantise the frame the core just rendered (no extra lag)
  fps_count = 0;
  fps_window_start = time_us_32();
  state = ST_PLAY;
  stream_on = true;
}
static void stop_play(void) {
  if (f18a && f18a_pal_ready) {
    uint16_t stock[16];
    snespic_stock_palette(stock);
    if (memcmp(stock, f18a_pal, sizeof stock)) pal_queue(stock);
  }
  sram_save();
  if (scale_dirty) scale_save();
  stream_on = false;
  blank_guard = 4;
  snesaudio_flush();
  state = ST_MENU;
  snprintf(status, sizeof status, "%d ROMs in /SNES", nentries);
}

int main(void) {
  cvxip_fast(); // XIP plugin: quad flash reads first
  static const cvf_config_t cfg = {sneskernel_bin, SNESKERNEL_BIN_LEN,
                                   handoff_bin, HANDOFF_BIN_LEN};
  cvf_start(&cfg);
  cvd_start();
  cvf_note("SNES LakeSnes frontend");
  cvin_init(&pad);
  snespic_init();
#ifdef SNES_FORCE_F18A
  f18a = true; // simulator F18A emulation (no kernel probe in sim)
#endif
  snesaudio_init();
  psram_ok = cvpsram_init();
  if (psram_ok) {
    psram = CVPSRAM_CACHED;
    entries = (entry_t *)(psram + PS_SCRATCH_OFF); // core scratch, menu only
    snescore_cfg_t ccfg = {
        .wram = psram + PS_WRAM_OFF,
        .vram = psram + PS_VRAM_OFF,
        .sram = psram + PS_SRAM_OFF,
        .framebuffer = (uint16_t *)(psram + PS_FB_OFF),
        .audio = audio_cb,
        .video_line = NULL,
        .ctx = NULL,
    };
    snescore_init(&ccfg);
  }
  size_t len = frame_names_list(list);
  bool pending = true;
  uint32_t seen = 0;
  render_menu();
  for (;;) {
    cvf_task(time_us_32());
    if (tried) cvusb_task();
    if (pending && cvf_publish(list, len)) pending = false;
    pcm_pump();
    if (pending || cvf_frames() == seen) continue;
    seen = cvf_frames();
    uint8_t joy, fire, key;
    cvf_input(&joy, &fire, &key);
    if (fire & 4) f18a = true; // kernel probe bits
    if (fire & 8) sgm = true;
    cvin_frame(&pad, joy, fire, key);
    cvin_update(&pad);
    uint8_t pressed = cvin_pressed(&pad);
    int kkey = cvin_key(&pad);
    scale_save_if_due();
    bool kb_enter = false, kb_esc = false;
    if (tried) {
      cvkey_t k;
      while (cvusb_key(&k)) {
        uint16_t bit = 0;
        switch (k.usage) {
        case 0x52: bit = SNES_BTN_MASK(SNES_BTN_UP); break;
        case 0x51: bit = SNES_BTN_MASK(SNES_BTN_DOWN); break;
        case 0x50: bit = SNES_BTN_MASK(SNES_BTN_LEFT); break;
        case 0x4F: bit = SNES_BTN_MASK(SNES_BTN_RIGHT); break;
        case 0x1D: bit = SNES_BTN_MASK(SNES_BTN_B); break; // Z
        case 0x1B: bit = SNES_BTN_MASK(SNES_BTN_A); break; // X
        case 0x04: bit = SNES_BTN_MASK(SNES_BTN_Y); break; // A
        case 0x16: bit = SNES_BTN_MASK(SNES_BTN_X); break; // S
        case 0x14: bit = SNES_BTN_MASK(SNES_BTN_L); break; // Q
        case 0x1A: bit = SNES_BTN_MASK(SNES_BTN_R); break; // W
        case 0x28: bit = SNES_BTN_MASK(SNES_BTN_START); if (k.down) kb_enter = true; break;
        case 0x29: if (k.down) kb_esc = true; break;
        default: break;
        }
        if (bit) {
          if (k.down) kb_mask |= bit; else kb_mask &= (uint16_t)~bit;
        }
        if (k.mods & (CVKEY_SHIFT)) kb_mask |= SNES_BTN_MASK(SNES_BTN_SELECT);
        else kb_mask &= (uint16_t)~SNES_BTN_MASK(SNES_BTN_SELECT);
      }
    }
    if (!tried && seen >= 2) {
      tried = true;
      cvusb_start();
      if (psram_ok && cvsd_card_in() &&
          (cvsd_resume() || cvsd_init()) &&
          fs_mount(&fs, cvsd_read) == FS_OK) {
        mounted = true;
        fs_set_writer(&fs, cvsd_write);
        scale_load();
        scan_dir(HOME_DIR, 0);
        sort_entries();
        snprintf(status, sizeof status, "%d ROMs in /SNES", nentries);
        const cvl_t *block = cvf_launch();
        if (block && block->path[0]) {
          // Also list the launched file's folder for the way back.
          char dir[112];
          snprintf(dir, sizeof dir, "%s", block->path);
          char *slash = strrchr(dir, '/');
          if (slash && slash != dir) {
            *slash = 0;
            if (strcasecmp(dir, HOME_DIR)) { scan_dir(dir, 0); sort_entries(); }
          }
          fs_file_t f;
          if (cvsd_open_launched(&fs, block, false, &f) == FS_OK) {
            const char *base = strrchr(block->path, '/');
            load_rom_file(&f, block->path, base ? base + 1 : block->path);
          }
        }
      } else {
        snprintf(status, sizeof status, "%s",
                 psram_ok ? "no SD card" : "no PSRAM");
      }
    }
    if (!psram_ok) {
      clear_screen(FC_BLACK);
      text_at(8, 48, "No PSRAM - cannot run", FC_LRED, FC_BLACK);
      len = build_normal_list(list);
      pending = true;
      continue;
    }
    if (state == ST_MENU) {
      if (pressed & CVIN_LEFT) adjust_scale(-1, false);
      if (pressed & CVIN_RIGHT) adjust_scale(1, false);
      if (kkey == 6) adjust_scale(-1, false);
      if (kkey == 9) adjust_scale(1, false);
      if (kkey == 3) adjust_scale(10, true);
      if ((pressed & CVIN_DOWN) && sel + 1 < nentries) sel++;
      if ((pressed & CVIN_UP) && sel > 0) sel--;
      if (kb_mask & SNES_BTN_MASK(SNES_BTN_DOWN)) { /* held: menu uses pad */ }
      if ((pressed & (CVIN_FIRE_L | CVIN_FIRE_R)) || kb_enter) {
        if (mounted && sel < nentries) {
          fs_file_t f;
          if (fs_find(&fs, entries[sel].path, &f) == FS_OK)
            load_rom_file(&f, entries[sel].path, entries[sel].name);
          else {
            snprintf(error_msg, sizeof error_msg, "File vanished?");
            state = ST_ERROR;
          }
        }
      }
      if (state == ST_MENU) render_menu();
    } else if (state == ST_INFO) {
      if (pressed & CVIN_LEFT) adjust_scale(-1, false);
      if (pressed & CVIN_RIGHT) adjust_scale(1, false);
      if (kkey == 6) adjust_scale(-1, false);
      if (kkey == 9) adjust_scale(1, false);
      if (kkey == 3) adjust_scale(10, true);
      if (kkey == CVIN_STAR || kb_esc) state = ST_MENU;
      else if (pressed & (CVIN_FIRE_L | CVIN_FIRE_R) || kb_enter)
        start_play();
      if (state == ST_INFO) render_info();
      else if (state == ST_MENU) render_menu();
    } else if (state == ST_ERROR) {
      if (kkey == CVIN_STAR || kb_esc ||
          (pressed & (CVIN_FIRE_L | CVIN_FIRE_R))) {
        state = ST_MENU;
        render_menu();
      } else render_error();
    } else if (state == ST_PLAY) {
      if (kkey == CVIN_STAR || kb_esc) {
        stop_play();
        render_menu();
      } else {
        if (kkey == CVIN_HASH) overlay_on = !overlay_on;
        if (kkey == 3) adjust_scale(10, true); // 10..100, wraps
        if (kkey == 6) adjust_scale(-1, false);
        if (kkey == 9) adjust_scale(1, false);
        if (kkey == 0) snescore_reset();
        play_frame();
        continue; // sample lists carry picture+audio
      }
    }
    if (stream_on && state != ST_PLAY) { stream_on = false; blank_guard = 4; }
    len = build_normal_list(list);
    pending = true;
  }
}
