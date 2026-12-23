/* NTS-1 panel protocol handler. See README.md.
 * SPDX-License-Identifier: BSD-3-Clause */
#include "nts3_panel.h"

#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#define NTS1_BARRIER() __asm__ volatile("" ::: "memory")
#else
#define NTS1_BARRIER() ((void)0)
#endif

/* --- small helpers ------------------------------------------------------- */

static uint16_t ring_advance(uint16_t index, uint16_t capacity) {
  ++index;
  return (index == capacity) ? 0u : index;
}

static uint16_t ring_used(uint16_t head, uint16_t tail, uint16_t capacity) {
  return (tail >= head) ? (uint16_t)(tail - head)
                        : (uint16_t)(capacity - head + tail);
}

/* Panel status byte: 1, end-mark, panel ID (3 bits), command (3 bits). */
static uint8_t panel_status(const nts3_panel_t *p, uint8_t cmd) {
  return (uint8_t)(0xC0u | ((p->panel_id & 0x07u) << 3) | (cmd & 0x07u));
}

static uint8_t panel_dummy(const nts3_panel_t *p) {
  return panel_status(p, NTS3_PANEL_CMD_DUMMY);
}

static bool tx_push(nts3_panel_t *p, const uint8_t *frame, size_t len) {
  const uint16_t head = p->tx_head;
  const uint16_t tail = p->tx_tail;
  const uint16_t used = ring_used(head, tail, NTS3_PANEL_TX_CAP);
  const uint16_t free_bytes = (uint16_t)(NTS3_PANEL_TX_CAP - 1u - used);

  if (len > free_bytes) {
    return false;
  }

  for (size_t i = 0; i < len; ++i) {
    uint16_t pos = (uint16_t)(tail + i);
    if (pos >= NTS3_PANEL_TX_CAP) {
      pos = (uint16_t)(pos - NTS3_PANEL_TX_CAP);
    }
    p->tx_buf[pos] = frame[i];
  }

  /* Publish the whole frame at once so the ISR never sends a partial frame. */
  NTS1_BARRIER();
  p->tx_tail = (uint16_t)((tail + len) % NTS3_PANEL_TX_CAP);
  return true;
}

static bool tx_push_event(nts3_panel_t *p, uint8_t event_id, uint8_t msb,
                          uint8_t lsb) {
  const uint8_t frame[4] = {
      panel_status(p, NTS3_PANEL_CMD_EVENT),
      (uint8_t)(event_id & 0x7Fu),
      (uint8_t)(msb & 0x7Fu),
      (uint8_t)(lsb & 0x7Fu),
  };
  return tx_push(p, frame, sizeof(frame));
}

static bool tx_push_other(nts3_panel_t *p, uint8_t subcmd,
                          const uint8_t *payload, size_t payload_len) {
  uint8_t frame[8];
  const size_t total = 3u + payload_len;

  if (total > sizeof(frame)) {
    return false;
  }

  frame[0] = panel_status(p, NTS3_PANEL_CMD_OTHER);
  frame[1] = (uint8_t)total; /* includes status and size bytes */
  frame[2] = subcmd;
  if (payload_len != 0) {
    memcpy(&frame[3], payload, payload_len);
  }
  return tx_push(p, frame, total);
}

static bool tx_push_version(nts3_panel_t *p) {
  static const uint8_t payload[2] = {0x01u, 0x00u};
  return tx_push_other(p, NTS1_TX_OTHER_VERSION, payload, sizeof(payload));
}

static bool tx_push_bootmode(nts3_panel_t *p) {
  static const uint8_t payload[1] = {0x00u};
  return tx_push_other(p, NTS1_TX_OTHER_BOOTMODE, payload, sizeof(payload));
}

static bool tx_push_ack(nts3_panel_t *p) {
  return tx_push_other(p, NTS1_TX_OTHER_ACK, NULL, 0);
}

