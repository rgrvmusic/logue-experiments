/* NTS-1 panel protocol handler. See README.md.
 * SPDX-License-Identifier: BSD-3-Clause */
#ifndef NTS3_PANEL_H
#define NTS3_PANEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Sizes of the internal, statically allocated byte rings. */
#define NTS3_PANEL_TX_CAP 256u
#define NTS3_PANEL_RX_CAP 128u

/* RX free space needed for PANEL_ACK high. */
#define NTS3_PANEL_RX_MARGIN 32u

#define NTS3_PANEL_ID_DEFAULT 7u

/* Status byte command field (bits 2..0). */
enum {
  NTS3_PANEL_CMD_DISPLAY = 2,
  NTS3_PANEL_CMD_EVENT = 4,
  NTS3_PANEL_CMD_PARAM = 5,
  NTS3_PANEL_CMD_OTHER = 6,
  NTS3_PANEL_CMD_DUMMY = 7
};

/* Panel -> main board event IDs (second byte of an event frame). */
enum {
  NTS1_TX_EV_NOTE_OFF = 0x00,
  NTS1_TX_EV_NOTE_ON = 0x01,
  NTS1_TX_EV_REQ_UNIT_COUNT = 0x10,
  NTS1_TX_EV_REQ_UNIT_DESC = 0x11,
  NTS1_TX_EV_REQ_EDIT_PARAM_DESC = 0x12,
  NTS1_TX_EV_REQ_VALUE = 0x13
};

typedef enum {
  NTS1_VARIANT_MK1 = 0,
  NTS1_VARIANT_MK2 = 1
} nts1_variant_t;

/* Main board -> panel event IDs (second byte after the size byte). */
enum {
  NTS1_RX_EV_NOTE_OFF = 0x00,
  NTS1_RX_EV_NOTE_ON = 0x01,
  NTS1_RX_EV_STEP_TICK = 0x02,
  NTS1_RX_EV_UNIT_DESC = 0x11,
  NTS1_RX_EV_EDIT_PARAM_DESC = 0x12,
  NTS1_RX_EV_VALUE = 0x13
};

/* Main board -> panel "other" message IDs (payload after size). */
enum {
  NTS1_RX_OTHER_SET_PANEL_ID = 0x00,
  NTS1_RX_OTHER_STATUS_REQ = 0x01,
  NTS1_RX_OTHER_ACK_REQ = 0x03
};

/* Panel -> main board "other" sub-commands. */
enum {
  NTS1_TX_OTHER_ACK = 0x03,
  NTS1_TX_OTHER_VERSION = 0x10,
  NTS1_TX_OTHER_BOOTMODE = 0x11
};

/*
 * Parameter main IDs.  A value on the wire is 14 bits, split into two
 * 7-bit fields: value = (msb << 7) | lsb.
 */
enum {
  NTS1_PARAM_OSC_TYPE = 0,
  NTS1_PARAM_OSC_SHAPE = 1,
  NTS1_PARAM_OSC_SHIFT_SHAPE = 2,
  NTS1_PARAM_OSC_LFO_RATE = 3,
  NTS1_PARAM_OSC_LFO_DEPTH = 4,
  NTS1_PARAM_OSC_EDIT = 5, /* sub-ID 0..5 */

  NTS1_PARAM_AMPEG_TYPE = 6,
  NTS1_PARAM_AMPEG_ATTACK = 7,
  NTS1_PARAM_AMPEG_RELEASE = 8,
  NTS1_PARAM_AMPEG_LFO_RATE = 9,
  NTS1_PARAM_AMPEG_LFO_DEPTH = 10,
  NTS1_PARAM_AMPEG_UNUSED3 = 11,

  NTS1_PARAM_FILT_TYPE = 12,
  NTS1_PARAM_FILT_CUTOFF = 13,
  NTS1_PARAM_FILT_PEAK = 14,
  NTS1_PARAM_FILT_LFO_RATE = 15,
  NTS1_PARAM_FILT_LFO_DEPTH = 16,
  NTS1_PARAM_FILT_UNUSED3 = 17,

  NTS1_PARAM_MOD_TYPE = 18,
  NTS1_PARAM_MOD_TIME = 19,
  NTS1_PARAM_MOD_DEPTH = 20,
  NTS1_PARAM_MOD_UNUSED1 = 21,
  NTS1_PARAM_MOD_UNUSED2 = 22,
  NTS1_PARAM_MOD_UNUSED3 = 23,

  NTS1_PARAM_DEL_TYPE = 24,
  NTS1_PARAM_DEL_TIME = 25,
  NTS1_PARAM_DEL_DEPTH = 26,
  NTS1_PARAM_DEL_UNUSED1 = 27,
  NTS1_PARAM_DEL_MIX = 28,
  NTS1_PARAM_DEL_UNUSED3 = 29,

  NTS1_PARAM_REV_TYPE = 30,
  NTS1_PARAM_REV_TIME = 31,
  NTS1_PARAM_REV_DEPTH = 32,
  NTS1_PARAM_REV_UNUSED1 = 33,
  NTS1_PARAM_REV_MIX = 34,
  NTS1_PARAM_REV_UNUSED3 = 35,

  NTS1_PARAM_ARP_PATTERN = 36,
  NTS1_PARAM_ARP_INTERVALS = 37,
  NTS1_PARAM_ARP_LENGTH = 38,
  NTS1_PARAM_ARP_STATE = 39,
  NTS1_PARAM_ARP_TEMPO = 40,

  NTS1_PARAM_SYS_VERSION = 41, /* read-only */
  NTS1_PARAM_SYS_GLOBAL = 42,  /* sub-ID 0..9 */

