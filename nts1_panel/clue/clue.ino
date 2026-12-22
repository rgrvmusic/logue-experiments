/*
 * Adafruit CLUE NTS-1 panel controller.
 *
 * Wiring:
 *   CLUE P13 SCK, P15 MOSI, P14 MISO to NTS-1 CN2A panel SPI.
 *   CLUE P12 PANEL_ACK, P9 pull-up, P2/P3 CSN jumper.
 * BLE MIDI service controls notes and CC values.
 * SysEx header 7D 01 carries ping, read, set parameter and set unit commands.
 */
#include <bluefruit.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>
#include <nrf.h>
#include <nrf_gpio.h>
#include <nrf_spis.h>
#include <stdio.h>
#include <string.h>
#include "nts1_panel.h"
#include "unit_params.h"

/* NTS-1 panel SPI pins use raw nRF GPIO numbers. */
#define NRF_SCK_PIN 8u
#define NRF_MISO_PIN 6u
#define NRF_MOSI_PIN 26u
#define NRF_ACK_PIN 31u
#define NRF_DETECT_PIN 27u
#define NRF_CSN_PIN 3u
#define NRF_CSN_DRV_PIN 28u
/* SPIS buffer sizes and polling limits. */
#define SPIS_BLOCK 128u
#define SPIS_PAUSE_AT 64u
/* CLUE buttons and displayed parameter pages. */
#define BUTTON_A 5
#define BUTTON_B 11
#define PARAM_COUNT 51u
#define READ_PARAM_COUNT 48u
#define UNIT_COUNT 6u
#define PAGE_SIZE 5u
#define PAGE_COUNT 16u
static uint8_t g_lcd_items[PAGE_COUNT][5];
static uint8_t g_lcd_rows[PAGE_COUNT];
static uint8_t g_lcd_pages;
static uint8_t g_summary_page;
static void lcd_rebuild_pages(void);

struct Param { char name[16]; uint8_t id; uint8_t sub; uint16_t value; bool known; };
static Param g_params[PARAM_COUNT] = {
  {"OSC SHAPE", NTS1_PARAM_OSC_SHAPE, 0x0F, 0, false},
  {"OSC SHIFT", NTS1_PARAM_OSC_SHIFT_SHAPE, 0x0F, 0, false},
  {"OSC LFO RATE", NTS1_PARAM_OSC_LFO_RATE, 0x0F, 0, false},
  {"OSC LFO DEPTH", NTS1_PARAM_OSC_LFO_DEPTH, 0x0F, 0, false},
  {"FILT CUTOFF", NTS1_PARAM_FILT_CUTOFF, 0x0F, 0, false},
  {"FILT RESO", NTS1_PARAM_FILT_PEAK, 0x0F, 0, false},
  {"FILT LFO RATE", NTS1_PARAM_FILT_LFO_RATE, 0x0F, 0, false},
  {"FILT LFO DEPTH", NTS1_PARAM_FILT_LFO_DEPTH, 0x0F, 0, false},
  {"AMP ATTACK", NTS1_PARAM_AMPEG_ATTACK, 0x0F, 0, false},
  {"AMP RELEASE", NTS1_PARAM_AMPEG_RELEASE, 0x0F, 0, false},
  {"AMP LFO RATE", NTS1_PARAM_AMPEG_LFO_RATE, 0x0F, 0, false},
  {"AMP LFO DEPTH", NTS1_PARAM_AMPEG_LFO_DEPTH, 0x0F, 0, false},
  {"MOD TIME", NTS1_PARAM_MOD_TIME, 0x0F, 0, false},
  {"MOD DEPTH", NTS1_PARAM_MOD_DEPTH, 0x0F, 0, false},
  {"DEL TIME", NTS1_PARAM_DEL_TIME, 0x0F, 0, false},
  {"DEL DEPTH", NTS1_PARAM_DEL_DEPTH, 0x0F, 0, false},
  {"DEL MIX", NTS1_PARAM_DEL_MIX, 0x0F, 0, false},
  {"REV TIME", NTS1_PARAM_REV_TIME, 0x0F, 0, false},
  {"REV DEPTH", NTS1_PARAM_REV_DEPTH, 0x0F, 0, false},
  {"REV MIX", NTS1_PARAM_REV_MIX, 0x0F, 0, false},
  {"EDIT 1", NTS1_PARAM_OSC_EDIT, 0, 0, false},
  {"EDIT 2", NTS1_PARAM_OSC_EDIT, 1, 0, false},
  {"EDIT 3", NTS1_PARAM_OSC_EDIT, 2, 0, false},
  {"EDIT 4", NTS1_PARAM_OSC_EDIT, 3, 0, false},
  {"EDIT 5", NTS1_PARAM_OSC_EDIT, 4, 0, false},
  {"EDIT 6", NTS1_PARAM_OSC_EDIT, 5, 0, false},
  {"EDIT 7", NTS1_PARAM_OSC_EDIT, 6, 0, false},
  {"EDIT 3", 22, 2, 0, false},
  {"EDIT 4", 22, 3, 0, false},
  {"EDIT 5", 22, 4, 0, false},
  {"EDIT 6", 22, 5, 0, false},
  {"EDIT 7", 22, 6, 0, false},
  {"EDIT 8", 22, 7, 0, false},
  {"EDIT 9", 22, 8, 0, false},
  {"EDIT 4", 27, 3, 0, false},
  {"EDIT 5", 27, 4, 0, false},
  {"EDIT 6", 27, 5, 0, false},
  {"EDIT 7", 27, 6, 0, false},
  {"EDIT 8", 27, 7, 0, false},
  {"EDIT 9", 27, 8, 0, false},
  {"EDIT 10", 27, 9, 0, false},
  {"EDIT 4", 32, 3, 0, false},
  {"EDIT 5", 32, 4, 0, false},
  {"EDIT 6", 32, 5, 0, false},
  {"EDIT 7", 32, 6, 0, false},
  {"EDIT 8", 32, 7, 0, false},
  {"EDIT 9", 32, 8, 0, false},
  {"EDIT 10", 32, 9, 0, false},
  {"EDIT 8", NTS1_PARAM_OSC_EDIT, 7, 0, false},
  {"EDIT 9", NTS1_PARAM_OSC_EDIT, 8, 0, false},
  {"EDIT 10", NTS1_PARAM_OSC_EDIT, 9, 0, false},
};
static Param g_units[UNIT_COUNT] = {
  {"OSC TYPE", NTS1_PARAM_OSC_TYPE, 0x0F, 0, false},
  {"AMPEG TYPE", NTS1_PARAM_AMPEG_TYPE, 0x0F, 0, false},
  {"FILT TYPE", NTS1_PARAM_FILT_TYPE, 0x0F, 0, false},
  {"MOD TYPE", NTS1_PARAM_MOD_TYPE, 0x0F, 0, false},
  {"DEL TYPE", NTS1_PARAM_DEL_TYPE, 0x0F, 0, false},
  {"REV TYPE", NTS1_PARAM_REV_TYPE, 0x0F, 0, false},
};
static const uint8_t CC_MAP[10][2] = {
  {16,0},{17,1},{18,2},{19,3},{20,4},{21,5},{22,6},{23,7},{24,8},{25,9}
};