/* Unpack 7-bit words to bytes, LSB first. Returns floor(words * 7 / 8). */
static size_t unpack_7to8(uint8_t *dst, const uint8_t *src, size_t words) {
  const size_t bytes = (words * 7u) / 8u;

  for (size_t i = 0; i < bytes; ++i) {
    dst[i] = 0;
  }
  for (size_t w = 0; w < words; ++w) {
    const uint8_t value = (uint8_t)(src[w] & 0x7Fu);
    for (size_t bit = 0; bit < 7u; ++bit) {
      if (((value >> bit) & 1u) == 0) {
        continue;
      }
      const size_t out_bit = w * 7u + bit;
      const size_t byte_index = out_bit / 8u;
      if (byte_index < bytes) {
        dst[byte_index] |= (uint8_t)(1u << (out_bit % 8u));
      }
    }
  }
  return bytes;
}

/* --- receive parser ------------------------------------------------------ */

static void parser_reset(nts3_panel_t *p) {
  p->rx_cmd = 0;
  p->frame_len = 0;
}

static void handle_rx_param(nts3_panel_t *p) {
  const uint8_t param_id = p->frame[0] & 0x7Fu;
  const uint8_t sub_id = p->frame[1] & 0x7Fu;
  const uint16_t value =
      (uint16_t)(((uint16_t)(p->frame[2] & 0x7Fu) << 7) |
                 (uint16_t)(p->frame[3] & 0x7Fu));

  if (p->handlers != NULL && p->handlers->param_change != NULL) {
    p->handlers->param_change(p->user, param_id, sub_id, value);
  }
}

static void handle_rx_event(nts3_panel_t *p, uint8_t size) {
  const uint8_t event_id = p->frame[1] & 0x7Fu;
  const size_t words = (size >= 3u) ? (size_t)(size - 3u) : 0u;
  const size_t bytes = unpack_7to8(p->decoded, &p->frame[2], words);

  switch (event_id) {
  case NTS1_RX_EV_NOTE_OFF:
    if (bytes >= 2u && p->handlers != NULL &&
        p->handlers->note_off != NULL) {
      p->handlers->note_off(p->user, p->decoded[0]);
    }
    break;

  case NTS1_RX_EV_NOTE_ON:
    if (bytes >= 2u && p->handlers != NULL && p->handlers->note_on != NULL) {
      p->handlers->note_on(p->user, p->decoded[0], p->decoded[1]);
    }
    break;

  case NTS1_RX_EV_STEP_TICK:
    if (p->handlers != NULL && p->handlers->step_tick != NULL) {
      p->handlers->step_tick(p->user);
    }
    break;

  case NTS1_RX_EV_UNIT_DESC:
    if (bytes >= 16u && p->handlers != NULL &&
        p->handlers->unit_desc != NULL) {
      nts1_unit_desc_t desc;
      desc.main_id = p->decoded[0];
      desc.sub_id = p->decoded[1];
      desc.param_count = p->decoded[2];
      memcpy(desc.name, &p->decoded[3], 13u);
      desc.name[13] = '\0';
      p->handlers->unit_desc(p->user, &desc);
    }
    break;

  case NTS1_RX_EV_EDIT_PARAM_DESC:
    if (bytes >= 18u && p->handlers != NULL &&
        p->handlers->edit_param_desc != NULL) {
      nts1_edit_param_desc_t desc;
      desc.main_id = p->decoded[0];
      desc.sub_id = p->decoded[1];
      desc.value_type = p->decoded[2];
      desc.min_value = (int8_t)p->decoded[3];
      desc.max_value = (int8_t)p->decoded[4];
      memcpy(desc.name, &p->decoded[5], 13u);
      desc.name[13] = '\0';
      p->handlers->edit_param_desc(p->user, &desc);
    }
    break;

  case NTS1_RX_EV_VALUE:
    if (bytes >= 16u && p->handlers != NULL &&
        p->handlers->value != NULL) {
      nts1_value_t value;
      value.req_id = p->decoded[0];
      value.main_id = p->decoded[1];
      value.sub_id = p->decoded[2];
      value.value =
          (uint16_t)((uint16_t)p->decoded[4] |
                     ((uint16_t)p->decoded[5] << 8));
      p->handlers->value(p->user, &value);
    }
    break;

  default:
    break;
  }
}