  NTS1_PARAM_INVALID = 0x7F
};

#define NTS1_PARAM_SUBID_INVALID 0x0Fu

/* Sub-IDs for NTS1_PARAM_SYS_GLOBAL. */
enum {
  NTS1_GLOBAL_INPUT_ROUTE = 0,
  NTS1_GLOBAL_INPUT_TRIM = 1,
  NTS1_GLOBAL_SYNCOUT_POLARITY = 2,
  NTS1_GLOBAL_SYNCIN_POLARITY = 3,
  NTS1_GLOBAL_TEMPO_RANGE = 4,
  NTS1_GLOBAL_CLOCK_SOURCE = 5,
  NTS1_GLOBAL_SHORT_MESSAGE = 6,
  NTS1_GLOBAL_MIDI_ROUTE = 7,
  NTS1_GLOBAL_MIDI_CHANNEL = 8,
  NTS1_GLOBAL_SYNC_STEP = 9
};

/* edit_param_desc.value_type values. */
enum {
  NTS1_EDIT_TYPE_PERCENT = 0,
  NTS1_EDIT_TYPE_PERCENT_BIPOLAR = 1,
  NTS1_EDIT_TYPE_SELECT = 2
};

typedef struct {
  uint8_t main_id;
  uint8_t sub_id;
  uint8_t param_count;
  char name[14]; /* wire carries 13 bytes; always NUL-terminated here */
} nts1_unit_desc_t;

typedef struct {
  uint8_t main_id;
  uint8_t sub_id;
  uint8_t value_type;
  int8_t min_value;
  int8_t max_value;
  char name[14]; /* wire carries 13 bytes; always NUL-terminated here */
} nts1_edit_param_desc_t;

typedef struct {
  uint8_t req_id;
  uint8_t main_id;
  uint8_t sub_id;
  uint16_t value; /* little-endian on the wire */
} nts1_value_t;

typedef struct {
  void (*note_off)(void *user, uint8_t note);
  void (*note_on)(void *user, uint8_t note, uint8_t velocity);
  void (*step_tick)(void *user);
  void (*unit_desc)(void *user, const nts1_unit_desc_t *desc);
  void (*edit_param_desc)(void *user, const nts1_edit_param_desc_t *desc);
  void (*value)(void *user, const nts1_value_t *value);
  void (*param_change)(void *user, uint8_t param_id, uint8_t sub_id,
                       uint16_t value);
  void (*panel_id_assigned)(void *user, uint8_t panel_id);
  void (*display_char)(void *user, uint8_t index, uint8_t segments);
} nts3_panel_handlers_t;

typedef struct nts3_panel {
  const nts3_panel_handlers_t *handlers;
  void *user;
  uint8_t panel_id; /* 0..7 */
  uint8_t variant;  /* nts1_variant_t */

  /* TX ring: written by the main loop, read by the SPI ISR. */
  volatile uint16_t tx_head;
  volatile uint16_t tx_tail;
  uint8_t tx_buf[NTS3_PANEL_TX_CAP];

  /* RX ring: written by the SPI ISR, read by the main loop. */
  volatile uint16_t rx_head;
  volatile uint16_t rx_tail;
  uint8_t rx_buf[NTS3_PANEL_RX_CAP];

  /* Receive parser state. */
  uint8_t rx_cmd;
  uint8_t frame_len;
  uint8_t frame[64];   /* data bytes after the status byte */
  uint8_t decoded[64]; /* 7-bit words unpacked to bytes */
  uint8_t display[6];  /* 7-segment bytes from main command 2 */
  uint8_t display_valid; /* bit per display position */
} nts3_panel_t;

/* Init handler. handlers may be NULL. */
void nts3_panel_init(nts3_panel_t *p, const nts3_panel_handlers_t *handlers,
                     void *user);
void nts3_panel_set_variant(nts3_panel_t *p, nts1_variant_t variant);

/* SPI RX: one byte from the main board. */
void nts3_panel_rx_byte(nts3_panel_t *p, uint8_t byte);

/* SPI TX: next byte to send, or dummy. */
uint8_t nts3_panel_tx_byte(nts3_panel_t *p);

/* Parse RX bytes and call handlers. Call from main loop. */
void nts3_panel_poll(nts3_panel_t *p);

/* True when PANEL_ACK can be high. */
bool nts3_panel_ack_ready(const nts3_panel_t *p);
uint8_t nts3_panel_tx_frame_len(nts3_panel_t *p);

/* --- Messages from the panel to the main board --------------------------- */

bool nts3_panel_note_on(nts3_panel_t *p, uint8_t note, uint8_t velocity);
bool nts3_panel_note_off(nts3_panel_t *p, uint8_t note);
bool nts3_panel_param_change(nts3_panel_t *p, uint8_t param_id,
                             uint8_t sub_id, uint16_t value);

bool nts3_panel_raw(nts3_panel_t *p, const uint8_t *frame, size_t len);
bool nts3_panel_request_unit_count(nts3_panel_t *p, uint8_t unit_type_id);
bool nts3_panel_request_unit_desc(nts3_panel_t *p, uint8_t unit_type_id,
                                  uint8_t index);
bool nts3_panel_request_edit_param_desc(nts3_panel_t *p, uint8_t index);
bool nts3_panel_request_edit_param_desc_for(nts3_panel_t *p,
                                            uint8_t unit_type_id,
                                            uint8_t index);
bool nts3_panel_request_value(nts3_panel_t *p, uint8_t param_id,
                              uint8_t sub_id);
bool nts3_panel_request_sys_version(nts3_panel_t *p);

#ifdef __cplusplus
}
#endif

#endif /* NTS3_PANEL_H */
