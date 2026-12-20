NTS-1 CLUE web control
======================

Small Web MIDI page for the Adafruit CLUE panel test. It uses the same
Regroove visual style as the RePICO web interface.

Run
---

```sh
cd ~/Projects/gbraad-music/logue-experiments/nts1_panel/web
python3 -m http.server 8000
```

Open <http://localhost:8000> in Chrome or Chromium. Web MIDI needs a secure
context: http://localhost or https. A plain http:// LAN address will not work.
For a phone or another computer, serve the page over HTTPS or add the origin
in chrome://flags/#unsafely-treat-insecure-origin-as-secure. Allow SysEx
permission when the browser asks.

On desktop, connect the CLUE over BLE MIDI so the OS exposes the `NTS1-CLUE`
MIDI port. Select that port and press Connect MIDI.

On a phone, Web MIDI does not scan BLE MIDI. Use the Connect Bluetooth
button. Use Chrome on Android over HTTPS and press Connect Bluetooth. iOS Safari has no Web Bluetooth and cannot use this
fallback. The page then:

- Reads the ten NTS-1 parameter values and six unit types over SysEx.
- Turns the ten parameter knobs into NTS-1 parameter changes.
- Changes OSC, AMPEG, FILT, MOD, DEL and REV unit types with the `-` and `+`
  buttons.
- Plays notes from the on-screen keyboard.

SysEx protocol
--------------

Header: `F0 7D 01`, then command, then data, then `F7`. All data bytes are
7-bit. Values are little-endian 7-bit pairs: low 7 bits, then high 7 bits.

| Command | Direction | Data | Meaning |
|---|---|---|---|
| `01` | web to CLUE | none | Ping. Reply `41` plus `NTS1CLUE`. |
| `02` | web to CLUE | none | Read all values. |
| `03` | web to CLUE | `idx lo hi` | Set tracked parameter 0 to 9. Reply `43 idx`. |
| `04` | web to CLUE | `unit type` | Set unit type 0 to 5 to an index. Reply `44 unit type`. |
| `42` | CLUE to web | `panelId count (lo hi)...` | Ten parameter values, then six unit types. |

The CLUE translates these commands into the NTS-1 panel protocol. Note on and
note off are sent as normal MIDI messages over the same BLE MIDI connection.