static void handle_rx_display(nts3_panel_t *p) {
  const uint8_t b1 = p->frame[0];
  const uint8_t b2 = p->frame[1];
  const uint8_t index = (uint8_t)(b1 & 0x3fu);
  if (index >= 6u) return;
  p->display[index] = (uint8_t)(((b1 & 0x40u) << 1) | (b2 & 0x7fu));
  p->display_valid |= (uint8_t)(1u << index);
  if (p->handlers != NULL && p->handlers->display_char != NULL) {
    p->handlers->display_char(p->user, index, p->display[index]);
  }
}

static void handle_rx_other(nts3_panel_t *p, uint8_t size) {
  const uint8_t msgid = p->frame[1] & 0x7Fu;
  const uint8_t *payload = &p->frame[2];

  switch (msgid) {
  case NTS1_RX_OTHER_SET_PANEL_ID:
    /* Reference parser accepts only size == 4 for allocation. */
    if (size == 4u) {
      p->panel_id = (uint8_t)(payload[0] & 0x07u);
      (void)tx_push_version(p);
      (void)tx_push_bootmode(p);
      if (p->handlers != NULL && p->handlers->panel_id_assigned != NULL) {
        p->handlers->panel_id_assigned(p->user, p->panel_id);
      }
    }
    break;

  case NTS1_RX_OTHER_STATUS_REQ:
    (void)tx_push_bootmode(p);
    break;

  case NTS1_RX_OTHER_ACK_REQ:
    (void)tx_push_ack(p);
    break;

  default:
    break;
  }
}

static void parser_feed(nts3_panel_t *p, uint8_t byte) {
  if ((byte & 0x80u) != 0u) {
    /* Status byte.  Bit 6/end-mark is deliberately ignored on receive. */
    const uint8_t clean = (uint8_t)(byte & ~0x40u);

    parser_reset(p);
    if (clean == 0xBEu) {
      /* Panel-ID allocation is accepted regardless of the current ID. */
      p->rx_cmd = NTS3_PANEL_CMD_OTHER;
    } else {
      /* The mkII main board tags messages with panel ID 0. Accept commands
       * regardless of the address bits so a panel that booted before the
       * main board still receives the descriptor and value replies. */
      p->rx_cmd = (uint8_t)(clean & 0x07u);
    }
    return;
  }

  if (p->rx_cmd == 0) {
    return; /* data outside a message */
  }
  if (p->frame_len >= sizeof(p->frame)) {
    parser_reset(p);
    return;
  }

  p->frame[p->frame_len++] = byte;

  switch (p->rx_cmd) {
  case NTS3_PANEL_CMD_DISPLAY:
    if (p->frame_len == 2u) {
      handle_rx_display(p);
      parser_reset(p);
    }
    break;

  case NTS3_PANEL_CMD_PARAM:
    if (p->frame_len == 4u) {
      handle_rx_param(p);
      parser_reset(p);
    }
    break;

  case NTS3_PANEL_CMD_EVENT:
  case NTS3_PANEL_CMD_OTHER: {
    if (p->frame_len < 1u) {
      break;
    }
    const uint8_t size = p->frame[0];
    if (size < 3u || (size_t)(size - 1u) > sizeof(p->frame)) {
      parser_reset(p);
      break;
    }
    if (p->frame_len >= (uint8_t)(size - 1u)) {
      /* "size" counts status + size + body, so size-1 data bytes follow. */
      if (p->rx_cmd == NTS3_PANEL_CMD_EVENT) {
        handle_rx_event(p, size);
      } else {
        handle_rx_other(p, size);
      }
      parser_reset(p);
    }
    break;
  }

  default:
    parser_reset(p);
    break;
  }
}

/* --- public API ---------------------------------------------------------- */

void nts3_panel_init(nts3_panel_t *p, const nts3_panel_handlers_t *handlers,
                     void *user) {
  memset(p, 0, sizeof(*p));
  p->handlers = handlers;
  p->user = user;
  p->panel_id = 0;
  p->variant = NTS1_VARIANT_MK1;
}

void nts3_panel_set_variant(nts3_panel_t *p, nts1_variant_t variant) {
  p->variant = (uint8_t)variant;
  if (variant == NTS1_VARIANT_MK2) p->panel_id = 0;
}

