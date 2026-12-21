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
#define PARAM_COUNT 26u
#define UNIT_COUNT 6u
#define PAGE_SIZE 5u
#define PAGE_COUNT 6u

struct Param { char name[16]; uint8_t id; uint8_t sub; uint16_t value; bool known; };
static Param g_params[PARAM_COUNT] = {
  {"OSC SHAPE", NTS1_PARAM_OSC_SHAPE, 0x0F, 0, false},
  {"OSC SHIFT", NTS1_PARAM_OSC_SHIFT_SHAPE, 0x0F, 0, false},
  {"OSC LFO RATE", NTS1_PARAM_OSC_LFO_RATE, 0x0F, 0, false},
  {"OSC LFO DEPTH", NTS1_PARAM_OSC_LFO_DEPTH, 0x0F, 0, false},
  {"FILT CUTOFF", NTS1_PARAM_FILT_CUTOFF, 0x0F, 0, false},
  {"FILT PEAK", NTS1_PARAM_FILT_PEAK, 0x0F, 0, false},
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
static uint8_t g_sysex[64];
static uint8_t g_sysex_len;
static bool g_in_sysex;
static uint8_t g_midi_status;
static uint8_t g_midi_data[2];
static uint8_t g_midi_count;
static uint32_t g_held_until[128];
static uint8_t g_held_count;
static uint32_t g_off_due[128];
static uint8_t g_pending_on[128];
static uint32_t g_last_note_ms;
static bool g_ble_connected;
static bool g_dirty = true;
static bool g_page_dirty = true;
static uint8_t g_page_row = 0;
static bool g_status_dirty = true;
#define UNIT_TYPE_COUNT 6
#define MAX_UNITS 16
#define EDIT_PARAM_COUNT 6
#define DESC_NAME_LEN 13
static const uint8_t g_unit_type_ids[UNIT_TYPE_COUNT] = {0, 6, 12, 18, 24, 30};
static char g_unit_names[UNIT_TYPE_COUNT][MAX_UNITS][DESC_NAME_LEN + 1];
static uint8_t g_unit_name_ok[UNIT_TYPE_COUNT][MAX_UNITS];
static uint8_t g_unit_param_count[UNIT_TYPE_COUNT][MAX_UNITS];
static uint8_t g_param_edit_ok[PARAM_COUNT];
static uint8_t g_desc_phase, g_desc_type, g_desc_idx;
static bool g_desc_wait, g_unit_got, g_edit_got;
static uint32_t g_desc_last;
static uint8_t g_last_type[UNIT_TYPE_COUNT];
static bool g_desc_single_type;
static void note_unit_type_change(uint8_t ti, uint8_t v) {
  if (ti >= UNIT_TYPE_COUNT || g_last_type[ti] == v) return;
  g_last_type[ti] = v;
  if (g_desc_phase >= 1) {
    for (uint8_t i = 0; i < PARAM_COUNT; i++) g_param_edit_ok[i] = 0;
    g_desc_phase = 1; g_desc_type = ti; g_desc_idx = 0; g_desc_single_type = true;
    g_desc_wait = false; g_unit_got = false; g_edit_got = false;
  }
}
static bool g_panel_ready;
static uint16_t g_shown[PARAM_COUNT];
static uint8_t g_shown_valid[PARAM_COUNT];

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
  delayMicroseconds(100);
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

/* Stage queued panel frames in TX and assert PANEL_ACK. */
static void spis_resume(void) {
  if (g_active) return;
  csn_write(true);
  size_t staged = g_tx_len;
  if (staged > 32) staged = 32;
  while (staged < 32) {
    uint16_t h = g_panel.tx_head, t = g_panel.tx_tail;
    size_t pending = (t >= h) ? (size_t)(t - h) : (size_t)(NTS1_PANEL_TX_CAP - h + t);
    if (!pending) break;
    g_tx[staged++] = nts1_panel_tx_byte(&g_panel);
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
/* Handle 7D 01 SysEx commands: ping, read all, set parameter, set unit. */
static void send_descriptors(uint8_t start) {
  uint8_t r[72];
  size_t k = 0;
  r[k++] = 0xF0; r[k++] = 0x7D; r[k++] = 0x01; r[k++] = 0x45;
  size_t next_pos_idx = k; r[k++] = 0;
  size_t count_idx = k; r[k++] = 0;
  const uint16_t unit_total = (uint16_t)(UNIT_TYPE_COUNT * MAX_UNITS);
  const uint16_t total = (uint16_t)(unit_total + PARAM_COUNT);
  uint16_t pos = start;
  uint8_t count = 0;
  while (pos < total && count < 2u) {
    uint8_t kind = 0, a = 0, b = 0, c = 0;
    const char *name = nullptr;
    if (pos < unit_total) {
      a = (uint8_t)(pos / MAX_UNITS); b = (uint8_t)(pos % MAX_UNITS);
      if (g_unit_name_ok[a][b]) { name = g_unit_names[a][b]; c = g_unit_param_count[a][b]; }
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
  r[next_pos_idx] = (uint8_t)pos;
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
    uint8_t r[96];
    size_t k = 0;
    r[k++] = 0xF0; r[k++] = 0x7D; r[k++] = 0x01; r[k++] = 0x42;
    r[k++] = g_panel.panel_id; r[k++] = PARAM_COUNT + UNIT_COUNT;
    for (size_t i = 0; i < PARAM_COUNT; ++i) { uint16_t v = g_params[i].known ? g_params[i].value : 0; r[k++] = v & 0x7F; r[k++] = (v >> 7) & 0x7F; }
    for (size_t i = 0; i < UNIT_COUNT; ++i) { uint16_t v = g_units[i].known ? g_units[i].value : 0; r[k++] = v & 0x7F; r[k++] = (v >> 7) & 0x7F; }
    r[k++] = 0xF7;
    sysex_send(r, k);
  } else if (d[2] == 0x03 && n >= 6) {
    uint8_t idx = d[3] & 0x7F;
    uint16_t v = (d[4] & 0x7F) | ((uint16_t)(d[5] & 0x7F) << 7);
    if (idx < PARAM_COUNT) {
      g_params[idx].value = v; g_params[idx].known = true; g_dirty = true;
      (void)nts1_panel_param_change(&g_panel, g_params[idx].id, g_params[idx].sub, v);
      uint8_t r[] = {0xF0,0x7D,0x01,0x43,idx,0xF7}; sysex_send(r, sizeof(r));
    }
  } else if (d[2] == 0x04 && n >= 5) {
    uint8_t u = d[3] & 0x7F, type = d[4] & 0x7F;
    if (u < UNIT_COUNT) {
      g_units[u].value = type; g_units[u].known = true;
      note_unit_type_change(u, type);
      (void)nts1_panel_param_change(&g_panel, g_units[u].id, g_units[u].sub, type);
      uint8_t r[] = {0xF0,0x7D,0x01,0x44,u,type,0xF7}; sysex_send(r, sizeof(r));
    }
  } else if (d[2] == 0x05 && n >= 4) {
    send_descriptors(d[3] & 0x7F);
  }
}

/* Send note off for every held note. Used for panic and disconnect. */
static void release_all_notes(void) {
  for (uint8_t i = 0; i < 128; ++i) {
    if (g_held_until[i]) { g_held_until[i] = 0; g_off_due[i] = 0; g_pending_on[i] = 0; if (g_held_count) g_held_count--; (void)nts1_panel_note_off(&g_panel, i); }
  }
}
/* Map CC 16..25 to the displayed NTS-1 parameters. */
static void handle_cc(uint8_t cc, uint8_t val) {
  for (uint8_t i = 0; i < 10; ++i) {
    if (CC_MAP[i][0] == cc) {
      uint8_t idx = CC_MAP[i][1];
      uint16_t v = ((uint16_t)val * 1023u + 63u) / 127u;
      g_params[idx].value = v; g_params[idx].known = true; g_dirty = true;
      (void)nts1_panel_param_change(&g_panel, g_params[idx].id, g_params[idx].sub, v);
      return;
    }
  }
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
      if (!g_held_until[note]) g_held_count++;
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
  if (idx >= 0) { g_params[idx].value = v; g_params[idx].known = true; g_dirty = true; }
  for (uint8_t t = 0; t < UNIT_TYPE_COUNT; t++) {
    if (id == g_unit_type_ids[t]) note_unit_type_change(t, (uint8_t)v);
  }
  for (uint8_t i = 0; i < UNIT_COUNT; ++i)
    if (g_units[i].id == id && g_units[i].sub == sub) { g_units[i].value = v; g_units[i].known = true; }
}
static void cb_note_off(void *, uint8_t) {}
static void cb_note_on(void *, uint8_t, uint8_t) {}
static void cb_tick(void *) {}
static void cb_ud(void *, const nts1_unit_desc_t *d) {
  int type = -1;
  for (uint8_t i = 0; i < UNIT_TYPE_COUNT; i++) if (g_unit_type_ids[i] == d->main_id) type = i;
  uint8_t idx = d->sub_id;
  if (type >= 0 && idx < MAX_UNITS) {
    uint8_t j = 0;
    while (j < DESC_NAME_LEN && d->name[j]) { g_unit_names[type][idx][j] = d->name[j]; j++; }
    g_unit_names[type][idx][j] = 0;
    g_unit_name_ok[type][idx] = 1;
    g_unit_param_count[type][idx] = d->param_count;
    if (g_desc_phase == 0 && g_desc_wait && type == g_desc_type && idx == g_desc_idx) g_unit_got = true;
  }
}
static void cb_ed(void *, const nts1_edit_param_desc_t *d) {
  int slot = find_param(d->main_id, d->sub_id);
  if (slot < 0) {
    for (uint8_t i = 0; i < PARAM_COUNT; i++) {
      if (g_params[i].id == d->main_id && g_params[i].sub == 0x0F) { slot = i; g_params[i].sub = d->sub_id; break; }
    }
  }
  if (slot < 0 && d->main_id == NTS1_PARAM_OSC_TYPE && d->sub_id < 6u) slot = find_param(NTS1_PARAM_OSC_EDIT, d->sub_id);
  if (slot < 0 && d->main_id == NTS1_PARAM_MOD_TYPE) {
    if (d->sub_id == 0) slot = 12; else if (d->sub_id == 1) slot = 13;
  }
  if (slot < 0 && d->main_id == NTS1_PARAM_DEL_TYPE) {
    if (d->sub_id == 0) slot = 14; else if (d->sub_id == 1) slot = 15; else if (d->sub_id == 2) slot = 16;
  }
  if (slot < 0 && d->main_id == NTS1_PARAM_REV_TYPE) {
    if (d->sub_id == 0) slot = 17; else if (d->sub_id == 1) slot = 18; else if (d->sub_id == 2) slot = 19;
  }
  if (slot < 0 && g_desc_phase == 1) {
    if (g_desc_type == 0 && g_desc_idx < 6) slot = 20 + g_desc_idx;
    else if (g_desc_type == 3 && g_desc_idx < 2) slot = 12 + g_desc_idx;
    else if (g_desc_type == 4 && g_desc_idx < 3) slot = 14 + g_desc_idx;
    else if (g_desc_type == 5 && g_desc_idx < 3) slot = 17 + g_desc_idx;
  }
  if (slot >= 0) {
    uint8_t j = 0;
    while (j < 15 && d->name[j]) { g_params[slot].name[j] = d->name[j]; j++; }
    g_params[slot].name[j] = 0;
    g_param_edit_ok[slot] = 1;
    g_page_dirty = true;
    g_page_row = 0;
    if (g_desc_phase == 1 && g_desc_wait) g_edit_got = true;
  }
}
static void cb_val(void *, const nts1_value_t *v) { update_param(v->main_id, v->sub_id, v->value); }
static void cb_pc(void *, uint8_t id, uint8_t sub, uint16_t v) { update_param(id, sub, v); }
static void cb_pid(void *, uint8_t) { g_page_dirty = true; g_panel_ready = true; g_desc_phase = 0; g_desc_type = 0; g_desc_idx = 0; g_desc_wait = false; g_unit_got = false; g_edit_got = false; }
static const nts1_panel_handlers_t HANDLERS = {cb_note_off,cb_note_on,cb_tick,cb_ud,cb_ed,cb_val,cb_pc,cb_pid};

/* Draw one parameter label and value row. */
static void draw_page_row(uint8_t r) {
  uint8_t idx = (uint8_t)(g_page * PAGE_SIZE + r);
  if (idx >= PARAM_COUNT) return;
  g_tft.fillRect(0, 50 + r * 30, 240, 20, ST77XX_BLACK);
  g_tft.setTextSize(2);
  g_tft.setTextColor(ST77XX_WHITE);
  g_tft.setCursor(4, 50 + r * 30);
  g_tft.print(g_params[idx].name);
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
  g_tft.print("A/B page "); g_tft.print(g_page + 1); g_tft.print("/"); g_tft.print(PAGE_COUNT);
  for (uint8_t r = 0; r < PAGE_SIZE; ++r) draw_page_row(r);
  g_page_dirty = false; g_dirty = false; g_status_dirty = false; g_page_row = 0;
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
  uint8_t idx = (uint8_t)(g_page * PAGE_SIZE + r);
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
      g_tft.setTextSize(1); g_tft.setTextColor(0x8410);
      g_tft.fillRect(0, 208, 240, 16, ST77XX_BLACK);
      g_tft.setCursor(4, 212);
      g_tft.print("A/B page "); g_tft.print(g_page + 1); g_tft.print("/"); g_tft.print(PAGE_COUNT);
    }
    if (g_page_row < PAGE_SIZE) {
      uint8_t idx = (uint8_t)(g_page * PAGE_SIZE + g_page_row);
      if (idx < PARAM_COUNT) { g_shown_valid[idx] = 0; draw_page_row(g_page_row); }
      g_page_row++;
    } else { g_page_row = 0; g_page_dirty = false; }
    spis_resume();
    return;
  }
  if (!g_dirty) return;
  for (uint8_t r = 0; r < PAGE_SIZE; ++r) {
    uint8_t idx = (uint8_t)(g_page * PAGE_SIZE + r);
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
static void desc_service(uint32_t now) {
  if (!g_panel_ready && now > 1000u) g_panel_ready = true;
  if (!g_panel_ready) return;
  if (g_desc_phase >= 2) return;
  if (g_desc_wait) {
    bool got = (g_desc_phase == 0) ? g_unit_got : g_edit_got;
    if (got || (uint32_t)(now - g_desc_last) >= 30u) {
      g_desc_wait = false; g_unit_got = false; g_edit_got = false;
      if (g_desc_phase == 0) {
        g_desc_type++;
        if (g_desc_type >= UNIT_TYPE_COUNT) {
          g_desc_type = 0; g_desc_idx++;
          if (g_desc_idx >= MAX_UNITS) { g_desc_phase = 1; g_desc_type = 0; g_desc_idx = 0; g_desc_single_type = false; }
        }
      } else {
        g_desc_idx++;
        if (g_desc_idx >= EDIT_PARAM_COUNT) {
          g_desc_idx = 0;
          if (g_desc_single_type) { g_desc_phase = 2; g_desc_type = 0; g_desc_single_type = false; return; }
          g_desc_type++;
          if (g_desc_type >= UNIT_TYPE_COUNT) { g_desc_phase = 2; g_desc_type = 0; g_desc_idx = 0; return; }
        }
      }
    } else return;
  }
  bool ok;
  if (g_desc_phase == 0) ok = nts1_panel_request_unit_desc(&g_panel, g_unit_type_ids[g_desc_type], g_desc_idx);
  else ok = nts1_panel_request_edit_param_desc_for(&g_panel, g_unit_type_ids[g_desc_type], g_desc_idx);
  if (ok) { g_desc_wait = true; g_unit_got = false; g_edit_got = false; g_desc_last = now; }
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
  nts1_panel_init(&g_panel, &HANDLERS, nullptr);
  spis_init();
  ble_init();
  spis_resume();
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
      (void)nts1_panel_note_on(&g_panel, i, vel);
    }
    if (g_off_due[i] && (int32_t)(now - g_off_due[i]) >= 0) {
      g_off_due[i] = 0;
      if (g_held_until[i]) { g_held_until[i] = 0; if (g_held_count) g_held_count--; }
      (void)nts1_panel_note_off(&g_panel, i);
    } else if (g_held_until[i] && !g_off_due[i] && (int32_t)(now - g_held_until[i]) >= 0) {
      g_held_until[i] = 0; if (g_held_count) g_held_count--;
      (void)nts1_panel_note_off(&g_panel, i);
    }
  }
  spis_service();
  if (!g_active) spis_resume();
  nts1_panel_poll(&g_panel);
  desc_service(now);

  static bool a_down, b_down;
  bool a = digitalRead(BUTTON_A) == LOW, b = digitalRead(BUTTON_B) == LOW;
  if (a && !a_down) { g_page = (g_page + PAGE_COUNT - 1) % PAGE_COUNT; g_page_dirty = true; g_page_row = 0; g_dirty = true; }
  if (b && !b_down) { g_page = (g_page + 1) % PAGE_COUNT; g_page_dirty = true; g_page_row = 0; g_dirty = true; }
  a_down = a; b_down = b;

  static uint32_t last_type_req = 0;
  static uint8_t type_req = 0;
  if ((uint32_t)(now - last_type_req) >= 200u) {
    last_type_req = now;
    (void)nts1_panel_request_value(&g_panel, g_units[type_req].id, g_units[type_req].sub);
    type_req = (uint8_t)((type_req + 1u) % UNIT_COUNT);
  }
  static uint32_t last_req = 0;
  static uint8_t req = 0;
  if ((uint32_t)(now - last_req) >= 300u) {
    last_req = now;
    if (req < PARAM_COUNT) {
      if (req < 20u || g_param_edit_ok[req]) (void)nts1_panel_request_value(&g_panel, g_params[req].id, g_params[req].sub);
    } else {
      (void)nts1_panel_request_value(&g_panel, g_units[req - PARAM_COUNT].id, g_units[req - PARAM_COUNT].sub);
    }
    req = (req + 1) % (PARAM_COUNT + UNIT_COUNT);
  }
  bool conn = Bluefruit.connected();
  if (conn != g_ble_connected) { if (!conn) release_all_notes(); g_ble_connected = conn; g_status_dirty = true; }
  display_service();
}
