#include <bluefruit.h>
#include <Adafruit_TinyUSB.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>
#include <nrf.h>
#include <nrf_gpio.h>
#include <nrf_spis.h>
#include <stdio.h>
#include <string.h>
#include "nts3_panel.h"

#define NRF_SCK_PIN 8u
#define NRF_MISO_PIN 6u
#define NRF_MOSI_PIN 26u
#define NRF_ACK_PIN 31u
#define NRF_DETECT_PIN 27u
#define NRF_CSN_PIN 3u
#define NRF_CSN_DRV_PIN 28u
#define SPIS_BLOCK 128u
#define SPIS_PAUSE_AT 64u

#define SLOT_COUNT 4u
#define PARAM_COUNT 8u
#define FIELD_COUNT 12u
#define SLOT_BASE(s) (uint8_t)(0x09u + (s) * 0x12u)
#define FIELD_MAIN_ID(s, f) (uint8_t)(SLOT_BASE(s) + (f))
#define MIN_ID(s) (uint8_t)(SLOT_BASE(s) + 0x0cu)
#define MAX_ID(s) (uint8_t)(SLOT_BASE(s) + 0x0du)
#define ASSIGN_ID(s) (uint8_t)(SLOT_BASE(s) + 0x0eu)
#define CURVE_ID(s) (uint8_t)(SLOT_BASE(s) + 0x0fu)
#define VALUE_ID(s) (uint8_t)(SLOT_BASE(s) + 0x10u)

struct Slot {
  uint16_t field[FIELD_COUNT];
  uint16_t pval[PARAM_COUNT];
  uint16_t pmin[PARAM_COUNT];
  uint16_t pmax[PARAM_COUNT];
  uint8_t passign[PARAM_COUNT];
  uint8_t pcurve[PARAM_COUNT];
  uint8_t known[FIELD_COUNT];
  uint8_t pknown[PARAM_COUNT];
  char pname[PARAM_COUNT][14];
  uint8_t pname_count;
  char fxname[14];
  uint8_t fxname_valid;
  uint8_t pmin_known[PARAM_COUNT];
  uint8_t pmax_known[PARAM_COUNT];
  uint8_t passign_known[PARAM_COUNT];
  uint8_t pcurve_known[PARAM_COUNT];
};
static Slot g_slots[SLOT_COUNT];

static Adafruit_ST7789 g_tft(&SPI1, PIN_TFT_CS, PIN_TFT_DC, PIN_TFT_RST);
static BLEDis g_dis;
static BLEMidi g_midi;
static Adafruit_USBD_MIDI g_usb_midi;
static nts3_panel_t g_panel;
alignas(4) static uint8_t g_tx[SPIS_BLOCK];
alignas(4) static uint8_t g_rx[SPIS_BLOCK];
static size_t g_tx_len;
static bool g_active;
static uint8_t g_sysex[64];
static uint8_t g_sysex_len;
static bool g_in_sysex;
static bool g_ble_connected;
static bool g_dirty = true;
static bool g_page_dirty = true;
static uint8_t g_disp[6];
static uint8_t g_disp_valid;
static bool g_disp_dirty;
static uint32_t g_detect_touch_until;
static uint32_t g_boot_at;
static bool g_startup_release_sent;
static uint8_t g_release_phase;
static bool g_main_ready;
static uint32_t g_disp_change_at;
static uint8_t g_disp_printed[6];
static uint8_t g_row_valid[5];
static uint8_t g_row_item[5];
static uint16_t g_row_val[5];
static uint8_t g_row_known[5];
static char g_serial_line[40];
static uint8_t g_serial_len;
static bool g_scrape_quiet;
static uint8_t g_slot_scraped_mask;
static uint8_t g_fx_done_mask;
static uint8_t g_params_pending_mask;
static bool g_fields_ready;
static uint32_t g_fields_at;
static bool g_status_dirty = true;
static uint8_t g_page;
static uint32_t g_last_draw;
#define LCD_PAGES 17u
#define BUTTON_A 5
#define BUTTON_B 11

static bool csn_state, ack_state;
static void csn_write(bool high) {
  csn_state = high;
  if (high) NRF_P0->OUTSET = (1UL << NRF_CSN_DRV_PIN); else NRF_P0->OUTCLR = (1UL << NRF_CSN_DRV_PIN);
}
static void ack_write(bool high) {
  ack_state = high;
  if (high) NRF_P0->OUTSET = (1UL << NRF_ACK_PIN); else NRF_P0->OUTCLR = (1UL << NRF_ACK_PIN);
}

static void spis_init(void) {
  nrf_gpio_cfg_input(NRF_SCK_PIN, NRF_GPIO_PIN_PULLUP);
  nrf_gpio_cfg_input(NRF_MOSI_PIN, NRF_GPIO_PIN_NOPULL);
  nrf_gpio_cfg_input(NRF_MISO_PIN, NRF_GPIO_PIN_NOPULL);
  nrf_gpio_cfg(NRF_DETECT_PIN, NRF_GPIO_PIN_DIR_OUTPUT, NRF_GPIO_PIN_INPUT_CONNECT,
               NRF_GPIO_PIN_NOPULL, NRF_GPIO_PIN_S0S1, NRF_GPIO_PIN_NOSENSE);
  /* Hold detect high during main-board boot, then lower after first value reply. */
  NRF_P0->OUTSET = (1UL << NRF_DETECT_PIN);
  nrf_gpio_cfg(NRF_ACK_PIN, NRF_GPIO_PIN_DIR_OUTPUT, NRF_GPIO_PIN_INPUT_CONNECT,
               NRF_GPIO_PIN_NOPULL, NRF_GPIO_PIN_S0S1, NRF_GPIO_PIN_NOSENSE);
  nrf_gpio_cfg_input(NRF_CSN_PIN, NRF_GPIO_PIN_NOPULL);
  nrf_gpio_cfg_output(NRF_CSN_DRV_PIN);
  csn_write(true); ack_write(false);
  nrf_spis_pins_set(NRF_SPIS0, NRF_SCK_PIN, NRF_MOSI_PIN, NRF_MISO_PIN, NRF_CSN_PIN);
  nrf_spis_configure(NRF_SPIS0, NRF_SPIS_MODE_3, NRF_SPIS_BIT_ORDER_LSB_FIRST);
  nrf_spis_def_set(NRF_SPIS0, 0xFF);
  nrf_spis_orc_set(NRF_SPIS0, 0xFF);
  NRF_SPIS0->SHORTS = 0;
  nrf_spis_enable(NRF_SPIS0);
  g_tx_len = 0;
}