static Adafruit_ST7789 g_tft(&SPI1, PIN_TFT_CS, PIN_TFT_DC, PIN_TFT_RST);
static BLEDis g_dis;
static BLEMidi g_midi;
static nts1_panel_t g_panel;
alignas(4) static uint8_t g_tx[SPIS_BLOCK];
alignas(4) static uint8_t g_rx[SPIS_BLOCK];
static size_t g_tx_len;
static bool g_active;
static uint8_t g_page;
static bool g_presence_low;
static uint32_t g_presence_until;
static uint8_t g_sysex[64];
static uint8_t g_sysex_len;
static bool g_in_sysex;
static uint8_t g_midi_status;
static uint8_t g_midi_data[2];
static uint8_t g_midi_count;
static uint32_t g_held_until[128];
static uint8_t g_held_count;
static uint8_t g_note_stack[128];
static uint8_t g_note_stack_n;
static uint8_t g_note_vel[128];
static uint32_t g_off_due[128];
static uint8_t g_pending_on[128];
static uint32_t g_last_note_ms;
static bool g_ble_connected;
static bool g_dirty = true;
static bool g_page_dirty = true;
static uint8_t g_page_row = 0;
static bool g_page_clear = true;
static bool g_status_dirty = true;
#define UNIT_TYPE_COUNT 6
#define MAX_UNITS 24
#define EDIT_PARAM_COUNT 7
#define OSC_EDIT_COUNT 10u
#define OSC_EDIT_BASE 20u
#define MOD_EDIT_BASE 27u
#define DEL_EDIT_BASE 34u
#define REV_EDIT_BASE 41u
#define DESC_NAME_LEN 13
static uint8_t g_unit_type_ids[UNIT_TYPE_COUNT] = {0, 6, 12, 18, 24, 30};
static char g_unit_names[UNIT_TYPE_COUNT][MAX_UNITS][DESC_NAME_LEN + 1];
static uint8_t g_unit_name_ok[UNIT_TYPE_COUNT][MAX_UNITS];
static uint8_t g_param_edit_ok[PARAM_COUNT];
static uint8_t g_desc_phase; /* 0 counts, 1 units, 2 edit, 3 done */
static uint8_t g_last_type[UNIT_TYPE_COUNT];
static bool g_unit_got;
static bool g_units_scanned;
static uint8_t g_unit_param_count[UNIT_TYPE_COUNT][MAX_UNITS];
static uint8_t g_count_gotmask, g_count_reqmask, g_count_round;
static bool g_count_wait;
static uint32_t g_count_t;
static uint32_t g_unit_req[UNIT_TYPE_COUNT];
static uint8_t g_unit_counts[UNIT_TYPE_COUNT];
static uint8_t g_unit_round;
static bool g_unit_wait;
static uint32_t g_unit_t;
static uint8_t g_edit_req, g_edit_round;
static uint16_t g_edit_seen;
static uint8_t g_edit_i, g_edit_try;
static uint16_t g_edit_failed;
static bool g_edit_wait, g_edit_dirty;
static uint32_t g_edit_t;
static uint8_t g_prio_type, g_prio_idx, g_prio_retry;
static bool g_prio_pending, g_prio_wait;
static uint32_t g_prio_last;
static uint8_t g_detect_state;
static uint8_t g_detect_main;
static uint8_t g_detect_tries;
static bool g_detect_got;
static uint32_t g_detect_t;
static void clean_name(char *dst, const char *src, size_t cap);
static void start_edit_scan(void);
static void refresh_fx_edit_slots(void);
static void refresh_osc_slots(void);
static uint8_t osc_edit_slot(uint8_t i);
static const char *lcd_unit_name(uint8_t module) {
  if (!g_units[module].known) return "";
  uint8_t v = (uint8_t)g_units[module].value;
  if (v >= MAX_UNITS || !g_unit_name_ok[module][v]) return "";
  return g_unit_names[module][v];
}
static const UnitParamNames *unit_meta(uint8_t module, const UnitParamNames *table, size_t n) {
  if (!g_units[module].known) return nullptr;
  uint16_t v = g_units[module].value;
  if (v >= MAX_UNITS) return nullptr;
  return unit_param_lookup(table, n, lcd_unit_name(module), g_unit_param_count[module][v]);
}
static const char *fx_param_name(uint8_t module, uint8_t param, uint8_t *count) {
  const UnitParamNames *u = unit_meta(module, g_unit_params, UNIT_PARAM_NAMES_COUNT);
  if (!u) {
    const char *un = lcd_unit_name(module);
    for (size_t i = 0; i < UNIT_PARAM_NAMES_COUNT; i++) {
      if (strcmp(g_unit_params[i].unit, un) == 0) { u = &g_unit_params[i]; break; }
    }
  }
  if (!u) {
    if (count) *count = 0;
    return nullptr;
  }
  if (count) *count = u->count;
  return param < u->count ? u->names[param] : nullptr;
}
static const UnitParamNames *osc_meta(void) {
  return unit_meta(0u, g_osc_params, OSC_PARAM_NAMES_COUNT);
}
static const char *osc_param_name(uint8_t param) {
  const UnitParamNames *u = osc_meta();
  if (u && param < u->count && u->names[param] && u->names[param][0]) return u->names[param];
  return nullptr;
}
static const char *osc_edit_name(uint8_t sub) {
  const char *n = osc_param_name((uint8_t)(sub + 2u));
  if (n) return n;
  uint8_t slot = osc_edit_slot(sub);
  return g_param_edit_ok[slot] ? g_params[slot].name : nullptr;
}
static uint8_t osc_param_count(void) {
  const UnitParamNames *u = osc_meta();
  if (u) return u->count;
  uint8_t last = 0;
  for (uint8_t i = 0; i < OSC_EDIT_COUNT; i++) if (g_param_edit_ok[osc_edit_slot(i)]) last = (uint8_t)(i + 1u);
  return (uint8_t)(2u + last);
}
static void refresh_osc_slots(void) {
  const UnitParamNames *u = osc_meta();
  bool on = g_units[0].known && g_units[0].value != 0 && strcmp(lcd_unit_name(0), "OFF") != 0;
  if (on && u) {
    for (uint8_t p = 0; p < 2u; p++) {
      if (p < u->count && u->names[p] && u->names[p][0]) {
        snprintf(g_params[p].name, sizeof(g_params[p].name), "%s", u->names[p]);
        g_param_edit_ok[p] = 1;
      } else {
        g_param_edit_ok[p] = 0;
      }
    }
    for (uint8_t i = 0; i < OSC_EDIT_COUNT; i++) {
      uint8_t sl = osc_edit_slot(i);
      if ((uint8_t)(i + 2u) < u->count && u->names[i + 2u] && u->names[i + 2u][0]) {
        snprintf(g_params[sl].name, sizeof(g_params[sl].name), "%s", u->names[i + 2u]);
        g_param_edit_ok[sl] = 1;
      } else if (i + 2u >= u->count) {
        g_param_edit_ok[sl] = 0;
      }
    }
  } else {
    g_param_edit_ok[0] = 0; g_param_edit_ok[1] = 0;
  }
  refresh_fx_edit_slots();
  lcd_rebuild_pages();
}
static uint8_t eg_param_count(void) {
  const char *un = lcd_unit_name(1);
  if (strcmp(un, "ADSR") == 0) return 4;
  if (strcmp(un, "AHR") == 0) return 3;
  if (strcmp(un, "AR") == 0) return 2;
  if (strcmp(un, "AR LOOP") == 0) return 3;
  if (strcmp(un, "OPEN") == 0) return 0;
  return 4;
}
static const char *eg_param_label(uint8_t i) {
  const char *un = lcd_unit_name(1);
  if (strcmp(un, "ADSR") == 0) { static const char *n[] = {"ATTACK","DECAY","SUSTAIN","RELEASE"}; return n[i & 3]; }
  if (strcmp(un, "AHR") == 0) { static const char *n[] = {"ATTACK","HOLD","RELEASE"}; return i < 3 ? n[i] : ""; }
  if (strcmp(un, "AR") == 0) { static const char *n[] = {"ATTACK","RELEASE"}; return i < 2 ? n[i] : ""; }
  if (strcmp(un, "AR LOOP") == 0) { static const char *n[] = {"ATTACK","RELEASE","LOOP"}; return i < 3 ? n[i] : ""; }
  return g_params[8 + (i & 3)].name;
}
static uint8_t fx_param_count(uint8_t module) {
  if (!g_units[module].known || g_units[module].value == 0) return 0;
  if (strcmp(lcd_unit_name(module), "OFF") == 0) return 0;
  uint8_t count = 0;
  (void)fx_param_name(module, 0, &count);
  if (count == 0) count = module == 3 ? 2 : 3;
  return count > 10 ? 10 : count;
}
static uint8_t fx_slot(uint8_t module, uint8_t param) {
  if (module == 3) return param < 2 ? (12 + param) : (27 + (param - 2));
  if (module == 4) return param < 3 ? (14 + param) : (34 + (param - 3));
  return param < 3 ? (17 + param) : (41 + (param - 3));
}
static const char *fx_slot_label(uint8_t module, uint8_t param) {
  const char *n = fx_param_name(module, param, nullptr);
  if (n) return n;
  return g_params[fx_slot(module, param)].name;
}
static const char *lcd_label(uint8_t idx) {
  if (idx < 2u) { const char *n = osc_param_name(idx); if (n) return n; }
  if (idx >= OSC_EDIT_BASE && idx < OSC_EDIT_BASE + EDIT_PARAM_COUNT) {
    uint8_t sub = (uint8_t)(idx - OSC_EDIT_BASE);
    const char *n = osc_edit_name(sub);
    if (n) return n;
  }
  if ((idx == 48u || idx == 49u || idx == 50u)) {
    uint8_t sub = (uint8_t)(EDIT_PARAM_COUNT + (idx - 48u));
    const char *n = osc_edit_name(sub);
    if (n) return n;
  }
  if (idx >= 8 && idx <= 11) return eg_param_label((uint8_t)(idx - 8));
  if (idx == 12 || idx == 13 || (idx >= 27 && idx <= 33)) {
    uint8_t p = idx <= 13 ? (uint8_t)(idx - 12) : (uint8_t)(idx - 25);
    return fx_slot_label(3, p);
  }
  if ((idx >= 14 && idx <= 16) || (idx >= 34 && idx <= 40)) {
    uint8_t p = idx <= 16 ? (uint8_t)(idx - 14) : (uint8_t)(idx - 31);
    return fx_slot_label(4, p);
  }
  if ((idx >= 17 && idx <= 19) || (idx >= 41 && idx <= 47)) {
    uint8_t p = idx <= 19 ? (uint8_t)(idx - 17) : (uint8_t)(idx - 38);
    return fx_slot_label(5, p);
  }
  return g_params[idx].name;
}
static void lcd_add_page(const uint8_t *items, uint8_t n) {
  if (g_lcd_pages >= PAGE_COUNT || n == 0) return;
  uint8_t p = g_lcd_pages++;
  for (uint8_t i = 0; i < n && i < 5; i++) g_lcd_items[p][i] = items[i];
  g_lcd_rows[p] = n;
}
static void lcd_add_slots(uint8_t base, uint8_t n) {
  uint8_t items[5];
  uint8_t at = 0;
  while (at < n) {
    uint8_t k = 0;
    while (k < 5 && at < n) items[k++] = (uint8_t)(base + at++);
    lcd_add_page(items, k);
  }
}
static void lcd_rebuild_pages(void) {
  g_lcd_pages = 0;
  uint8_t items[5];
  bool osc_on = g_units[0].known && g_units[0].value != 0 && strcmp(lcd_unit_name(0), "OFF") != 0;
  bool filt_on = !(g_units[2].known && strcmp(lcd_unit_name(2), "OFF") == 0);
  if (osc_on) {
    uint8_t total = osc_param_count();
    uint8_t n = 0;
    for (uint8_t p = 0; p < total; p++) {
      uint8_t sl = p < 2u ? p : osc_edit_slot((uint8_t)(p - 2u));
      items[n++] = sl;
      if (n == 5) { lcd_add_page(items, n); n = 0; }
    }
    if (n) lcd_add_page(items, n);
    items[0] = 2; items[1] = 3; lcd_add_page(items, 2);
  }
  if (filt_on) {
    items[0]=4; items[1]=5; items[2]=6; items[3]=7; lcd_add_page(items, 4);
  }
  uint8_t egc = eg_param_count();
  if (egc) { items[0]=8; items[1]=9; items[2]=10; items[3]=11; lcd_add_page(items, egc > 4 ? 4 : egc); }
  for (uint8_t m = 3; m <= 5; m++) {
    uint8_t c = fx_param_count(m);
    uint8_t n = 0;
    for (uint8_t i = 0; i < c; i++) {
      items[n++] = fx_slot(m, i);
      if (n == 5) { lcd_add_page(items, n); n = 0; }
    }
    if (n) lcd_add_page(items, n);
  }
  g_summary_page = g_lcd_pages;
  if (g_lcd_pages < PAGE_COUNT) {
    g_lcd_rows[g_lcd_pages] = 6;
    g_lcd_pages++;
  }
  if (g_page >= g_lcd_pages) g_page = 0;
}