void nts3_panel_rx_byte(nts3_panel_t *p, uint8_t byte) {
  const uint16_t tail = p->rx_tail;
  const uint16_t next = ring_advance(tail, NTS3_PANEL_RX_CAP);

  if (next == p->rx_head) {
    return; /* RX ring full: caller should have deasserted ACK */
  }
  p->rx_buf[tail] = byte;
  NTS1_BARRIER();
  p->rx_tail = next;
}

uint8_t nts3_panel_tx_byte(nts3_panel_t *p) {
  const uint16_t head = p->tx_head;

  if (head == p->tx_tail) {
    return panel_dummy(p);
  }
  const uint8_t byte = p->tx_buf[head];
  NTS1_BARRIER();
  p->tx_head = ring_advance(head, NTS3_PANEL_TX_CAP);
  return byte;
}

void nts3_panel_poll(nts3_panel_t *p) {
  while (p->rx_head != p->rx_tail) {
    const uint16_t head = p->rx_head;
    const uint8_t byte = p->rx_buf[head];
    NTS1_BARRIER();
    p->rx_head = ring_advance(head, NTS3_PANEL_RX_CAP);
    parser_feed(p, byte);
  }
}

bool nts3_panel_ack_ready(const nts3_panel_t *p) {
  const uint16_t used =
      ring_used(p->rx_head, p->rx_tail, NTS3_PANEL_RX_CAP);
  const uint16_t free_bytes = (uint16_t)(NTS3_PANEL_RX_CAP - 1u - used);
  return free_bytes > NTS3_PANEL_RX_MARGIN;
}

bool nts3_panel_note_on(nts3_panel_t *p, uint8_t note, uint8_t velocity) {
  return tx_push_event(p, NTS1_TX_EV_NOTE_ON, note & 0x7Fu,
                       velocity & 0x7Fu);
}

bool nts3_panel_note_off(nts3_panel_t *p, uint8_t note) {
  return tx_push_event(p, NTS1_TX_EV_NOTE_OFF, note & 0x7Fu, 0x00u);
}

bool nts3_panel_param_change(nts3_panel_t *p, uint8_t param_id,
                             uint8_t sub_id, uint16_t value) {
  const uint8_t frame[5] = {
      panel_status(p, NTS3_PANEL_CMD_PARAM),
      (uint8_t)(param_id & 0x7Fu),
      (uint8_t)(sub_id & 0x7Fu),
      (uint8_t)((value >> 7) & 0x7Fu),
      (uint8_t)(value & 0x7Fu),
  };
  return tx_push(p, frame, sizeof(frame));
}

bool nts3_panel_raw(nts3_panel_t *p, const uint8_t *frame, size_t len) { return tx_push(p, frame, len); }

bool nts3_panel_request_unit_count(nts3_panel_t *p, uint8_t unit_type_id) {
  return tx_push_event(p, NTS1_TX_EV_REQ_UNIT_COUNT, unit_type_id, 0x00u);
}

bool nts3_panel_request_unit_desc(nts3_panel_t *p, uint8_t unit_type_id,
                                  uint8_t index) {
  return tx_push_event(p, NTS1_TX_EV_REQ_UNIT_DESC, unit_type_id, index);
}

bool nts3_panel_request_edit_param_desc_for(nts3_panel_t *p,
                                            uint8_t unit_type_id,
                                            uint8_t index) {
  return tx_push_event(p, NTS1_TX_EV_REQ_EDIT_PARAM_DESC,
                       unit_type_id, index);
}

bool nts3_panel_request_edit_param_desc(nts3_panel_t *p, uint8_t index) {
  return nts3_panel_request_edit_param_desc_for(p, NTS1_PARAM_OSC_TYPE, index);
}

bool nts3_panel_request_value(nts3_panel_t *p, uint8_t param_id,
                              uint8_t sub_id) {
  return tx_push_event(p, NTS1_TX_EV_REQ_VALUE, param_id, sub_id);
}

bool nts3_panel_request_sys_version(nts3_panel_t *p) {
  return tx_push_event(p, NTS1_TX_EV_REQ_VALUE, NTS1_PARAM_SYS_VERSION,
                       0x00u);
}