static void spis_pause(void) {
  if (!g_active) return;
  ack_write(false);
  delayMicroseconds(300);
  csn_write(true);
  delayMicroseconds(2);
  size_t n = nrf_spis_rx_amount_get(NRF_SPIS0);
  if (n > SPIS_BLOCK) n = SPIS_BLOCK;
  for (size_t i = 0; i < n; ++i) nts3_panel_rx_byte(&g_panel, g_rx[i]);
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

static uint8_t tx_frame_len(void) {
  const uint16_t h = g_panel.tx_head, t = g_panel.tx_tail;
  const uint16_t used = (t >= h) ? (uint16_t)(t - h) : (uint16_t)(NTS3_PANEL_TX_CAP - h + t);
  if (used == 0u) return 0u;
  const uint8_t status = g_panel.tx_buf[h];
  if ((status & 0x80u) == 0u) return 0u;
  const uint8_t cmd = (uint8_t)(status & 7u);
  if (cmd == NTS3_PANEL_CMD_EVENT) return 4u;
  if (cmd == NTS3_PANEL_CMD_PARAM) return 5u;
  if (cmd == 0u || cmd == 1u) return 3u;
  if (cmd == 2u) return 5u;
  if (cmd == 6u) {
    if (used < 2u) return 0u;
    uint16_t q = (uint16_t)(h + 1u); if (q >= NTS3_PANEL_TX_CAP) q -= NTS3_PANEL_TX_CAP;
    const uint8_t len = g_panel.tx_buf[q];
    return (len >= 3u && len <= used) ? len : 0u;
  }
  return 0u;
}

static void spis_resume(void) {
  if (g_active) return;
  csn_write(true);
  size_t staged = g_tx_len;
  while (staged < SPIS_BLOCK) {
    const uint8_t len = tx_frame_len();
    if (len == 0u || staged + len > SPIS_BLOCK) break;
    for (uint8_t i = 0; i < len; ++i) g_tx[staged++] = nts3_panel_tx_byte(&g_panel);
  }
  const uint8_t dummy = 0x87u;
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

static void spis_service(void) {
  if (!g_active) return;
  static uint32_t last = 0;
  uint32_t now = micros();
  if ((uint32_t)(now - last) >= 1000u || nrf_spis_rx_amount_get(NRF_SPIS0) >= SPIS_PAUSE_AT) {
    last = now;
    spis_pause();
  }
}

static void sysex_send(const uint8_t *d, size_t n) {
  if (Bluefruit.connected()) {
    for (size_t i = 0; i < n; ++i) g_midi.write(d[i]);
  }
  if (TinyUSBDevice.mounted()) {
    for (size_t i = 0; i < n; ++i) g_usb_midi.write(d[i]);
  }
}

static void display_init(void) {
  g_tft.init(240, 240);
  g_tft.setRotation(1);
  pinMode(PIN_TFT_LITE, OUTPUT);
  digitalWrite(PIN_TFT_LITE, HIGH);
  g_tft.fillScreen(ST77XX_BLACK);
}

static void draw_status(void) {
  g_tft.fillRect(0, 24, 240, 14, ST77XX_BLACK);
  g_tft.setTextSize(1);
  g_tft.setTextColor(g_ble_connected ? ST77XX_GREEN : ST77XX_ORANGE);
  g_tft.setCursor(4, 26);
  g_tft.print(g_ble_connected ? "BLE CONNECTED" : "PAIR NTS3-CLUE");
}

static void draw_value_row(uint8_t r, uint8_t idx) {
  if (idx >= FIELD_COUNT) return;
  int y = 46 + r * 30;
  g_tft.fillRect(0, y, 240, 22, ST77XX_BLACK);
  g_tft.setTextSize(2);
  g_tft.setTextColor(ST77XX_WHITE);
  g_tft.setCursor(4, y);
  static const char *names[FIELD_COUNT] = {"FLAGS","FREEZE","RELMODE","INPUT","RELEASE","OUTGAIN","DMASK","XMASK","YMASK","DPOS","XPOS","YPOS"};
  g_tft.print("S");
  g_tft.print((int)(r / 3 + 1));
  g_tft.print(" ");
  g_tft.print(names[idx]);
  char buf[8];
  if (r < 12) snprintf(buf, sizeof(buf), "%4u", g_slots[0].field[idx]);
  else snprintf(buf, sizeof(buf), "%4u", g_slots[1].field[idx]);
  g_tft.setTextColor(ST77XX_GREEN);
  g_tft.setCursor(184, y);
  g_tft.print(buf);
}

static const char *field_name(uint8_t f) {
  static const char *names[FIELD_COUNT] = {"FLAGS","FREEZE","RELMODE","INPUT","RELEASE","OUTGAIN","DMASK","XMASK","YMASK","DPOS","XPOS","YPOS"};
  return f < FIELD_COUNT ? names[f] : "";
}
static char seg_to_char(uint8_t seg) {
  switch (seg) {
    case 0x00: return ' ';
    case 0x40: return '-';
    case 0x08: return '.';
    case 0x20: return '\'';
    case 0x3f: return '0'; case 0x06: return 'I'; case 0x5b: return '2';
    case 0x4f: return '3'; case 0x66: return '4'; case 0x6d: return 'S';
    case 0x7d: return '6'; case 0x07: return '7'; case 0x7f: return '8';
    case 0x6f: return '9';
    case 0x77: return 'A'; case 0x7c: return 'B'; case 0x39: return 'C';
    case 0x5e: return 'D'; case 0x79: return 'E'; case 0x71: return 'F';
    case 0x3d: return 'G'; case 0x76: return 'H'; case 0x1e: return 'J';
    case 0x75: return 'K'; case 0x38: return 'L'; case 0x37: return 'M';
    case 0x54: return 'N'; case 0x5c: return 'O'; case 0x73: return 'P';
    case 0x7b: return 'Q'; case 0x50: return 'R'; case 0x78: return 'T';
    case 0x1c: return 'U'; case 0x3e: return 'V'; case 0x2a: return 'W';
    case 0x6e: return 'Y'; case 0x1b: return 'Z';
    case 0x58: return 'C'; case 0x5f: return 'A'; case 0x74: return 'H';
    case 0x67: return 'Q'; case 0x04: return 'I'; case 0x16: return 'J';
    default: return '?';
  }
}

static void draw_display_line(bool clear) {
  if (clear) g_tft.fillRect(0, 198, 240, 24, ST77XX_BLACK);
  g_tft.setTextSize(2);
  g_tft.setTextColor(ST77XX_CYAN);
  g_tft.setCursor(4, 202);
  g_tft.print("DSP ");
  for (uint8_t i = 0; i < 6; i++) {
    char c = (g_disp_valid & (1u << i)) ? seg_to_char(g_disp[i]) : ' ';
    g_tft.print(c);
  }
}

static char seg_to_name_char(uint8_t seg) {
  switch (seg) {
    case 0x00: return ' ';
    case 0x40: return '-';
    case 0x08: return '.';
    case 0x3f: return '0'; case 0x06: return 'I'; case 0x5b: return '2';
    case 0x4f: return '3'; case 0x66: return '4'; case 0x6d: return 'S';
    case 0x7d: return '6'; case 0x07: return '7'; case 0x7f: return '8';
    case 0x6f: return '9';
    case 0x77: return 'A'; case 0x7c: return 'B'; case 0x39: return 'C';
    case 0x5e: return 'D'; case 0x79: return 'E'; case 0x71: return 'F';
    case 0x3d: return 'G'; case 0x76: return 'H'; case 0x1e: return 'J';
    case 0x75: return 'K'; case 0x38: return 'L'; case 0x37: return 'M';
    case 0x54: return 'N'; case 0x5c: return 'O'; case 0x73: return 'P';
    case 0x7b: return 'Q'; case 0x50: return 'R'; case 0x78: return 'T';
    case 0x1c: return 'U'; case 0x3e: return 'V'; case 0x2a: return 'W';
    case 0x6e: return 'Y'; case 0x1b: return 'Z';
    case 0x58: return 'C'; case 0x5f: return 'A'; case 0x74: return 'H';
    case 0x67: return 'Q'; case 0x04: return 'I'; case 0x16: return 'J';
    default: return '?';
  }
}

static void scrape_service_ms(uint32_t ms) {
  uint32_t t0 = millis();
  while ((uint32_t)(millis() - t0) < ms) {
    spis_pause();
    nts3_panel_poll(&g_panel);
    spis_resume();
    delayMicroseconds(500);
  }
}

static bool capture_display_name(char out[14], bool require_change, uint32_t first_timeout_ms) {
  static const uint8_t effect_seg[6] = {0x79, 0x71, 0x71, 0x79, 0x39, 0x78};
  uint8_t frames[32][6];
  uint8_t n = 0;
  uint8_t initial[6];
  bool has_initial = false;
  bool changed = !require_change;
  uint32_t start = millis();
  uint32_t last_new = start;
  int repeat_j = -1;
  while ((uint32_t)(millis() - start) < 7500u) {
    scrape_service_ms(5);
    if (n == 0 && require_change && (uint32_t)(millis() - start) >= first_timeout_ms) return false;
    if (g_disp_valid != 0x3fu) continue;
    if ((uint32_t)(millis() - g_disp_change_at) < 70u) continue;
    uint8_t win[6];
    memcpy(win, g_disp, 6);
    if (!has_initial) { memcpy(initial, win, 6); has_initial = true; }
    if (require_change && !changed) {
      if (memcmp(win, initial, 6) == 0) continue;
      changed = true;
    }
    if (memcmp(win, effect_seg, 6) == 0) {
      last_new = millis();
      continue;
    }
    if (n > 0 && memcmp(win, frames[n-1], 6) == 0) {
      if ((uint32_t)(millis() - last_new) >= 650u) break;
      continue;
    }
    if (n > 0) {
      int j = -1;
      for (uint8_t k = 0; k < n; k++) {
        if (memcmp(win, frames[k], 6) == 0) { j = k; break; }
      }
      if (j >= 0) {
        repeat_j = j;
        break;
      }
    }
    if (n < 32) memcpy(frames[n], win, 6);
    n++;
    last_new = millis();
  }
  if (n == 0) return false;
  char text[24];
  uint8_t tlen = 0;
  if (repeat_j >= 0) {
    uint8_t p = (uint8_t)(n - repeat_j);
    for (uint8_t j = 0; j < 6; j++) text[tlen++] = seg_to_name_char(frames[repeat_j][j]);
    for (uint8_t k = 1; k < p; k++) text[tlen++] = seg_to_name_char(frames[repeat_j + k][5]);
    if (tlen > p) tlen = p;
  } else {
    for (uint8_t j = 0; j < 6; j++) text[tlen++] = seg_to_name_char(frames[n-1][j]);
  }
  text[tlen] = 0;
  int a = 0; while (a < tlen && text[a] == ' ') a++;
  int b = tlen; while (b > a && text[b-1] == ' ') b--;
  int len = b - a;
  if (len > 13) len = 13;
  for (int i = 0; i < len; i++) out[i] = text[a+i];
  out[len] = 0;
  return len > 0;
}

static bool is_bad_fx_name(const char *s) {
  if (!s || !*s) return true;
  bool all_dashes = true;
  for (const char *p = s; *p; p++) {
    if (*p == '\'') return true;
    if (*p != '-' && *p != ' ') all_dashes = false;
  }
  return all_dashes;
}

static bool scrape_fx_name(uint8_t slot) {
  for (uint8_t id = 0; id <= 10; id++) { ui_send_button(id, 0); scrape_service_ms(5); }
  ui_send_button(0, 1); scrape_service_ms(40); ui_send_button(0, 0); scrape_service_ms(250);
  ui_send_button((uint8_t)(slot + 1), 1); scrape_service_ms(80);
  ui_send_button((uint8_t)(slot + 1), 0); scrape_service_ms(250);
  char fx[14];
  g_slots[slot].fxname_valid = 0;
  bool got = capture_display_name(fx, false, 2500u);
  if (got && is_bad_fx_name(fx)) got = false;
  if (!got) {
    scrape_service_ms(400);
    got = capture_display_name(fx, false, 2500u);
    if (got && is_bad_fx_name(fx)) got = false;
  }
  if (got) {
    if (strcmp(fx, "OFF") != 0) {
      strncpy(g_slots[slot].fxname, fx, 13);
      g_slots[slot].fxname[13] = 0;
      g_slots[slot].fxname_valid = 1;
      Serial.print("FXN "); Serial.print(slot); Serial.print(' '); Serial.println(fx);
      return true;
    }
    Serial.print("FXN "); Serial.print(slot); Serial.println(" OFF");
  }
  return false;
}

static void scrape_param_names(uint8_t slot) {
  for (uint8_t id = 0; id <= 10; id++) { ui_send_button(id, 0); scrape_service_ms(5); }
  ui_send_button(0, 1); scrape_service_ms(40); ui_send_button(0, 0); scrape_service_ms(200);
  ui_send_button(5, 1); scrape_service_ms(80);
  ui_send_button((uint8_t)(slot + 1), 1); scrape_service_ms(80);
  ui_send_button((uint8_t)(slot + 1), 0); scrape_service_ms(80);
  scrape_service_ms(250);
  ui_send_encoder(-64);
  scrape_service_ms(200);
  char name[14];
  g_slots[slot].pname_count = 0;
  if (!capture_display_name(name, false, 2500u)) { ui_send_button(5, 0); scrape_service_ms(80); return; }
  if (strcmp(name, "OFF") == 0) {
    Serial.print("SCR "); Serial.print(slot); Serial.println(" OFF");
    ui_send_button(5, 0); scrape_service_ms(80); return;
  }
  strncpy(g_slots[slot].pname[0], name, 13);
  g_slots[slot].pname[0][13] = 0;
  g_slots[slot].pname_count = 1;
  Serial.print("SCR ");
  Serial.print(slot); Serial.print(" 0 "); Serial.println(name);
  for (uint8_t p = 1; p < PARAM_COUNT; p++) {
    ui_send_encoder(1);
    scrape_service_ms(150);
    if (!capture_display_name(name, false, 2500u)) break;
    if (strcmp(name, "OFF") == 0) break;
    if (p > 0 && strcmp(name, g_slots[slot].pname[p - 1]) == 0) break;
    strncpy(g_slots[slot].pname[p], name, 13);
    g_slots[slot].pname[p][13] = 0;
    g_slots[slot].pname_count = (uint8_t)(p + 1);
    Serial.print("SCR ");
    Serial.print(slot); Serial.print(' '); Serial.print(p); Serial.print(' '); Serial.println(name);
  }
  ui_send_button(5, 0);
  scrape_service_ms(80);
}

static void scrape_slot_names(uint8_t slot) {
  (void)scrape_fx_name(slot);
  scrape_param_names(slot);
}

static void restore_prog_page(void) {
  for (uint8_t id = 0; id <= 10; id++) { ui_send_button(id, 0); scrape_service_ms(5); }
  ui_send_button(0, 1); scrape_service_ms(40);
  ui_send_button(0, 0); scrape_service_ms(160);
}

static void print_display_if_changed(uint32_t now) {
  if (g_disp_valid != 0x3fu) return;
  if ((int32_t)(now - g_disp_change_at) < 100) return;
  if (memcmp(g_disp, g_disp_printed, 6) == 0) return;
  memcpy(g_disp_printed, g_disp, 6);
  Serial.print("DSPRAW ");
  for (uint8_t i = 0; i < 6; i++) {
    if (g_disp[i] < 0x10) Serial.print('0');
    Serial.print(g_disp[i], HEX);
    Serial.print(' ');
  }
  Serial.print("TEXT ");
  for (uint8_t i = 0; i < 6; i++) Serial.print(seg_to_char(g_disp[i]));
  Serial.println();
}

static void ui_send_button(uint8_t id, uint8_t state) {
  uint8_t f[3] = {0xC0, (uint8_t)(id & 0x7f), (uint8_t)(state & 1)};
  (void)nts3_panel_raw(&g_panel, f, 3);
}

static void ui_send_encoder(int8_t delta) {
  uint8_t f[3] = {0xC1, 0x00, (uint8_t)(delta & 0x7f)};
  (void)nts3_panel_raw(&g_panel, f, 3);
}

static void serial_service(void) {
  while (Serial.available() > 0) {
    int c = Serial.read();
    if (c == '\r') continue;
    if (c != '\n') {
      if (g_serial_len + 1u < sizeof(g_serial_line)) g_serial_line[g_serial_len++] = (char)c;
      continue;
    }
    g_serial_line[g_serial_len] = 0;
    g_serial_len = 0;
    int a = 0, b = 0;
    if (sscanf(g_serial_line, "b %d %d", &a, &b) == 2) {
      ui_send_button((uint8_t)a, (uint8_t)b);
      Serial.print("BTN "); Serial.print(a); Serial.print(' '); Serial.println(b);
    } else if (sscanf(g_serial_line, "e %d", &a) == 1) {
      ui_send_encoder((int8_t)a);
      Serial.print("ENC "); Serial.println(a);
    } else if (g_serial_line[0] == 'n' && g_serial_line[1] == 0) {
      g_fx_done_mask = 0;
      g_slot_scraped_mask = 0;
      g_params_pending_mask = 0;
      g_fields_at = millis();
      Serial.println("REFRESH");
    } else if (g_serial_line[0] == 'r' && g_serial_line[1] == ' ') {
      uint8_t raw[12];
      uint8_t rn = 0;
      char *q = g_serial_line + 2;
      while (rn < sizeof(raw)) {
        while (*q == ' ') q++;
        if (!*q) break;
        char *end;
        long v = strtol(q, &end, 0);
        if (end == q) break;
        raw[rn++] = (uint8_t)v;
        q = end;
      }
      if (rn) {
        (void)nts3_panel_raw(&g_panel, raw, rn);
        Serial.print("RAW "); Serial.println(rn);
      }
    } else if (g_serial_line[0] == 't' && g_serial_line[1] == ' ') {
      int x = 0, y = 0, down = 0;
      if (sscanf(g_serial_line, "t %d %d %d", &x, &y, &down) == 3) {
        send_touch((uint16_t)x, (uint16_t)y, (uint8_t)down);
        Serial.print("TOUCH "); Serial.print(x); Serial.print(' ');
        Serial.print(y); Serial.print(' '); Serial.println(down);
      }
    } else if (g_serial_line[0] == 'p' && g_serial_line[1] == ' ') {
      int x = 0, y = 0, v = 0;
      if (sscanf(g_serial_line, "p %d %d %d", &x, &y, &v) == 3) {
        apply_set_param((uint8_t)x, (uint8_t)y, (uint16_t)v);
        Serial.print("SETP "); Serial.print(x); Serial.print(' ');
        Serial.print(y); Serial.print(' '); Serial.println(v);
      }
    } else if (g_serial_line[0] == 'f' && g_serial_line[1] == ' ') {
      int x = 0, y = 0, v = 0;
      if (sscanf(g_serial_line, "f %d %d %d", &x, &y, &v) == 3) {
        apply_set_field((uint8_t)x, (uint8_t)y, (uint16_t)v);
        Serial.print("SETF "); Serial.print(x); Serial.print(' ');
        Serial.print(y); Serial.print(' '); Serial.println(v);
      }
    } else if (sscanf(g_serial_line, "d %d", &a) == 1) {
      if (a) NRF_P0->OUTSET = (1UL << NRF_DETECT_PIN);
      else NRF_P0->OUTCLR = (1UL << NRF_DETECT_PIN);
      Serial.print("DETECT "); Serial.println(a);
    }
  }
}

static bool slot_is_frozen(uint8_t s) {
  return g_slots[s].known[1] && g_slots[s].field[1] != 0;
}

#define SLOT_ITEM_COUNT 19u

static uint8_t slot_item_source(uint8_t index) {
  /* FREEZE is shown by color, so its field row is skipped. */
  if (index == 0u) return 0u;
  if (index < FIELD_COUNT - 1u) return (uint8_t)(index + 1u);
  return (uint8_t)(FIELD_COUNT + (index - (FIELD_COUNT - 1u)));
}

static bool slot_item_valid(uint8_t slot, uint8_t index) {
  uint8_t source = slot_item_source(index);
  if (source < FIELD_COUNT) return true;
  uint8_t param = (uint8_t)(source - FIELD_COUNT);
  return g_slots[slot].pname_count == 0 || param < g_slots[slot].pname_count;
}

static void slot_item_value(uint8_t slot, uint8_t index, uint16_t *value, bool *known) {
  uint8_t source = slot_item_source(index);
  if (source < FIELD_COUNT) {
    *value = g_slots[slot].field[source];
    *known = g_slots[slot].known[source] != 0;
  } else {
    uint8_t param = (uint8_t)(source - FIELD_COUNT);
    *value = g_slots[slot].pval[param];
    *known = g_slots[slot].pknown[param] != 0;
  }
}

static void slot_item_label(uint8_t slot, uint8_t index, char *label, size_t label_size) {
  uint8_t source = slot_item_source(index);
  if (source < FIELD_COUNT) {
    snprintf(label, label_size, "FX%u %s", (unsigned)(slot + 1), field_name(source));
    return;
  }
  uint8_t param = (uint8_t)(source - FIELD_COUNT);
  if (param < g_slots[slot].pname_count && g_slots[slot].pname[param][0]) {
    char name[11];
    strncpy(name, g_slots[slot].pname[param], 10);
    name[10] = 0;
    snprintf(label, label_size, "FX%u %s", (unsigned)(slot + 1), name);
  } else {
    snprintf(label, label_size, "FX%u PARAM %u", (unsigned)(slot + 1), (unsigned)(param + 1));
  }
}

static void draw_page(void) {
  if (g_page >= LCD_PAGES) g_page = 0;
  spis_pause();
  g_tft.fillRect(0, 40, 240, 190, ST77XX_BLACK);
  draw_display_line(false);
  uint8_t slot_on_page = 0;
  bool frozen_on_page = false;
  if (g_page > 0) {
    slot_on_page = (uint8_t)((g_page - 1) / 4);
    frozen_on_page = slot_is_frozen(slot_on_page);
  }
  g_tft.setTextSize(1);
  g_tft.setTextColor(frozen_on_page ? ST77XX_MAGENTA : 0x8410);
  g_tft.setCursor(4, 228);
  g_tft.print("A/B page "); g_tft.print(g_page + 1); g_tft.print("/"); g_tft.print(LCD_PAGES);
  if (g_page > 0 && g_slots[slot_on_page].fxname_valid) {
    g_tft.print(" "); g_tft.print(g_slots[slot_on_page].fxname);
  }
  if (g_page == 0) {
    for (uint8_t s = 0; s < SLOT_COUNT; s++) {
      int y = 48 + s * 34;
      bool on = g_slots[s].known[0] && (g_slots[s].field[0] & 1u);
      bool frozen = slot_is_frozen(s);
      if (frozen) g_tft.fillRect(0, y - 2, 240, 26, ST77XX_MAGENTA);
      uint16_t name_color = frozen ? ST77XX_BLACK : (on ? ST77XX_GREEN : ST77XX_ORANGE);
      g_tft.setTextSize(2);
      g_tft.setTextColor(frozen ? ST77XX_BLACK : ST77XX_WHITE);
      g_tft.setCursor(4, y);
      g_tft.print("FX");
      g_tft.print(s + 1);
      g_tft.setTextColor(name_color);
      g_tft.setCursor(64, y);
      if (!g_slots[s].known[0]) g_tft.print("--");
      else if (!on) g_tft.print("OFF");
      else if (g_slots[s].fxname_valid) g_tft.print(g_slots[s].fxname);
    }
  } else {
    uint8_t slot = slot_on_page;
    uint8_t subpage = (uint8_t)((g_page - 1) % 4);
    uint8_t first = (uint8_t)(subpage * 5);
    bool frozen = slot_is_frozen(slot);
    uint16_t label_color = frozen ? ST77XX_MAGENTA : ST77XX_WHITE;
    uint16_t value_color = frozen ? ST77XX_MAGENTA : ST77XX_GREEN;
    for (uint8_t r = 0; r < 5; r++) {
      uint8_t index = (uint8_t)(first + r);
      if (index >= SLOT_ITEM_COUNT || !slot_item_valid(slot, index)) continue;
      int y = 48 + r * 30;
      char label[24];
      uint16_t value = 0;
      bool known = false;
      slot_item_label(slot, index, label, sizeof(label));
      slot_item_value(slot, index, &value, &known);
      g_tft.setTextSize(2);
      g_tft.setTextColor(label_color);
      g_tft.setCursor(4, y);
      g_tft.print(label);
      char buf[8];
      if (known) snprintf(buf, sizeof(buf), "%4u", value); else snprintf(buf, sizeof(buf), "  --");
      g_tft.setTextColor(value_color);
      g_tft.setCursor(184, y);
      g_tft.print(buf);
    }
  }
  if (g_page > 0) {
    uint8_t slot = slot_on_page;
    uint8_t subpage = (uint8_t)((g_page - 1) % 4);
    uint8_t first = (uint8_t)(subpage * 5);
    for (uint8_t r = 0; r < 5; r++) {
      uint8_t index = (uint8_t)(first + r);
      if (index >= SLOT_ITEM_COUNT || !slot_item_valid(slot, index)) {
        g_row_valid[r] = 0;
        continue;
      }
      uint16_t value = 0;
      bool known = false;
      slot_item_value(slot, index, &value, &known);
      g_row_valid[r] = 1;
      g_row_item[r] = index;
      g_row_val[r] = value;
      g_row_known[r] = (uint8_t)known;
    }
  }
  spis_resume();
  g_page_dirty = false;
  g_dirty = false;
  g_last_draw = millis();
}

static void update_page_values(void) {
  if (g_page >= LCD_PAGES || g_page == 0) return;
  uint8_t slot = (uint8_t)((g_page - 1) / 4);
  bool frozen = slot_is_frozen(slot);
  uint16_t value_color = frozen ? ST77XX_MAGENTA : ST77XX_GREEN;
  uint8_t subpage = (uint8_t)((g_page - 1) % 4);
  uint8_t first = (uint8_t)(subpage * 5);
  for (uint8_t r = 0; r < 5; r++) {
    uint8_t index = (uint8_t)(first + r);
    if (index >= SLOT_ITEM_COUNT || !g_row_valid[r] || g_row_item[r] != index) continue;
    int y = 48 + r * 30;
    uint16_t value = 0;
    bool known = false;
    slot_item_value(slot, index, &value, &known);
    if ((uint8_t)known == g_row_known[r] && value == g_row_val[r]) continue;
    char buf[8];
    if (known) snprintf(buf, sizeof(buf), "%4u", value); else snprintf(buf, sizeof(buf), "  --");
    g_tft.fillRect(180, y, 60, 20, ST77XX_BLACK);
    g_tft.setTextSize(2);
    g_tft.setTextColor(value_color);
    g_tft.setCursor(184, y);
    g_tft.print(buf);
    g_row_val[r] = value;
    g_row_known[r] = (uint8_t)known;
  }
}

static void invalidate_slot_names(uint8_t slot) {
  g_slots[slot].fxname_valid = 0;
  g_slots[slot].pname_count = 0;
  g_fx_done_mask &= (uint8_t)~(1u << slot);
  g_slot_scraped_mask &= (uint8_t)~(1u << slot);
  g_params_pending_mask &= (uint8_t)~(1u << slot);
  g_fields_at = millis();
  g_page_dirty = true;
}

static uint32_t g_last_panel_rx;
static void value_cb(void *, const nts1_value_t *v) {
  g_last_panel_rx = millis();
  if (!g_main_ready) {
    Serial.println("FIRST VALUE");
  }
  g_main_ready = true;
  uint8_t id = v->main_id, sub = v->sub_id;
  for (uint8_t s = 0; s < SLOT_COUNT; s++) {
    uint8_t base = SLOT_BASE(s);
    if (id >= base && id < (uint8_t)(base + FIELD_COUNT)) {
      uint8_t f = (uint8_t)(id - base);
      if (!g_slots[s].known[f] || g_slots[s].field[f] != v->value) {
        if (f == 0 || f == 1) g_page_dirty = true;
        g_slots[s].field[f] = v->value;
        g_slots[s].known[f] = 1;
        g_dirty = true;
      }
      return;
    }
    if (sub < PARAM_COUNT) {
      if (id == VALUE_ID(s)) {
        if (!g_slots[s].pknown[sub] || g_slots[s].pval[sub] != v->value) {
          g_slots[s].pval[sub] = v->value;
          g_slots[s].pknown[sub] = 1;
          g_dirty = true;
        }
        return;
      }
      if (id == MIN_ID(s)) {
        if (g_slots[s].pmin_known[sub] && g_slots[s].pmin[sub] != v->value) invalidate_slot_names(s);
        g_slots[s].pmin[sub] = v->value;
        g_slots[s].pmin_known[sub] = 1;
        return;
      }
      if (id == MAX_ID(s)) {
        if (g_slots[s].pmax_known[sub] && g_slots[s].pmax[sub] != v->value) invalidate_slot_names(s);
        g_slots[s].pmax[sub] = v->value;
        g_slots[s].pmax_known[sub] = 1;
        return;
      }
      if (id == ASSIGN_ID(s)) {
        if (g_slots[s].passign_known[sub] && g_slots[s].passign[sub] != v->value) invalidate_slot_names(s);
        g_slots[s].passign[sub] = (uint8_t)v->value;
        g_slots[s].passign_known[sub] = 1;
        return;
      }
      if (id == CURVE_ID(s)) {
        if (g_slots[s].pcurve_known[sub] && g_slots[s].pcurve[sub] != v->value) invalidate_slot_names(s);
        g_slots[s].pcurve[sub] = (uint8_t)v->value;
        g_slots[s].pcurve_known[sub] = 1;
        return;
      }
    }
  }
}
static void tick_cb(void *) { g_last_panel_rx = millis(); }
static void display_cb(void *, uint8_t index, uint8_t segments) {
  if (index < 6) {
    g_disp[index] = segments;
    g_disp_valid |= (uint8_t)(1u << index);
    g_disp_dirty = true;
    g_disp_change_at = millis();
    if (!g_scrape_quiet) {
      Serial.print("DSPC ");
      Serial.print(index);
      Serial.print(' ');
      Serial.print(segments, HEX);
      Serial.println();
    }
  }
}
static void pc_cb(void *, uint8_t id, uint8_t sub, uint16_t v) {
  nts1_value_t x; x.req_id = 0x13; x.main_id = id; x.sub_id = sub; x.value = v;
  value_cb(nullptr, &x);
}
static const nts3_panel_handlers_t HANDLERS = {nullptr,nullptr,nullptr,nullptr,nullptr,value_cb,pc_cb,nullptr,display_cb};

static uint8_t g_req_slot, g_req_idx;
static uint8_t g_req_type; /* 0 field, 1 value, 2 min, 3 max, 4 assign, 5 curve */
static uint32_t g_req_next;

static void request_next(uint32_t now) {
  if ((int32_t)(now - g_req_next) < 0) return;
  g_req_next = now + 12u;
  uint8_t s = g_req_slot;
  uint8_t idx = g_req_idx;
  uint8_t id;
  if (g_req_type == 0) {
    if (idx >= FIELD_COUNT) { g_req_idx = 0; g_req_type = 1; return; }
    id = FIELD_MAIN_ID(s, idx);
    if (nts3_panel_request_value(&g_panel, id, 0x00)) {
      g_req_idx++;
      if (g_req_idx >= FIELD_COUNT) { g_req_idx = 0; g_req_type = 1; }
    }
    return;
  }
  if (idx >= PARAM_COUNT) {
    g_req_idx = 0;
    g_req_type++;
    if (g_req_type > 5u) {
      g_req_type = 0;
      g_req_slot = (uint8_t)((s + 1u) % SLOT_COUNT);
    }
    return;
  }
  uint8_t idmap[5] = {VALUE_ID(s), MIN_ID(s), MAX_ID(s), ASSIGN_ID(s), CURVE_ID(s)};
  id = idmap[g_req_type - 1u];
  if (nts3_panel_request_value(&g_panel, id, idx)) {
    g_req_idx++;
    if (g_req_idx >= PARAM_COUNT) {
      g_req_idx = 0;
      g_req_type++;
      if (g_req_type > 5u) {
        g_req_type = 0;
        g_req_slot = (uint8_t)((s + 1u) % SLOT_COUNT);
      }
    }
  }
}

static void apply_set_field(uint8_t slot, uint8_t field, uint16_t value) {
  if (slot >= SLOT_COUNT || field >= FIELD_COUNT) return;
  uint8_t id = FIELD_MAIN_ID(slot, field);
  g_slots[slot].field[field] = value;
  g_slots[slot].known[field] = 1;
  (void)nts3_panel_param_change(&g_panel, id, 0x00, value);
  g_dirty = true;
}
static void apply_set_param(uint8_t slot, uint8_t param, uint16_t value) {
  if (slot >= SLOT_COUNT || param >= PARAM_COUNT) return;
  if (value > 1023) value = 1023;
  uint16_t actual = value;
  if (g_slots[slot].pmin_known[param] && g_slots[slot].pmax_known[param]) {
    uint16_t mn = g_slots[slot].pmin[param];
    uint16_t mx = g_slots[slot].pmax[param];
    if (mx > mn) actual = (uint16_t)(mn + ((uint32_t)value * (mx - mn) + 511u) / 1023u);
    else actual = mn;
  }
  g_slots[slot].pval[param] = actual;
  g_slots[slot].pknown[param] = 1;
  (void)nts3_panel_param_change(&g_panel, VALUE_ID(slot), param, value);
  (void)nts3_panel_request_value(&g_panel, VALUE_ID(slot), param);
  g_dirty = true;
}
static void queue_touch(uint16_t x, uint16_t y, uint8_t down) {
  uint8_t f[8] = {0x86, 0x08, 0x01,
                  (uint8_t)((x >> 7) & 0x7f), (uint8_t)(x & 0x7f),
                  (uint8_t)((y >> 7) & 0x7f), (uint8_t)(y & 0x7f), (uint8_t)(down & 1)};
  (void)nts3_panel_raw(&g_panel, f, 8);
}

static void queue_touch_release(void) {
  /* Alternate coordinates so the main board never ignores a release as unchanged. */
  g_release_phase ^= 1u;
  uint16_t pos = g_release_phase ? 1023u : 0u;
  queue_touch(pos, pos, 0);
}

static void enter_low_presence(void) {
  g_detect_touch_until = 0;
  NRF_P0->OUTCLR = (1UL << NRF_DETECT_PIN);
  queue_touch_release();
  queue_touch_release();
}

static void leave_low_presence(void) {
  g_detect_touch_until = 0;
  NRF_P0->OUTSET = (1UL << NRF_DETECT_PIN);
}

static void send_touch(uint16_t x, uint16_t y, uint8_t down) {
  NRF_P0->OUTCLR = (1UL << NRF_DETECT_PIN);
  g_detect_touch_until = millis() + 200u;
  queue_touch(x, y, down);
}

static void sysex_send_slot(uint8_t slot) {
  if (slot >= SLOT_COUNT) return;
  uint8_t r[128];
  size_t k = 0;
  r[k++] = 0xF0; r[k++] = 0x7D; r[k++] = 0x03; r[k++] = 0x42;
  r[k++] = slot;
  uint8_t count = FIELD_COUNT + PARAM_COUNT;
  r[k++] = count;
  for (uint8_t i = 0; i < FIELD_COUNT; i++) {
    uint16_t v = g_slots[slot].known[i] ? g_slots[slot].field[i] : 0x3fff;
    r[k++] = v & 0x7f; r[k++] = (v >> 7) & 0x7f;
  }
  for (uint8_t i = 0; i < PARAM_COUNT; i++) {
    uint16_t v = g_slots[slot].pknown[i] ? g_slots[slot].pval[i] : 0x3fff;
    r[k++] = v & 0x7f; r[k++] = (v >> 7) & 0x7f;
  }
  r[k++] = 0xF7;
  sysex_send(r, k);
}

static void sysex_send_prog_text(void) {
  g_scrape_quiet = true;
  enter_low_presence();
  scrape_service_ms(80);
  restore_prog_page();
  char txt[14] = "";
  (void)capture_display_name(txt, false, 2500u);
  leave_low_presence();
  g_scrape_quiet = false;
  uint8_t r[32];
  size_t k = 0;
  r[k++] = 0xF0; r[k++] = 0x7D; r[k++] = 0x03; r[k++] = 0x49;
  uint8_t len = (uint8_t)strlen(txt);
  if (len > 13) len = 13;
  r[k++] = len;
  for (uint8_t i = 0; i < len; i++) r[k++] = (uint8_t)(txt[i] & 0x7f);
  r[k++] = 0xF7;
  sysex_send(r, k);
}

static void sysex_send_info(uint8_t slot) {
  if (slot >= SLOT_COUNT) return;
  uint8_t r[256];
  size_t k = 0;
  r[k++] = 0xF0; r[k++] = 0x7D; r[k++] = 0x03; r[k++] = 0x47;
  r[k++] = slot;
  const char *fx = g_slots[slot].fxname_valid ? g_slots[slot].fxname : "";
  uint8_t fl = (uint8_t)strlen(fx);
  if (fl > 13) fl = 13;
  r[k++] = fl;
  for (uint8_t i = 0; i < fl; i++) r[k++] = (uint8_t)(fx[i] & 0x7f);
  uint8_t pc = g_slots[slot].pname_count;
  if (pc > PARAM_COUNT) pc = PARAM_COUNT;
  r[k++] = pc;
  for (uint8_t p = 0; p < pc; p++) {
    const char *nm = g_slots[slot].pname[p];
    uint8_t nl = (uint8_t)strlen(nm);
    if (nl > 13) nl = 13;
    r[k++] = nl;
    for (uint8_t i = 0; i < nl; i++) r[k++] = (uint8_t)(nm[i] & 0x7f);
    uint16_t mn = g_slots[slot].pmin_known[p] ? g_slots[slot].pmin[p] : 0;
    uint16_t mx = g_slots[slot].pmax_known[p] ? g_slots[slot].pmax[p] : 1023;
    if (mx < mn) mx = mn;
    r[k++] = (uint8_t)(mn & 0x7f); r[k++] = (uint8_t)((mn >> 7) & 0x7f);
    r[k++] = (uint8_t)(mx & 0x7f); r[k++] = (uint8_t)((mx >> 7) & 0x7f);
    r[k++] = g_slots[slot].passign[p] & 0x7f;
    r[k++] = g_slots[slot].pcurve[p] & 0x7f;
  }
  r[k++] = 0xF7;
  sysex_send(r, k);
}

static void sysex_handle(const uint8_t *d, size_t n) {
  if (n < 2 || d[0] != 0x7D || d[1] != 0x03) return;
  uint8_t cmd = d[2];
  if (cmd == 0x01) {
    const uint8_t r[] = {0xF0,0x7D,0x03,0x41,0x00,'N','T','S','3','C','L','U','E',0xF7};
    sysex_send(r, sizeof(r));
  } else if (cmd == 0x02 && n >= 4) {
    sysex_send_slot(d[3] & 0x7f);
  } else if (cmd == 0x03 && n >= 7) {
    uint8_t slot = d[3] & 0x7f, field = d[4] & 0x7f;
    uint16_t v = (uint16_t)(d[5] & 0x7f) | ((uint16_t)(d[6] & 0x7f) << 7);
    apply_set_field(slot, field, v);
  } else if (cmd == 0x04 && n >= 7) {
    uint8_t slot = d[3] & 0x7f, param = d[4] & 0x7f;
    uint16_t v = (uint16_t)(d[5] & 0x7f) | ((uint16_t)(d[6] & 0x7f) << 7);
    apply_set_param(slot, param, v);
  } else if (cmd == 0x05 && n >= 8) {
    uint16_t x = (uint16_t)(d[3] & 0x7f) | ((uint16_t)(d[4] & 0x7f) << 7);
    uint16_t y = (uint16_t)(d[5] & 0x7f) | ((uint16_t)(d[6] & 0x7f) << 7);
    send_touch(x, y, d[7] & 1);
  } else if (cmd == 0x06 && n >= 7) {
    uint8_t id = d[3] & 0x7f, sub = d[4] & 0x7f;
    uint16_t v = (uint16_t)(d[5] & 0x7f) | ((uint16_t)(d[6] & 0x7f) << 7);
    (void)nts3_panel_param_change(&g_panel, id, sub, v);
  } else if (cmd == 0x07 && n >= 4) {
    sysex_send_info(d[3] & 0x7f);
  } else if (cmd == 0x08) {
    g_fx_done_mask = 0;
    g_slot_scraped_mask = 0;
    g_params_pending_mask = 0;
    g_fields_at = millis();
  } else if (cmd == 0x09) {
    sysex_send_prog_text();
  }
}

static void midi_byte(uint8_t b) {
  if (b == 0xF0) { g_in_sysex = true; g_sysex_len = 0; return; }
  if (g_in_sysex) {
    if (b == 0xF7) { g_in_sysex = false; sysex_handle(g_sysex, g_sysex_len); return; }
    if (b < 0x80 && g_sysex_len < sizeof(g_sysex)) g_sysex[g_sysex_len++] = b;
    else if (b >= 0x80) g_in_sysex = false;
  }
}
static void ble_poll(void) {
  int b;
  while ((b = g_midi.read()) != EOF) midi_byte((uint8_t)b);
  while (g_usb_midi.available() > 0) {
    b = g_usb_midi.read();
    if (b < 0) break;
    midi_byte((uint8_t)b);
  }
}

static void usb_midi_init(void) {
  TinyUSBDevice.setManufacturerDescriptor("Custom");
  TinyUSBDevice.setProductDescriptor("NTS3-CLUE");
  g_usb_midi.setStringDescriptor("NTS3-CLUE");
  g_usb_midi.setCableName(1, "NTS3-CLUE");
  g_usb_midi.begin();
  if (TinyUSBDevice.mounted()) {
    TinyUSBDevice.detach();
    delay(10);
    TinyUSBDevice.attach();
  }
}

static void ble_init(void) {
  Bluefruit.configPrphConn(BLE_GATT_ATT_MTU_DEFAULT, BLE_GAP_EVENT_LENGTH_DEFAULT, 128, 1);
  Bluefruit.begin();
  Bluefruit.setName("NTS3-CLUE");
  Bluefruit.autoConnLed(false);
  g_dis.setManufacturer("Custom"); g_dis.setModel("NTS-3 CLUE"); g_dis.begin();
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

void setup() {
  Serial.begin(115200);
  pinMode(BUTTON_A, INPUT_PULLUP);
  pinMode(BUTTON_B, INPUT_PULLUP);
  display_init();
  nts3_panel_init(&g_panel, &HANDLERS, nullptr);
  spis_init();
  usb_midi_init();
  ble_init();
  spis_resume();
  g_boot_at = millis();
  g_last_panel_rx = millis();
  draw_status();
  draw_page();
  Serial.println("CLUE BOOT");
}

void loop() {
  ble_poll();
  uint32_t now = millis();
  if (!g_startup_release_sent && (uint32_t)(now - g_boot_at) >= 400u) {
    g_startup_release_sent = true;
    NRF_P0->OUTCLR = (1UL << NRF_DETECT_PIN);
    g_detect_touch_until = now + 250u;
    queue_touch_release();
    queue_touch_release();
    Serial.println("TOUCH RELEASE");
  }
  if (g_detect_touch_until != 0 && !g_scrape_quiet &&
      (int32_t)(now - g_detect_touch_until) >= 0) {
    g_detect_touch_until = 0;
    NRF_P0->OUTSET = (1UL << NRF_DETECT_PIN);
  }
  spis_service();
  if (!g_active) spis_resume();
  nts3_panel_poll(&g_panel);
  uint32_t rx_age = millis() - g_last_panel_rx;
  if ((int32_t)rx_age >= 3000) {
    g_last_panel_rx = millis();
    spis_pause();
    spis_resume();
  }
  request_next(now);
  serial_service();
  bool any_known = false;
  for (uint8_t ss = 0; ss < SLOT_COUNT; ss++) {
    if (g_slots[ss].known[0]) any_known = true;
  }
  if (any_known && !g_fields_ready) {
    g_fields_ready = true;
    g_fields_at = now;
  }
  if (g_fields_ready) {
    uint8_t on_mask = 0;
    for (uint8_t ss = 0; ss < SLOT_COUNT; ss++) {
      bool on = g_slots[ss].known[0] && (g_slots[ss].field[0] & 1u);
      if (on) on_mask |= (uint8_t)(1u << ss);
      else if (g_slots[ss].known[0]) {
        g_slot_scraped_mask &= (uint8_t)~(1u << ss);
        g_fx_done_mask &= (uint8_t)~(1u << ss);
        g_params_pending_mask &= (uint8_t)~(1u << ss);
      }
    }
    uint8_t need = (uint8_t)(on_mask & ~g_fx_done_mask);
    if (g_params_pending_mask) {
      uint8_t todo = g_params_pending_mask;
      g_scrape_quiet = true;
      enter_low_presence();
      scrape_service_ms(100);
      for (uint8_t ss = 0; ss < SLOT_COUNT; ss++) {
        if (todo & (1u << ss)) scrape_param_names(ss);
      }
      restore_prog_page();
      leave_low_presence();
      g_scrape_quiet = false;
      g_slot_scraped_mask |= todo;
      g_params_pending_mask = 0;
      g_dirty = true;
      g_page_dirty = true;
      g_fields_at = millis();
    } else if (need && (int32_t)(now - g_fields_at) >= 450) {
      g_scrape_quiet = true;
      enter_low_presence();
      scrape_service_ms(100);
      for (uint8_t ss = 0; ss < SLOT_COUNT; ss++) {
        if (need & (1u << ss)) (void)scrape_fx_name(ss);
      }
      restore_prog_page();
      leave_low_presence();
      g_scrape_quiet = false;
      g_fx_done_mask |= need;
      g_params_pending_mask |= need;
      g_page_dirty = true;
      g_dirty = true;
      g_fields_at = millis();
    }
  }
  bool conn = Bluefruit.connected();
  if (conn != g_ble_connected) { g_ble_connected = conn; g_status_dirty = true; }
  static bool a_down = false, b_down = false;
  bool a = digitalRead(BUTTON_A) == LOW, b = digitalRead(BUTTON_B) == LOW;
  if (a && !a_down) { g_page = (uint8_t)((g_page + LCD_PAGES - 1u) % LCD_PAGES); g_page_dirty = true; }
  if (b && !b_down) { g_page = (uint8_t)((g_page + 1u) % LCD_PAGES); g_page_dirty = true; }
  a_down = a; b_down = b;
  if (g_status_dirty) { g_status_dirty = false; spis_pause(); draw_status(); spis_resume(); }
  if (g_page_dirty) draw_page();
  else if (g_dirty && (uint32_t)(millis() - g_last_draw) >= 150u) {
    spis_pause();
    update_page_values();
    spis_resume();
    g_dirty = false;
    g_last_draw = millis();
  }
}