static uint8_t lcd_page_rows(uint8_t p) { return p < g_lcd_pages ? g_lcd_rows[p] : 0; }
static uint8_t lcd_page_item(uint8_t p, uint8_t r) {
  if (p >= g_lcd_pages || r >= g_lcd_rows[p]) return 0xFF;
  return g_lcd_items[p][r];
}
static void note_unit_type_change(uint8_t ti, uint8_t v) {
  if (ti >= UNIT_TYPE_COUNT || g_last_type[ti] == v) return;
  bool changed = (g_last_type[ti] != 0xFFu);
  g_last_type[ti] = v;
  g_page_dirty = true; g_page_row = 0; g_page_clear = true;
  if (v < MAX_UNITS && !g_unit_name_ok[ti][v]) {
    g_prio_type = ti; g_prio_idx = v; g_prio_retry = 2;
    g_prio_pending = true; g_prio_wait = false;
  }
  if (ti == 0u && changed) {
    for (uint8_t i = 0; i < OSC_EDIT_COUNT; i++) {
      uint8_t slot = osc_edit_slot(i);
      g_param_edit_ok[slot] = 0;
      snprintf(g_params[slot].name, sizeof(g_params[slot].name), "EDIT %u", (unsigned)(i + 1u));
    }
    if (g_desc_phase == 2u) start_edit_scan();
    else if (g_desc_phase == 3u) { g_desc_phase = 2u; start_edit_scan(); }
    else g_edit_dirty = true;
  }
  if (ti == 0u || ti == 3u || ti == 4u || ti == 5u) refresh_osc_slots();
  else lcd_rebuild_pages();
}
static bool g_panel_ready;
static void panel_reset_scan(bool clear_names) {
  g_detect_state = 0; g_detect_got = false; g_detect_tries = 0;
  g_desc_phase = 0; g_count_gotmask = 0; g_count_reqmask = 0; g_count_round = 0;
  g_count_wait = false; g_unit_round = 0; g_unit_wait = false;
  g_units_scanned = false; g_prio_pending = false; g_prio_wait = false;
  memset(g_unit_req, 0, sizeof(g_unit_req));
  memset(g_unit_counts, 0, sizeof(g_unit_counts));
  if (clear_names) {
    memset(g_unit_name_ok, 0, sizeof(g_unit_name_ok));
    memset(g_param_edit_ok, 0, sizeof(g_param_edit_ok));
    g_edit_req = 0; g_edit_seen = 0; g_edit_round = 0;
    g_edit_i = 0; g_edit_failed = 0; g_edit_try = 0; g_edit_wait = false; g_edit_dirty = false;
  }
}

static uint32_t g_last_panel_rx;
static uint16_t g_shown[PARAM_COUNT];
static uint8_t g_shown_valid[PARAM_COUNT];
#define SEQ_MAX_STEPS 64u
#define SEQ_MOTION_OFF 0x3FFFu
static uint8_t seq_len = 16u, seq_bpm = 120u, seq_running = 0u, seq_pos = 0u;
static bool seq_ext_clock = false;
static uint8_t seq_note[SEQ_MAX_STEPS], seq_vel[SEQ_MAX_STEPS], seq_gate[SEQ_MAX_STEPS];
static uint16_t seq_motion[PARAM_COUNT][SEQ_MAX_STEPS];
static bool seq_note_active;
static uint8_t seq_active_note;
static uint32_t seq_off_ms, seq_next_ms;
static void seq_advance(uint32_t now);

/* Drive PANEL_ACK and the local CSN jumper output. */
static void ack_write(bool high) {
  if (high) NRF_P0->OUTSET = (1UL << NRF_ACK_PIN);
  else NRF_P0->OUTCLR = (1UL << NRF_ACK_PIN);
}
static void csn_write(bool high) {
  if (high) NRF_P0->OUTSET = (1UL << NRF_CSN_DRV_PIN);
  else NRF_P0->OUTCLR = (1UL << NRF_CSN_DRV_PIN);
}

/* Configure SPIS0 in mode 3, LSB first, with the NTS-1 clock. */
static void spis_init(void) {
  nrf_gpio_cfg_input(NRF_SCK_PIN, NRF_GPIO_PIN_PULLUP);
  nrf_gpio_cfg_input(NRF_MOSI_PIN, NRF_GPIO_PIN_NOPULL);
  nrf_gpio_cfg_input(NRF_MISO_PIN, NRF_GPIO_PIN_NOPULL);
  nrf_gpio_cfg(NRF_DETECT_PIN, NRF_GPIO_PIN_DIR_OUTPUT, NRF_GPIO_PIN_INPUT_CONNECT,
               NRF_GPIO_PIN_NOPULL, NRF_GPIO_PIN_S0S1, NRF_GPIO_PIN_NOSENSE);
  NRF_P0->OUTSET = (1UL << NRF_DETECT_PIN);
  nrf_gpio_cfg(NRF_ACK_PIN, NRF_GPIO_PIN_DIR_OUTPUT, NRF_GPIO_PIN_INPUT_CONNECT,
               NRF_GPIO_PIN_NOPULL, NRF_GPIO_PIN_S0S1, NRF_GPIO_PIN_NOSENSE);
  nrf_gpio_cfg_input(NRF_CSN_PIN, NRF_GPIO_PIN_NOPULL);
  nrf_gpio_cfg_output(NRF_CSN_DRV_PIN);
  csn_write(true);
  ack_write(false);
  nrf_spis_pins_set(NRF_SPIS0, NRF_SCK_PIN, NRF_MOSI_PIN, NRF_MISO_PIN, NRF_CSN_PIN);
  nrf_spis_configure(NRF_SPIS0, NRF_SPIS_MODE_3, NRF_SPIS_BIT_ORDER_LSB_FIRST);
  nrf_spis_def_set(NRF_SPIS0, 0xFF);
  nrf_spis_orc_set(NRF_SPIS0, 0xFF);
  NRF_SPIS0->SHORTS = 0;
  nrf_spis_enable(NRF_SPIS0);
  g_tx_len = 0;
}

/* Stop a panel transfer, consume RX bytes and keep unsent TX bytes. */
static void spis_pause(void) {
  if (!g_active) return;
  ack_write(false);
  delayMicroseconds(300);
  csn_write(true);
  delayMicroseconds(2);
  size_t n = nrf_spis_rx_amount_get(NRF_SPIS0);
  if (n > SPIS_BLOCK) n = SPIS_BLOCK;
  for (size_t i = 0; i < n; ++i) nts1_panel_rx_byte(&g_panel, g_rx[i]);
  size_t sent = n;
  if (sent > g_tx_len) sent = g_tx_len;
  if (sent) {
    for (size_t i = 0; i + sent < g_tx_len; ++i) g_tx[i] = g_tx[i + sent];
    g_tx_len -= sent;
  }
  nrf_spis_event_clear(NRF_SPIS0, NRF_SPIS_EVENT_END);
  nrf_spis_event_clear(NRF_SPIS0, NRF_SPIS_EVENT_ACQUIRED);
  g_active = false;
}

/* Copy one queued frame length without removing bytes from the TX ring. */
static uint8_t tx_frame_len(void) {
  const uint16_t h = g_panel.tx_head, t = g_panel.tx_tail;
  const uint16_t used = (t >= h) ? (uint16_t)(t - h) : (uint16_t)(NTS1_PANEL_TX_CAP - h + t);
  if (used == 0u) return 0u;
  const uint8_t status = g_panel.tx_buf[h];
  if ((status & 0x80u) == 0u) return 0u;
  const uint8_t cmd = (uint8_t)(status & 7u);
  if (cmd == NTS1_PANEL_CMD_EVENT) return 4u;
  if (cmd == NTS1_PANEL_CMD_PARAM) return 5u;
  if (cmd == 0u || cmd == 1u) return 3u;
  if (cmd == 2u) return 4u;
  if ((status & 7u) == NTS1_PANEL_CMD_OTHER) {
    if (used < 2u) return 0u;
    uint16_t p = (uint16_t)(h + 1u);
    if (p >= NTS1_PANEL_TX_CAP) p -= NTS1_PANEL_TX_CAP;
    const uint8_t len = g_panel.tx_buf[p];
    return (len >= 3u && len <= used) ? len : 0u;
  }
  return 0u;
}

/* Stage whole queued frames in TX and assert PANEL_ACK. */
static void spis_resume(void) {
  if (g_active) return;
  csn_write(true);
  size_t staged = g_tx_len;
  while (staged < SPIS_BLOCK) {
    const uint8_t len = tx_frame_len();
    if (len == 0u || staged + len > SPIS_BLOCK) break;
    for (uint8_t i = 0; i < len; ++i) g_tx[staged++] = nts1_panel_tx_byte(&g_panel);
  }
  uint8_t dummy = (uint8_t)(0xC7u | ((g_panel.panel_id & 7u) << 3));
  for (size_t i = staged; i < SPIS_BLOCK; ++i) g_tx[i] = dummy;
  g_tx_len = staged;
  nrf_spis_orc_set(NRF_SPIS0, dummy);
  nrf_spis_event_clear(NRF_SPIS0, NRF_SPIS_EVENT_END);
  nrf_spis_event_clear(NRF_SPIS0, NRF_SPIS_EVENT_ACQUIRED);
  nrf_spis_task_trigger(NRF_SPIS0, NRF_SPIS_TASK_ACQUIRE);
  nrf_spis_tx_buffer_set(NRF_SPIS0, g_tx, SPIS_BLOCK);
  nrf_spis_rx_buffer_set(NRF_SPIS0, g_rx, SPIS_BLOCK);
  nrf_spis_task_trigger(NRF_SPIS0, NRF_SPIS_TASK_RELEASE);
  csn_write(false);
  ack_write(true);
  g_active = true;
}

/* Pause periodically or when the RX buffer is over half full. */
static void spis_service(void) {
  if (!g_active) return;
  static uint32_t last = 0;
  uint32_t now = micros();
  if ((uint32_t)(now - last) >= 1000u || nrf_spis_rx_amount_get(NRF_SPIS0) >= SPIS_PAUSE_AT) {
    last = now;
    spis_pause();
  }
}

