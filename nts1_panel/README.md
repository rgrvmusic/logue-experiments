NTS-1 panel example
==================

Adafruit CLUE controller for the NTS-1 custom panel interface and BLE MIDI.

## Contents

- [clue/](clue/clue.ino): Adafruit CLUE Arduino firmware.
- [web/](web/README.md): browser control page with Web MIDI, Web Bluetooth and SysEx.

## Firmware loop

1. Read BLE MIDI bytes and send notes to the NTS-1 panel queue.
2. Service panel SPIS and process received panel values.
3. Poll NTS-1 parameters.
4. Update one display cell only when MIDI and notes are idle.

Display drawing pauses SPIS around each update so panel frames stay aligned.
