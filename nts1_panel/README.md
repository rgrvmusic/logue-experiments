NTS-1 panel example
==================

Adafruit CLUE controller for the NTS-1 custom panel interface and BLE MIDI.

## Wiring

NTS-1 main board connectors: CN1A (power, handshake) and CN2A (SPI).
Pin 1 and pin 7 on both connectors are GND. Logic level is 3.3 V.

| CLUE pad | nRF pin | NTS-1 connector | Pin | Signal |
|---|---:|---|---:|---|
| P13 | P0.08 | CN2A | 2 | CK_PNL, SPI clock from NTS-1 |
| P15 | P0.26 | CN2A | 3 | RX_PNL, MOSI to NTS-1 |
| P14 | P0.06 | CN2A | 4 | TX_PNL, MISO from NTS-1 |
| P12 | P0.31 | CN1A | 5 | PANEL_ACK, panel ready output |
| P9 | P0.27 | CN1A | 6 | Presence pull-up, driven high by firmware |
| GND | - | CN1A, CN2A | 1, 7 | Common ground |

Local jumper on the CLUE:

| Pad | Signal |
|---|---|
| P3 (P0.28) | CSN drive output |
| P2 (P0.03) | SPIS CSN input |

Connect P3 to P2. The NTS-1 has no chip select; the firmware generates CSN edges
locally for the nRF52840 SPIS peripheral.

The CLUE is powered from USB. Use a common ground. Do not short the CLUE 3.3 V
rail to CN1A pin 2. No external pull resistors are required. The onboard CLUE
TFT is used directly.

SPI settings: slave, mode 3, LSB first, 8 bit, about 1 MHz.

## Contents

- [clue/](clue/clue.ino): Adafruit CLUE Arduino firmware.
- [web/](web/README.md): browser control page with Web MIDI, Web Bluetooth and SysEx.

## Firmware loop

1. Read BLE MIDI bytes and send notes to the NTS-1 panel queue.
2. Service panel SPIS and process received panel values.
3. Poll NTS-1 parameters.
4. Update one display cell only when MIDI and notes are idle.

Display drawing pauses SPIS around each update so panel frames stay aligned.