/* Send a SysEx reply over BLE MIDI when notifications are enabled. */
static void sysex_send(const uint8_t *d, size_t n) {
  if (!Bluefruit.connected() || !g_midi.notifyEnabled()) return;
  for (size_t i = 0; i < n; ++i) g_midi.write(d[i]);
}
static uint8_t panel_cmd_status(uint8_t cmd) {
  return (uint8_t)(0xC0u | ((g_panel.panel_id & 7u) << 3) | (cmd & 7u));
}
static void panel_btn(uint8_t id, bool down) {
  const uint8_t f[3] = {panel_cmd_status(0), (uint8_t)(id & 0x7Fu), (uint8_t)(down ? 1u : 0u)};
  (void)nts1_panel_raw(&g_panel, f, 3u);
}
static void panel_enc(int8_t delta) {
  const uint8_t f[3] = {panel_cmd_status(1), 0u, (uint8_t)((uint8_t)delta & 0x7Fu)};
  (void)nts1_panel_raw(&g_panel, f, 3u);
}
static void panel_pot(uint8_t id, uint16_t value) {
  const uint8_t f[4] = {panel_cmd_status(2), (uint8_t)(id & 0x7Fu),
                        (uint8_t)((value >> 7) & 0x7Fu), (uint8_t)(value & 0x7Fu)};
  (void)nts1_panel_raw(&g_panel, f, 4u);
}
static void presence_low_begin(void) {
  if (!g_presence_low) {
    NRF_P0->OUTCLR = (1UL << NRF_DETECT_PIN);
    g_presence_low = true;
  }
  g_presence_until = millis() + 300u;
}
static void presence_service(uint32_t now) {
  if (g_presence_low && (int32_t)(now - g_presence_until) >= 0) {
    NRF_P0->OUTSET = (1UL << NRF_DETECT_PIN);
    g_presence_low = false;
  }
}
static void mk2_select_unit(uint8_t unit, uint8_t target, uint8_t current) {
  static const uint8_t btn_for_unit[UNIT_TYPE_COUNT] = {0, 2, 1, 3, 4, 5};
  if (unit >= UNIT_TYPE_COUNT) return;
  presence_low_begin();
  uint8_t btn = btn_for_unit[unit];
  panel_btn(btn, true);
  panel_btn(btn, false);
  int delta = (int)target - (int)current;
  if (delta < -64) delta = -64;
  if (delta > 63) delta = 63;
  int8_t step = (delta < 0) ? -1 : 1;
  for (int i = 0; i < (delta < 0 ? -delta : delta); i++) panel_enc(step);
}
static void mk2_set_edit(uint8_t base, uint8_t sub, uint16_t v) {
  uint8_t btn = 0;
  if (base == OSC_EDIT_BASE) btn = 0;
  else if (base == MOD_EDIT_BASE) btn = 3;
  else if (base == DEL_EDIT_BASE) btn = 4;
  else if (base == REV_EDIT_BASE) btn = 5;
  else return;
  if (sub >= 10u) return;
  presence_low_begin();
  panel_btn(btn, true);
  panel_btn(btn, false);
  panel_btn(btn, true);
  panel_enc(0);
  panel_btn(btn, false);
  panel_enc(-64);
  if (sub != 0) panel_enc((int8_t)sub);
  if (v > 1023u) v = 1023u;
  panel_pot(2u, (uint16_t)(v << 4));
}
static void send_param(uint8_t id, uint8_t sub, uint16_t v) {
  if (g_panel.variant == NTS1_VARIANT_MK2) {
    uint8_t base = 0xFF;
    if (id == NTS1_PARAM_OSC_EDIT && sub < OSC_EDIT_COUNT) base = OSC_EDIT_BASE;
    else if (id == 22u && sub < 10u) base = MOD_EDIT_BASE;
    else if (id == 27u && sub < 10u) base = DEL_EDIT_BASE;
    else if (id == 32u && sub < 10u) base = REV_EDIT_BASE;
    if (base != 0xFF) { mk2_set_edit(base, sub, v); return; }
    uint8_t t = 0xFF;
    if (sub == 0x0Fu) {
      for (uint8_t i = 0; i < UNIT_TYPE_COUNT; i++) if (g_unit_type_ids[i] == id) t = i;
    }
    if (t == 0u || t == 3u || t == 4u || t == 5u) return;
    if ((t == 1u || t == 2u) && g_unit_counts[t] > 1u) {
      uint16_t max = (uint16_t)(g_unit_counts[t] - 1u);
      if (v >= max) v = 16383u;
      else v = (uint16_t)(((uint32_t)v * 16383u + (max / 2u)) / max);
    } else {
      v = (uint16_t)(((uint32_t)v * 16383u + 511u) / 1023u);
    }
  }
  (void)nts1_panel_param_change(&g_panel, id, sub, v);
}
/* Handle 7D 01 SysEx commands: ping, read all, set parameter, set unit. */
static const uint8_t g_unit_slots[UNIT_TYPE_COUNT] = {17, 5, 7, 18, 14, 14};
static bool desc_unit_pos(uint16_t pos, uint8_t *type, uint8_t *idx) {
  for (uint8_t t = 0; t < UNIT_TYPE_COUNT; t++) {
    if (pos < g_unit_slots[t]) { *type = t; *idx = (uint8_t)pos; return true; }
    pos = (uint16_t)(pos - g_unit_slots[t]);
  }
  return false;
}
static void send_descriptors(uint8_t start) {
  uint8_t r[96];
  size_t k = 0;
  r[k++] = 0xF0; r[k++] = 0x7D; r[k++] = 0x01; r[k++] = 0x45;
  size_t next_pos_idx = k; r[k++] = 0;
  size_t count_idx = k; r[k++] = 0;
  uint16_t unit_total = 0;
  for (uint8_t t = 0; t < UNIT_TYPE_COUNT; t++) unit_total = (uint16_t)(unit_total + g_unit_slots[t]);
  const uint16_t total = (uint16_t)(unit_total + PARAM_COUNT);
  uint16_t pos = start;
  uint8_t count = 0;
  while (pos < total && count < 8u) {
    uint8_t kind = 0, a = 0, b = 0, c = 0;
    const char *name = nullptr;
    if (pos < unit_total) {
      if (desc_unit_pos(pos, &a, &b) && g_unit_name_ok[a][b]) {
        name = g_unit_names[a][b]; c = g_unit_param_count[a][b];
      }
    } else {
      kind = 1; a = (uint8_t)(pos - unit_total);
      if (g_param_edit_ok[a]) name = g_params[a].name;
    }
    if (name != nullptr) {
      uint8_t len = 0; while (len < DESC_NAME_LEN && name[len]) len++;
      if (k + 5 + len + 1 > sizeof(r)) break;
      r[k++] = kind; r[k++] = a; r[k++] = b; r[k++] = c; r[k++] = len;
      for (uint8_t j = 0; j < len; j++) r[k++] = (uint8_t)(name[j] & 0x7F);
      count++;
    }
    pos++;
  }
  r[next_pos_idx] = (pos >= total) ? 0u : (uint8_t)pos;
  r[count_idx] = count;
  r[k++] = 0xF7;
  sysex_send(r, k);
}

static void sysex_handle(const uint8_t *d, size_t n) {
  if (n < 3 || d[0] != 0x7D || d[1] != 0x01) return;
  if (d[2] == 0x01) {
    const uint8_t r[] = {0xF0,0x7D,0x01,0x41,0x01,'N','T','S','1','C','L','U','E',0xF7};
    sysex_send(r, sizeof(r));
  } else if (d[2] == 0x02) {
    uint8_t r[128];
    size_t k = 0;
    r[k++] = 0xF0; r[k++] = 0x7D; r[k++] = 0x01; r[k++] = 0x42;
    r[k++] = g_panel.panel_id; r[k++] = READ_PARAM_COUNT + UNIT_COUNT;
    for (size_t i = 0; i < READ_PARAM_COUNT; ++i) { uint16_t v = g_params[i].known ? g_params[i].value : 0; r[k++] = v & 0x7F; r[k++] = (v >> 7) & 0x7F; }
    for (size_t i = 0; i < UNIT_COUNT; ++i) { uint16_t v = g_units[i].known ? g_units[i].value : 0; r[k++] = v & 0x7F; r[k++] = (v >> 7) & 0x7F; }
    r[k++] = 0xF7;
    sysex_send(r, k);
    if (PARAM_COUNT > READ_PARAM_COUNT) {
      uint8_t e[32];
      size_t m = 0;
      e[m++] = 0xF0; e[m++] = 0x7D; e[m++] = 0x01; e[m++] = 0x46;
      e[m++] = g_panel.panel_id; e[m++] = PARAM_COUNT - READ_PARAM_COUNT;
      for (size_t i = READ_PARAM_COUNT; i < PARAM_COUNT; ++i) {
        uint16_t v = g_params[i].known ? g_params[i].value : 0;
        e[m++] = v & 0x7F; e[m++] = (v >> 7) & 0x7F;
      }
      e[m++] = 0xF7;
      sysex_send(e, m);
    }
  } else if (d[2] == 0x03 && n >= 6) {
    uint8_t idx = d[3] & 0x7F;
    uint16_t v = (d[4] & 0x7F) | ((uint16_t)(d[5] & 0x7F) << 7);
    if (idx < PARAM_COUNT) {
      g_params[idx].value = v; g_params[idx].known = true; g_dirty = true;
      send_param(g_params[idx].id, g_params[idx].sub, v);
      uint8_t r[] = {0xF0,0x7D,0x01,0x43,idx,0xF7}; sysex_send(r, sizeof(r));
    }
  } else if (d[2] == 0x04 && n >= 5) {
    uint8_t u = d[3] & 0x7F, type = d[4] & 0x7F;
    if (u < UNIT_COUNT) {
      uint8_t old = (g_units[u].known && g_units[u].value < MAX_UNITS) ? (uint8_t)g_units[u].value : 0u;
      g_units[u].value = type; g_units[u].known = true;
      note_unit_type_change(u, type);
      if (g_panel.variant == NTS1_VARIANT_MK2 && (u == 0u || u == 3u || u == 4u || u == 5u)) {
        mk2_select_unit(u, type, old);
      } else {
        send_param(g_units[u].id, g_units[u].sub, type);
      }
      uint8_t r[] = {0xF0,0x7D,0x01,0x44,u,type,0xF7}; sysex_send(r, sizeof(r));
    }
  } else if (d[2] == 0x05 && n >= 4) {
    send_descriptors(d[3] & 0x7Fu);
  } else if (d[2] == 0x10 && n >= 4) {
    uint8_t run = d[3] & 1;
    if (run) {
      seq_running = 1; seq_pos = 0; seq_next_ms = millis(); seq_note_active = false;
    } else {
      seq_running = 0;
      if (seq_note_active) { seq_note_active = false; (void)nts1_panel_note_off(&g_panel, seq_active_note); }
    }
  } else if (d[2] == 0x11 && n >= 5) {
    uint16_t bpm = (uint16_t)(d[3] & 0x7F) | ((uint16_t)(d[4] & 0x7F) << 7);
    if (bpm < 30u) bpm = 30u; if (bpm > 300u) bpm = 300u;
    seq_bpm = (uint8_t)bpm;
  } else if (d[2] == 0x12 && n >= 4) {
    uint8_t len = d[3] & 0x7F;
    if (len < 1u) len = 1u; if (len > SEQ_MAX_STEPS) len = SEQ_MAX_STEPS;
    seq_len = len; if (seq_pos >= seq_len) seq_pos = 0;
  } else if (d[2] == 0x13 && n >= 7) {
    uint8_t step = d[3] & 0x7F;
    if (step < SEQ_MAX_STEPS) {
      seq_note[step] = d[4] & 0x7F; seq_vel[step] = d[5] & 0x7F; seq_gate[step] = d[6] & 1;
    }
  } else if (d[2] == 0x14 && n >= 7) {
    uint8_t step = d[3] & 0x7F, param = d[4] & 0x7F;
    uint16_t val = (uint16_t)(d[5] & 0x7F) | ((uint16_t)(d[6] & 0x7F) << 7);
    if (step < SEQ_MAX_STEPS && param < PARAM_COUNT) seq_motion[param][step] = val;
  } else if (d[2] == 0x15) {
    g_note_stack_n = 0; g_held_count = 0;
  memset(seq_note, 0, sizeof(seq_note)); memset(seq_gate, 0, sizeof(seq_gate));
    for (uint8_t p = 0; p < PARAM_COUNT; p++) for (uint8_t i = 0; i < SEQ_MAX_STEPS; i++) seq_motion[p][i] = SEQ_MOTION_OFF;
  } else if (d[2] == 0x16 && n >= 4) {
    seq_ext_clock = (d[3] & 1) != 0;
  }
}

/* Send note off for every held note. Used for panic and disconnect. */
static void release_all_notes(void) {
  for (uint8_t i = 0; i < g_note_stack_n; i++) {
    (void)nts1_panel_note_off(&g_panel, g_note_stack[i]);
  }
  g_note_stack_n = 0;
  g_held_count = 0;
  for (uint8_t i = 0; i < 128; ++i) { g_held_until[i] = 0; g_off_due[i] = 0; g_pending_on[i] = 0; }
}
static void note_stack_remove(uint8_t note) {
  for (uint8_t i = 0; i < g_note_stack_n; i++) {
    if (g_note_stack[i] == note) {
      for (uint8_t j = i; j + 1u < g_note_stack_n; j++) g_note_stack[j] = g_note_stack[j + 1u];
      g_note_stack_n--;
      if (g_held_count) g_held_count--;
      return;
    }
  }
}
static void release_panel_note(uint8_t note) {
  int pos = -1;
  for (uint8_t i = 0; i < g_note_stack_n; i++) if (g_note_stack[i] == note) pos = (int)i;
  if (pos < 0) { g_held_until[note] = 0; g_off_due[note] = 0; return; }
  bool was_top = (pos == (int)g_note_stack_n - 1);
  note_stack_remove(note);
  g_held_until[note] = 0; g_off_due[note] = 0;
  (void)nts1_panel_note_off(&g_panel, note);
  if (was_top && g_note_stack_n > 0u) {
    uint8_t prev = g_note_stack[g_note_stack_n - 1u];
    (void)nts1_panel_note_off(&g_panel, prev);
    (void)nts1_panel_note_on(&g_panel, prev, g_note_vel[prev]);
  }
}
/* Map CC 16..20 to the rows on the current LCD parameter page. */
static void handle_cc(uint8_t cc, uint8_t val) {
  if (cc < 16u || cc >= 16u + PAGE_SIZE) return;
  if (g_page >= g_lcd_pages || g_page == g_summary_page) return;
  uint8_t row = (uint8_t)(cc - 16u);
  if (row >= g_lcd_rows[g_page]) return;
  uint8_t idx = g_lcd_items[g_page][row];
  if (idx >= PARAM_COUNT) return;
  uint16_t v = ((uint16_t)val * 1023u + 63u) / 127u;
  g_params[idx].value = v; g_params[idx].known = true;
  g_dirty = true; g_page_dirty = true;
  send_param(g_params[idx].id, g_params[idx].sub, v);
}
/* Parse MIDI bytes, queue notes and handle CC and SysEx. */
static void midi_byte(uint8_t b) {
  if (b == 0xF0) { g_in_sysex = true; g_sysex_len = 0; return; }
  if (g_in_sysex) {
    if (b == 0xF7) { g_in_sysex = false; sysex_handle(g_sysex, g_sysex_len); return; }
    if (b < 0x80 && g_sysex_len < sizeof(g_sysex)) g_sysex[g_sysex_len++] = b;
    else if (b >= 0x80) g_in_sysex = false;
    return;
  }
  if (b & 0x80) {
    if (b >= 0xF8) return;
    if (b >= 0xF0) { g_midi_status = 0; g_midi_count = 0; return; }
    g_midi_status = b; g_midi_count = 0; return;
  }
  if (!g_midi_status) return;
  if (g_midi_count < 2) g_midi_data[g_midi_count++] = b;
  uint8_t type = g_midi_status & 0xF0u;
  uint8_t need = (type == 0xC0 || type == 0xD0) ? 1u : 2u;
  if (g_midi_count < need) return;
  if (type == 0x90) {
    uint8_t note = g_midi_data[0] & 0x7F;
    g_last_note_ms = millis();
    if (g_midi_data[1] == 0) { if (g_held_until[note]) g_off_due[note] = millis() + 60u; }
    else {
      g_note_vel[note] = g_midi_data[1];
      g_pending_on[note] = g_midi_data[1]; g_held_until[note] = millis() + 20000u; g_off_due[note] = 0;

    }
  } else if (type == 0x80) {
    uint8_t note = g_midi_data[0] & 0x7F;
    g_last_note_ms = millis();
    if (g_held_until[note]) g_off_due[note] = millis() + 60u;
  } else if (type == 0xB0) {
    g_last_note_ms = millis();
    if (g_midi_data[0] == 120 || g_midi_data[0] == 123) release_all_notes();
    else handle_cc(g_midi_data[0], g_midi_data[1]);
  }
  g_midi_count = 0;
}
/* Drain BLE MIDI bytes. Each received byte defers display work. */
static void ble_poll(void) {
  int b;
  while ((b = g_midi.read()) != EOF) {
    g_last_note_ms = millis();
    midi_byte((uint8_t)b);
  }
}

static int find_param(uint8_t id, uint8_t sub) {
  for (uint8_t i = 0; i < PARAM_COUNT; ++i) if (g_params[i].id == id && g_params[i].sub == sub) return i;
  return -1;
}
/* Apply a value read from the NTS-1 panel link. */
static void update_param(uint8_t id, uint8_t sub, uint16_t v) {
  int idx = find_param(id, sub);
  if (idx >= 0) {
    if (idx >= (int)OSC_EDIT_BASE && v == 0x8000u) v = 0u;
    g_params[idx].value = v; g_params[idx].known = true; g_dirty = true;
  }
  for (uint8_t i = 0; i < UNIT_COUNT; ++i) {
    if (g_units[i].id == id && g_units[i].sub == sub) {
      bool changed = !g_units[i].known || g_units[i].value != v;
      g_units[i].value = v; g_units[i].known = true;
      if (changed) {
        uint8_t r[] = {0xF0,0x7D,0x01,0x44,i,(uint8_t)(v & 0x7F),0xF7};
        sysex_send(r, sizeof(r));
      }
    }
  }
  for (uint8_t t = 0; t < UNIT_TYPE_COUNT; t++) {
    if (id == g_unit_type_ids[t]) note_unit_type_change(t, (uint8_t)v);
  }
}
static void cb_note_off(void *, uint8_t) { g_last_panel_rx = millis(); }
static void cb_note_on(void *, uint8_t, uint8_t) { g_last_panel_rx = millis(); }
static void cb_tick(void *) { g_last_panel_rx = millis(); if (seq_running && seq_ext_clock) seq_advance(millis()); }
static void cb_ud(void *, const nts1_unit_desc_t *d) {
  g_last_panel_rx = millis();
  if (g_detect_state == 1u || g_detect_state == 2u) {
    g_detect_main = d->main_id; g_detect_got = true; return;
  }
  int type = -1;
  for (uint8_t i = 0; i < UNIT_TYPE_COUNT; i++) if (g_unit_type_ids[i] == d->main_id) type = i;
  int idx = d->sub_id;
  if (g_prio_pending && g_prio_wait) { type = g_prio_type; idx = g_prio_idx; }
  if (type >= 0 && type < UNIT_TYPE_COUNT && idx >= 0 && idx < MAX_UNITS) {
    clean_name(g_unit_names[type][idx], d->name, DESC_NAME_LEN + 1);
    g_unit_name_ok[type][idx] = 1;
    g_unit_param_count[type][idx] = d->param_count;
    if (type == 0) refresh_osc_slots();
    else { refresh_fx_edit_slots(); lcd_rebuild_pages(); }
    g_page_dirty = true; g_page_row = 0; g_page_clear = true;
    if (g_prio_pending && g_prio_wait && type == g_prio_type && idx == (int)g_prio_idx) g_unit_got = true;
  }
}
static void cb_ed(void *, const nts1_edit_param_desc_t *d) {
  g_last_panel_rx = millis();
  if (g_detect_state < 3u) return;
  int slot = find_param(d->main_id, d->sub_id);
  if (slot < 0 && d->main_id == NTS1_PARAM_OSC_EDIT && d->sub_id < OSC_EDIT_COUNT) {
    slot = d->sub_id < EDIT_PARAM_COUNT ? (int)(OSC_EDIT_BASE + d->sub_id) : (int)(PARAM_COUNT - (OSC_EDIT_COUNT - d->sub_id));
  }
  if (slot >= 0) {
    if (!(d->main_id == NTS1_PARAM_OSC_EDIT && osc_edit_name(d->sub_id) != nullptr)) {
      clean_name(g_params[slot].name, d->name, sizeof(g_params[slot].name));
    }
    g_param_edit_ok[slot] = 1;
    if (d->main_id == NTS1_PARAM_OSC_EDIT && d->sub_id < OSC_EDIT_COUNT) {
      g_edit_seen |= (uint16_t)(1u << d->sub_id);
    }
    g_page_dirty = true; g_page_row = 0; g_page_clear = true;
    lcd_rebuild_pages();
  }
}
static void cb_val(void *, const nts1_value_t *v) {
  g_last_panel_rx = millis();
  if (v->req_id == NTS1_TX_EV_REQ_UNIT_COUNT) {
    for (uint8_t t = 0; t < UNIT_TYPE_COUNT; t++) {
      if (g_unit_type_ids[t] == v->main_id && v->sub_id == 0x7Fu) {
        uint8_t c = (uint8_t)v->value;
        if (c > MAX_UNITS) c = MAX_UNITS;
        g_unit_counts[t] = c;
        g_count_gotmask |= (uint8_t)(1u << t);
      }
    }
    return;
  }
  update_param(v->main_id, v->sub_id, v->value);
}
static void cb_pc(void *, uint8_t id, uint8_t sub, uint16_t v) { g_last_panel_rx = millis(); update_param(id, sub, v); }
static void cb_pid(void *, uint8_t) {
  g_panel_ready = true;
  g_last_panel_rx = millis();
  panel_reset_scan(true);
}
static const nts1_panel_handlers_t HANDLERS = {cb_note_off,cb_note_on,cb_tick,cb_ud,cb_ed,cb_val,cb_pc,cb_pid};

/* Draw one display row. Page 0 lists selected units; other pages list parameters. */
static const uint8_t g_summary_order[6] = {0, 2, 1, 3, 4, 5};
static const char *g_summary_labels[6] = {"OSC", "FLT", "EG", "MOD", "DEL", "REV"};
static void draw_summary_row(uint8_t r) {
  uint8_t u = g_summary_order[r];
  int y = 42 + r * 26;
  g_tft.fillRect(0, y, 240, 20, ST77XX_BLACK);
  g_tft.setTextSize(2);
  g_tft.setTextColor(ST77XX_WHITE);
  g_tft.setCursor(4, y);
  g_tft.print(g_summary_labels[r]);
  const char *name = "--";
  if (g_units[u].known) {
    uint8_t v = (uint8_t)g_units[u].value;
    if (v < MAX_UNITS && g_unit_name_ok[u][v]) name = g_unit_names[u][v];
    else name = "?";
  }
  g_tft.setTextColor(ST77XX_GREEN);
  g_tft.setCursor(60, y);
  g_tft.print(name);
}
static void draw_page_row(uint8_t r) {
  if (g_page == g_summary_page) { draw_summary_row(r); return; }
  uint8_t idx = lcd_page_item(g_page, r);
  if (idx >= PARAM_COUNT) return;
  g_tft.fillRect(0, 50 + r * 30, 240, 20, ST77XX_BLACK);
  g_tft.setTextSize(2);
  g_tft.setTextColor(ST77XX_WHITE);
  g_tft.setCursor(4, 50 + r * 30);
  g_tft.print(lcd_label(idx));
  char buf[8];
  if (g_params[idx].known && g_params[idx].value != 0xFFFFu) snprintf(buf, sizeof(buf), "%4u", g_params[idx].value);
  else snprintf(buf, sizeof(buf), " -- ");
  g_tft.setTextColor(ST77XX_GREEN);
  g_tft.setCursor(184, 50 + r * 30);
  g_tft.print(buf);
  g_shown[idx] = g_params[idx].known ? g_params[idx].value : 0xFFFFu;
  g_shown_valid[idx] = 1;
}
/* Draw the initial screen once during setup. */
static void draw_static(void) {
  g_tft.fillScreen(ST77XX_BLACK);
  g_tft.setTextSize(2);
  g_tft.setTextColor(ST77XX_YELLOW);
  g_tft.setCursor(4, 4); g_tft.print("NTS-1 CLUE");
  g_tft.setTextSize(1);
  g_tft.setCursor(4, 28);
  g_tft.setTextColor(g_ble_connected ? ST77XX_GREEN : ST77XX_ORANGE);
  g_tft.print(g_ble_connected ? "BLE CONNECTED " : "PAIR NTS1-CLUE");
  g_tft.setTextSize(1);
  g_tft.setTextColor(0x8410);
  g_tft.setCursor(4, 212);
  g_tft.print("A/B page "); g_tft.print(g_page + 1); g_tft.print("/"); g_tft.print(g_lcd_pages ? g_lcd_pages : 1);
  uint8_t rows = lcd_page_rows(g_page);
  for (uint8_t r = 0; r < rows; ++r) draw_page_row(r);
  g_page_dirty = false; g_dirty = false; g_status_dirty = false; g_page_row = 0; g_page_clear = false;
}
/* Update the BLE status line only. */
static void draw_status(void) {
  g_tft.fillRect(0, 26, 240, 12, ST77XX_BLACK);
  g_tft.setTextSize(1);
  g_tft.setTextColor(g_ble_connected ? ST77XX_GREEN : ST77XX_ORANGE);
  g_tft.setCursor(4, 28);
  g_tft.print(g_ble_connected ? "BLE CONNECTED " : "PAIR NTS1-CLUE");
}
/* Draw one changed numeric value cell. */
static void draw_value_row(uint8_t r) {
  if (g_page == g_summary_page) return;
  uint8_t idx = lcd_page_item(g_page, r);
  if (idx >= PARAM_COUNT) return;
  uint16_t v = g_params[idx].known ? g_params[idx].value : 0xFFFFu;
  if (g_shown_valid[idx] && g_shown[idx] == v) return;
  g_shown[idx] = v; g_shown_valid[idx] = 1;
  char buf[8];
  if (g_params[idx].known && g_params[idx].value != 0xFFFFu) snprintf(buf, sizeof(buf), "%4u", g_params[idx].value);
  else snprintf(buf, sizeof(buf), " -- ");
  g_tft.fillRect(180, 50 + r * 30, 60, 20, ST77XX_BLACK);
  g_tft.setTextSize(2);
  g_tft.setTextColor(ST77XX_GREEN);
  g_tft.setCursor(184, 50 + r * 30);
  g_tft.print(buf);
}
/* Update display slowly, only when MIDI and notes are idle.
 * Panel SPIS is paused around each draw to keep panel frames aligned. */
static void display_service(void) {
  if (g_held_count != 0u) return;
  if (g_midi.available()) return;
  uint32_t now = millis();
  if ((uint32_t)(now - g_last_note_ms) < 200u) return;
  static uint32_t last = 0;
  if ((uint32_t)(now - last) < 40u) return;
  last = now;
  if (g_status_dirty) { g_status_dirty = false; spis_pause(); draw_status(); spis_resume(); return; }
  if (g_page_dirty) {
    spis_pause();
    if (g_page_row == 0) {
      if (g_page_clear) {
        g_tft.fillRect(0, 40, 240, 166, ST77XX_BLACK);
        g_page_clear = false;
      }
      g_tft.setTextSize(1); g_tft.setTextColor(0x8410);
      g_tft.fillRect(0, 208, 240, 16, ST77XX_BLACK);
      g_tft.setCursor(4, 212);
      g_tft.print("A/B page "); g_tft.print(g_page + 1); g_tft.print("/"); g_tft.print(g_lcd_pages ? g_lcd_pages : 1);
    }
    uint8_t rows = lcd_page_rows(g_page);
    if (g_page_row < rows) {
      if (g_page == g_summary_page) draw_summary_row(g_page_row);
      else {
        uint8_t idx = lcd_page_item(g_page, g_page_row);
        if (idx < PARAM_COUNT) { g_shown_valid[idx] = 0; draw_page_row(g_page_row); }
      }
      g_page_row++;
    } else { g_page_row = 0; g_page_dirty = false; }
    spis_resume();
    return;
  }
  if (!g_dirty) return;
  if (g_page == g_summary_page) { g_dirty = false; return; }
  for (uint8_t r = 0; r < lcd_page_rows(g_page); ++r) {
    uint8_t idx = lcd_page_item(g_page, r);
    if (idx >= PARAM_COUNT) continue;
    uint16_t v = g_params[idx].known ? g_params[idx].value : 0xFFFFu;
    if (!g_shown_valid[idx] || g_shown[idx] != v) {
      spis_pause();
      draw_value_row(r);
      spis_resume();
      return; /* one cell per loop */
    }
  }
  g_dirty = false;
}

static void display_init(void) {
  g_tft.init(240, 240);
  g_tft.setRotation(1);
  pinMode(PIN_TFT_LITE, OUTPUT);
  digitalWrite(PIN_TFT_LITE, HIGH);
  g_tft.fillScreen(ST77XX_BLACK);
}
/* Start BLE MIDI with enough notification buffers for SysEx replies. */
/* Request descriptors one at a time; replies are matched by descriptor IDs. */
static void apply_variant(bool mk2) {
  if (mk2) {
    g_unit_type_ids[4] = 0x17; g_unit_type_ids[5] = 0x1c;
    g_units[4].id = 0x17; g_units[5].id = 0x1c;
    g_params[14].id = 24; g_params[15].id = 25; g_params[16].id = 26;
    g_params[17].id = 29; g_params[18].id = 30; g_params[19].id = 31;
    nts1_panel_set_variant(&g_panel, NTS1_VARIANT_MK2);
  } else {
    nts1_panel_set_variant(&g_panel, NTS1_VARIANT_MK1);
  }
  for (uint8_t i = 0; i < UNIT_TYPE_COUNT; i++) g_last_type[i] = 0xFF;
  memset(g_unit_counts, 0, sizeof(g_unit_counts));
  memset(g_unit_req, 0, sizeof(g_unit_req));
  g_count_gotmask = 0; g_count_reqmask = 0; g_count_round = 0;
  g_count_wait = false; g_unit_round = 0; g_unit_wait = false;
  g_units_scanned = false;
  g_desc_phase = 0;
  start_edit_scan();
  refresh_osc_slots();
}
static void clean_name(char *dst, const char *src, size_t cap) {
  size_t n = 0;
  while (n + 1u < cap && src[n]) { dst[n] = src[n]; n++; }
  while (n > 0u && dst[n - 1u] == ' ') n--;
  dst[n] = 0;
  int sp = -1;
  for (size_t i = 0; i < n; i++) if (dst[i] == ' ') sp = (int)i;
  if (sp > 0) {
    const char *suf = dst + sp + 1;
    size_t slen = n - (size_t)sp - 1u;
    if (slen >= 1u && slen <= 3u) {
      size_t pi = 0; bool ok = true;
      for (size_t j = 0; j < slen; j++) {
        while (pi < (size_t)sp && dst[pi] == ' ') pi++;
        if (pi >= (size_t)sp) { ok = false; break; }
        char a = suf[j]; if (a >= 'a' && a <= 'z') a = (char)(a - 32);
        char b = dst[pi]; if (b >= 'a' && b <= 'z') b = (char)(b - 32);
        if (a != b) { ok = false; break; }
        pi++;
      }
      if (ok) { while (sp > 0 && dst[sp - 1] == ' ') sp--; dst[sp] = 0; }
    }
  }
}

static uint16_t panel_tx_free(void) {
  const uint16_t h = g_panel.tx_head, t = g_panel.tx_tail;
  const uint16_t used = (t >= h) ? (uint16_t)(t - h) : (uint16_t)(NTS1_PANEL_TX_CAP - h + t);
  return (uint16_t)(NTS1_PANEL_TX_CAP - 1u - used);
}

static void start_edit_scan(void) {
  g_edit_req = 0; g_edit_seen = 0; g_edit_round = 0;
  g_edit_i = 0; g_edit_failed = 0; g_edit_try = 0;
  g_edit_wait = false; g_edit_dirty = false;
}
static uint8_t edit_expected(void) {
  return OSC_EDIT_COUNT;
}
static uint8_t osc_edit_slot(uint8_t i) {
  return i < EDIT_PARAM_COUNT ? (uint8_t)(OSC_EDIT_BASE + i) : (uint8_t)(PARAM_COUNT - (OSC_EDIT_COUNT - i));
}
static void refresh_fx_edit_slots(void) {
  static const uint8_t unit_ids[3] = {3, 4, 5};
  static const uint8_t bases[3] = {MOD_EDIT_BASE, DEL_EDIT_BASE, REV_EDIT_BASE};
  static const uint8_t fixed_first[3] = {12, 14, 17};
  static const uint8_t fixed_counts[3] = {2, 3, 3};
  for (uint8_t k = 0; k < 3u; k++) {
    uint8_t ti = unit_ids[k], base = bases[k];
    bool on = g_units[ti].known && g_units[ti].value != 0 && strcmp(lcd_unit_name(ti), "OFF") != 0;
    uint8_t count = 0;
    const UnitParamNames *meta = on ? unit_meta(ti, g_unit_params, UNIT_PARAM_NAMES_COUNT) : nullptr;
    if (meta) count = meta->count;
    else if (on && g_units[ti].known && g_units[ti].value < MAX_UNITS) {
      count = g_unit_param_count[ti][(uint8_t)g_units[ti].value];
    }
    uint8_t fc = fixed_counts[k];
    for (uint8_t i = 0; i < fc; i++) {
      uint8_t slot = (uint8_t)(fixed_first[k] + i);
      const char *n = meta && i < meta->count ? meta->names[i] : nullptr;
      if (on && n && n[0]) {
        snprintf(g_params[slot].name, sizeof(g_params[slot].name), "%s", n);
        g_param_edit_ok[slot] = 1;
      } else {
        g_param_edit_ok[slot] = on ? 1 : 0;
      }
    }
    uint8_t edits = count > fc ? (uint8_t)(count - fc) : 0u;
    if (edits > EDIT_PARAM_COUNT) edits = EDIT_PARAM_COUNT;
    for (uint8_t i = 0; i < EDIT_PARAM_COUNT; i++) {
      if (on && i < edits) {
        const char *n = meta ? meta->names[fc + i] : nullptr;
        if (n && n[0]) snprintf(g_params[base + i].name, sizeof(g_params[base + i].name), "%s", n);
        else snprintf(g_params[base + i].name, sizeof(g_params[base + i].name), "EDIT %u", (unsigned)(i + 1u));
        g_param_edit_ok[base + i] = 1;
      } else {
        g_param_edit_ok[base + i] = 0;
      }
    }
  }
}

static void detect_variant_done(bool mk2) {
  apply_variant(mk2);
  g_detect_state = 3u;
}
static void detect_service(uint32_t now) {
  if (g_detect_state == 3u) return;
  if (g_detect_state == 0u) {
    if (now < 200u) return;
    g_detect_got = false;
    if (nts1_panel_request_unit_desc(&g_panel, 0x17u, 4u)) {
      g_detect_state = 1u; g_detect_t = now;
    }
    return;
  }
  if (g_detect_state == 1u) {
    if (g_detect_got) {
      if (g_detect_main == 0x17u || g_detect_main == 0x1cu) { detect_variant_done(true); return; }
      if (g_detect_main == 0x18u || g_detect_main == 0x1eu) { detect_variant_done(false); return; }
      if (++g_detect_tries < 3u) { g_detect_state = 0u; return; }
      detect_variant_done(false); return;
    }
    if ((uint32_t)(now - g_detect_t) >= 300u) {
      g_detect_got = false;
      if (nts1_panel_request_unit_desc(&g_panel, 0x18u, 4u)) {
        g_detect_state = 2u; g_detect_t = now;
      }
    }
    return;
  }
  if (g_detect_state == 2u) {
    if (g_detect_got) {
      if (g_detect_main == 0x17u || g_detect_main == 0x1cu) { detect_variant_done(true); return; }
      if (g_detect_main == 0x18u || g_detect_main == 0x1eu) { detect_variant_done(false); return; }
      if (++g_detect_tries < 3u) { g_detect_state = 0u; return; }
      detect_variant_done(false); return;
    }
    if ((uint32_t)(now - g_detect_t) >= 300u) {
      if (++g_detect_tries < 3u) g_detect_state = 0u;
      else detect_variant_done(false);
    }
  }
}

static void desc_service(uint32_t now) {
  if (!g_panel_ready && now > 1000u) g_panel_ready = true;
  if (!g_panel_ready) return;
  if (g_detect_state < 3u) { detect_service(now); return; }
  if (g_prio_pending) {
    if (g_prio_wait) {
      if (g_unit_got) { g_prio_wait = false; g_unit_got = false; g_prio_pending = false; }
      else if ((uint32_t)(now - g_prio_last) >= 120u) {
        g_prio_wait = false; g_unit_got = false;
        if (g_prio_retry) g_prio_retry--; else g_prio_pending = false;
      } else return;
    }
    if (g_prio_pending) {
      if (nts1_panel_request_unit_desc(&g_panel, g_unit_type_ids[g_prio_type], g_prio_idx)) {
        g_prio_wait = true; g_prio_last = now; g_unit_got = false;
      }
      return;
    }
  }
  if (g_desc_phase == 0u) {
    while (g_count_reqmask != 0x3Fu && panel_tx_free() >= 8u) {
      uint8_t t = 0; while (t < UNIT_TYPE_COUNT && (g_count_reqmask & (1u << t))) t++;
      if (t >= UNIT_TYPE_COUNT) break;
      if (!nts1_panel_request_unit_count(&g_panel, g_unit_type_ids[t])) break;
      g_count_reqmask |= (uint8_t)(1u << t);
    }
    if (g_count_gotmask == 0x3Fu) {
      g_desc_phase = 1u; g_unit_round = 0; g_unit_wait = false;
      memset(g_unit_req, 0, sizeof(g_unit_req));
    } else if (g_count_reqmask == 0x3Fu) {
      if (!g_count_wait) { g_count_wait = true; g_count_t = now; }
      else if ((uint32_t)(now - g_count_t) >= 150u) {
        g_count_wait = false;
        if (++g_count_round < 4u) g_count_reqmask = (uint8_t)(~g_count_gotmask & 0x3Fu);
        else {
          for (uint8_t t = 0; t < UNIT_TYPE_COUNT; t++) if (!g_unit_counts[t]) g_unit_counts[t] = MAX_UNITS;
          g_desc_phase = 1u; g_unit_round = 0; g_unit_wait = false;
        }
      }
    }
    return;
  }
  if (g_desc_phase == 1u) {
    bool all = true;
    while (panel_tx_free() >= 8u) {
      bool sent = false;
      for (uint8_t t = 0; t < UNIT_TYPE_COUNT && !sent; t++) {
        uint8_t lim = g_unit_counts[t];
        if (lim == 0u || lim > MAX_UNITS) lim = MAX_UNITS;
        for (uint8_t i = 0; i < lim; i++) {
          if (g_unit_name_ok[t][i] || (g_unit_req[t] & (1ul << i))) continue;
          if (nts1_panel_request_unit_desc(&g_panel, g_unit_type_ids[t], i)) {
            g_unit_req[t] |= (1ul << i);
            sent = true;
          }
          break;
        }
      }
      if (!sent) break;
    }
    for (uint8_t t = 0; t < UNIT_TYPE_COUNT && all; t++) {
      uint8_t lim = g_unit_counts[t];
      if (lim == 0u || lim > MAX_UNITS) lim = MAX_UNITS;
      for (uint8_t i = 0; i < lim; i++) if (!g_unit_name_ok[t][i]) { all = false; break; }
    }
    if (all) {
      g_units_scanned = true;
      refresh_fx_edit_slots();
      g_page_dirty = true; g_page_row = 0;
      g_desc_phase = 2u;
      start_edit_scan();
      return;
    }
    bool all_req = true;
    for (uint8_t t = 0; t < UNIT_TYPE_COUNT && all_req; t++) {
      uint8_t lim = g_unit_counts[t];
      if (lim == 0u || lim > MAX_UNITS) lim = MAX_UNITS;
      for (uint8_t i = 0; i < lim; i++) {
        if (!g_unit_name_ok[t][i] && !(g_unit_req[t] & (1ul << i))) { all_req = false; break; }
      }
    }
    if (all_req) {
      if (!g_unit_wait) { g_unit_wait = true; g_unit_t = now; }
      else if ((uint32_t)(now - g_unit_t) >= 150u) {
        g_unit_wait = false;
        if (++g_unit_round < 4u) {
          for (uint8_t t = 0; t < UNIT_TYPE_COUNT; t++) g_unit_req[t] = 0;
        } else {
          g_units_scanned = true;
          refresh_fx_edit_slots();
          g_page_dirty = true; g_page_row = 0;
          g_desc_phase = 2u;
          start_edit_scan();
        }
      }
    }
    return;
  }
  if (g_desc_phase == 2u) {
    uint8_t expect = edit_expected();
    if (expect == 0u) expect = OSC_EDIT_COUNT;
    uint16_t mask = (uint16_t)((1u << expect) - 1u);
    if ((g_edit_seen & mask) == mask) {
      for (uint8_t i = 0; i < OSC_EDIT_COUNT; i++) {
        if (i >= expect || !(g_edit_seen & (1u << i))) g_param_edit_ok[osc_edit_slot(i)] = 0;
      }
      if (g_edit_dirty) { g_edit_dirty = false; start_edit_scan(); }
      else g_desc_phase = 3u;
      return;
    }
    if (g_edit_wait) {
      if (g_edit_seen & (1u << g_edit_i)) {
        g_edit_wait = false; g_edit_try = 0;
      } else if ((uint32_t)(now - g_edit_t) >= 150u) {
        g_edit_wait = false;
        if (++g_edit_try >= 2u) { g_edit_failed |= (uint16_t)(1u << g_edit_i); g_edit_try = 0; }
      } else return;
    }
    uint16_t done = (uint16_t)(g_edit_seen | g_edit_failed);
    uint8_t i = 0; while (i < expect && (done & (1u << i))) i++;
    if (i >= expect) {
      for (uint8_t j = 0; j < OSC_EDIT_COUNT; j++) {
        if (j >= expect || !(g_edit_seen & (1u << j))) g_param_edit_ok[osc_edit_slot(j)] = 0;
      }
      if (g_edit_dirty) { g_edit_dirty = false; start_edit_scan(); }
      else g_desc_phase = 3u;
      return;
    }
    if (nts1_panel_request_edit_param_desc(&g_panel, i)) {
      g_edit_i = i; g_edit_wait = true; g_edit_t = now;
    }
    return;
  }

}

static void seq_advance(uint32_t now) {
  uint32_t interval = 60000u / (uint32_t)seq_bpm / 4u;
  if (interval < 10u) interval = 10u;
  if (seq_note_active && (int32_t)(now - seq_off_ms) >= 0) {
    seq_note_active = false;
    (void)nts1_panel_note_off(&g_panel, seq_active_note);
  }
  uint8_t step = seq_pos;
  for (uint8_t p = 0; p < PARAM_COUNT; p++) {
    uint16_t v = seq_motion[p][step];
    if (v == SEQ_MOTION_OFF) continue;
    if (p >= 20u && !g_param_edit_ok[p]) continue;
    if (v > 1023u) v = 1023u;
    g_params[p].value = v; g_params[p].known = true; g_dirty = true;
    send_param(g_params[p].id, g_params[p].sub, v);
  }
  if (seq_gate[step] && seq_note[step] != 0u) {
    uint8_t n = seq_note[step], vel = seq_vel[step];
    if (vel == 0u) vel = 100u;
    seq_note_active = true; seq_active_note = n;
    seq_off_ms = now + (seq_ext_clock ? 50u : interval / 2u);
    (void)nts1_panel_note_on(&g_panel, n, vel);
  }
  seq_pos++;
  if (seq_pos >= seq_len) seq_pos = 0;
  seq_next_ms = now + interval;
}
static void seq_service(uint32_t now) {
  if (seq_running && !seq_ext_clock && (int32_t)(now - seq_next_ms) >= 0) {
    seq_advance(now);
  }
  if (seq_note_active && (int32_t)(now - seq_off_ms) >= 0) {
    seq_note_active = false;
    (void)nts1_panel_note_off(&g_panel, seq_active_note);
  }
}

static void ble_init(void) {
  Bluefruit.configPrphConn(BLE_GATT_ATT_MTU_DEFAULT, BLE_GAP_EVENT_LENGTH_DEFAULT, 128, 1);
  Bluefruit.begin();
  Bluefruit.setName("NTS1-CLUE");
  Bluefruit.autoConnLed(false);
  g_dis.setManufacturer("Custom"); g_dis.setModel("NTS-1 CLUE"); g_dis.begin();
  (void)g_midi.begin();
  Bluefruit.Advertising.addFlags(BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE);
  Bluefruit.Advertising.addTxPower();
  Bluefruit.Advertising.addService(g_midi);
  Bluefruit.ScanResponse.addName();
  Bluefruit.Advertising.restartOnDisconnect(true);
  Bluefruit.Advertising.setInterval(32, 244);
  Bluefruit.Advertising.setFastTimeout(30);
  Bluefruit.Advertising.start(0);
}

/* Initialize buttons, display, panel protocol, SPIS and BLE. */
void setup() {
  pinMode(BUTTON_A, INPUT_PULLUP);
  pinMode(BUTTON_B, INPUT_PULLUP);
  display_init();
  for (uint8_t i = 0; i < UNIT_TYPE_COUNT; i++) g_last_type[i] = 0xFF;
  g_note_stack_n = 0; g_held_count = 0;
  memset(seq_note, 0, sizeof(seq_note)); memset(seq_gate, 0, sizeof(seq_gate));
  for (uint8_t p = 0; p < PARAM_COUNT; p++) for (uint8_t i = 0; i < SEQ_MAX_STEPS; i++) seq_motion[p][i] = SEQ_MOTION_OFF;
  nts1_panel_init(&g_panel, &HANDLERS, nullptr);
  spis_init();
  ble_init();
  spis_resume();
  lcd_rebuild_pages();
  g_last_panel_rx = millis();
  draw_static();
}

/* Main loop. MIDI and panel traffic run before display updates. */
void loop() {
  /* MIDI first: drain BLE MIDI and release panel TX before any display work. */
  ble_poll();
  uint32_t now = millis();
  for (uint8_t i = 0; i < 128; ++i) {
    if (g_pending_on[i]) {
      uint8_t vel = g_pending_on[i]; g_pending_on[i] = 0;
      bool found = false;
      for (uint8_t j = 0; j < g_note_stack_n; j++) if (g_note_stack[j] == i) found = true;
      if (found) { note_stack_remove(i); (void)nts1_panel_note_off(&g_panel, i); }
      if (g_presence_low) { NRF_P0->OUTSET = (1UL << NRF_DETECT_PIN); g_presence_low = false; }
      if (g_note_stack_n < 128u) { g_note_stack[g_note_stack_n++] = i; g_held_count++; }
      (void)nts1_panel_note_on(&g_panel, i, vel);
    }
    if (g_off_due[i] && (int32_t)(now - g_off_due[i]) >= 0) {
      release_panel_note(i);
    } else if (g_held_until[i] && !g_off_due[i] && (int32_t)(now - g_held_until[i]) >= 0) {
      release_panel_note(i);
    }
  }
  seq_service(now);
  presence_service(now);
  spis_service();
  if (!g_active) spis_resume();
  nts1_panel_poll(&g_panel);
  uint32_t rx_age = millis() - g_last_panel_rx;
  if ((int32_t)rx_age >= 3000) {
    g_last_panel_rx = millis();
    panel_reset_scan(false);
    spis_pause();
    spis_resume();
  }
  if (!g_presence_low) desc_service(now);

  static bool a_down, b_down;
  bool a = digitalRead(BUTTON_A) == LOW, b = digitalRead(BUTTON_B) == LOW;
  uint8_t pages = g_lcd_pages ? g_lcd_pages : 1u;
  if (a && !a_down) { g_page = (uint8_t)((g_page + pages - 1u) % pages); g_page_dirty = true; g_page_row = 0; g_page_clear = true; g_dirty = true; }
  if (b && !b_down) { g_page = (uint8_t)((g_page + 1u) % pages); g_page_dirty = true; g_page_row = 0; g_page_clear = true; g_dirty = true; }
  a_down = a; b_down = b;

  static uint32_t last_type_req = 0;
  static uint8_t type_req = 0;
  if (!g_presence_low && (uint32_t)(now - last_type_req) >= 200u) {
    last_type_req = now;
    (void)nts1_panel_request_value(&g_panel, g_units[type_req].id, g_units[type_req].sub);
    type_req = (uint8_t)((type_req + 1u) % UNIT_COUNT);
  }
  static uint32_t last_req = 0;
  static uint8_t req = 0, osc_req = 0;
  if (!g_presence_low && (uint32_t)(now - last_req) >= 300u) {
    last_req = now;
    if (req < 20u) {
      (void)nts1_panel_request_value(&g_panel, g_params[req].id, g_params[req].sub);
    } else {
      uint8_t u = (uint8_t)(req - 20u);
      (void)nts1_panel_request_value(&g_panel, g_units[u].id, g_units[u].sub);
    }
    req = (uint8_t)((req + 1u) % (20u + UNIT_COUNT));
    if (g_units[0].known && g_units[0].value != 0 && strcmp(lcd_unit_name(0), "OFF") != 0) {
      uint8_t count = osc_param_count();
      uint8_t edits = count > 2u ? (uint8_t)(count - 2u) : 0u;
      if (edits > OSC_EDIT_COUNT) edits = OSC_EDIT_COUNT;
      for (uint8_t n = 0; n < OSC_EDIT_COUNT; n++) {
        uint8_t sub = osc_req;
        osc_req = (uint8_t)((osc_req + 1u) % OSC_EDIT_COUNT);
        if (sub < edits) {
          (void)nts1_panel_request_value(&g_panel, NTS1_PARAM_OSC_EDIT, sub);
          break;
        }
      }
    }
  }
  bool conn = Bluefruit.connected();
  if (conn != g_ble_connected) { if (!conn) release_all_notes(); g_ble_connected = conn; g_status_dirty = true; }
  display_service();
}
