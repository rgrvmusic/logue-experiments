#!/usr/bin/env node
/* Command line access to the NTS-3 CLUE panel SysEx protocol and the
 * NTS-3 USB MIDI verification path. */

import { execFileSync, spawnSync } from 'node:child_process';
import fs from 'node:fs';
import {
    CMD,
    SLOT_COUNT,
    PARAM_COUNT,
    FIELD_COUNT,
    FIELD_NAMES,
    ROUTING_NAMES,
    Nts3PanelClient,
    TouchPad,
    BpmClock,
    Nts3MidiControl,
    encodeSysEx,
    parseNts3ProgramDump,
} from './nts3panel.js';

const SYS_SLEEP = new Int32Array(new SharedArrayBuffer(4));

function sleep(ms) {
    Atomics.wait(SYS_SLEEP, 0, 0, ms);
}

function hexOf(bytes) {
    return Array.from(bytes, (b) => b.toString(16).padStart(2, '0').toUpperCase()).join(' ');
}

function parseHex(text) {
    const out = [];
    for (const token of String(text || '').split(/\s+/)) {
        if (/^[0-9a-fA-F]{2}$/.test(token)) out.push(parseInt(token, 16));
    }
    return out;
}

function listAlsaPorts() {
    let text = '';
    try {
        text = execFileSync('amidi', ['-l'], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] });
    } catch (err) {
        throw new Error('cannot list ALSA MIDI ports with amidi: ' + (err.message || err));
    }
    const ports = [];
    for (const line of text.split('\n')) {
        const match = /^(I|O|IO)\s+(\S+)\s*(.*)$/.exec(line.trim());
        if (!match) continue;
        const [, direction, address, name] = match;
        const addr = /^hw:(\d+),(\d+),(\d+)$/.exec(address);
        if (!addr) continue;
        const card = Number(addr[1]);
        const device = Number(addr[2]);
        const subdevice = Number(addr[3]);
        ports.push({
            direction,
            address,
            card,
            device,
            subdevice,
            name: name.trim() || address,
            rawPath: '/dev/snd/midiC' + card + 'D' + device,
        });
    }
    return ports;
}

function findPanelPort(ports) {
    return ports.find((p) => /NTS3-CLUE/i.test(p.name) || /\bCLUE\b/i.test(p.name));
}

function findNts3Port(ports) {
    const matches = ports.filter((p) => /NTS-?3|kaoss/i.test(p.name) && !/clue/i.test(p.name));
    if (!matches.length) return null;
    return matches.find((p) => p.subdevice === 1) || matches[0];
}

class RawMidiPort {
    constructor(path) {
        this.path = path;
        this.fd = fs.openSync(path, fs.constants.O_RDWR | fs.constants.O_NONBLOCK);
    }

    write(bytes) {
        fs.writeSync(this.fd, Buffer.from(bytes));
    }

    drain(onBytes) {
        const buffer = Buffer.alloc(4096);
        for (;;) {
            try {
                const n = fs.readSync(this.fd, buffer, 0, buffer.length, null);
                if (n <= 0) return;
                onBytes(buffer.subarray(0, n));
            } catch (err) {
                if (err.code === 'EAGAIN' || err.code === 'EWOULDBLOCK') return;
                throw err;
            }
        }
    }

    close() {
        if (this.fd !== null) {
            try { fs.closeSync(this.fd); } catch (err) { /* already closed */ }
            this.fd = null;
        }
    }
}

class PanelLink {
    constructor(port) {
        this.port = port;
        this.lastEvent = null;
        this.lastLog = null;
        this.frames = [];
        this.client = new Nts3PanelClient({
            send: (bytes) => {
                this.port.write(bytes);
                return true;
            },
            onLog: (text, cls) => {
                this.lastLog = { text, cls };
                if (this.options.verbose) console.error(text);
            },
            onChange: (event) => {
                this.lastEvent = event;
            },
        });
        this.options = {};
    }

    pump() {
        this.port.drain((chunk) => {
            this.frames.push(...chunk);
            this.client.feedMidiData(chunk);
        });
    }

    waitEvent(action, predicate, timeoutMs) {
        this.lastEvent = null;
        action();
        const end = Date.now() + timeoutMs;
        while (Date.now() < end) {
            this.pump();
            if (this.lastEvent && predicate(this.lastEvent)) return true;
            sleep(3);
        }
        this.pump();
        return !!(this.lastEvent && predicate(this.lastEvent));
    }

    waitUntil(action, predicate, timeoutMs) {
        action();
        const end = Date.now() + timeoutMs;
        while (Date.now() < end) {
            this.pump();
            if (predicate()) return true;
            sleep(10);
        }
        this.pump();
        return predicate();
    }

    close() {
        this.port.close();
    }
}

function printSlot(client, slot) {
    const data = client.slots[slot];
    const fields = data.fields.map((v, i) => FIELD_NAMES[i] + '=' + (v === null ? '--' : v));
    console.log('slot ' + slot + ' fields: ' + fields.join(' '));
    const params = data.params.map((v, i) => {
        const info = data.info;
        const name = info.count > 0 && i < info.count && info.names[i] ? info.names[i] : 'P' + (i + 1);
        return name + '=' + (v === null ? '--' : v);
    });
    console.log('slot ' + slot + ' params: ' + params.join(' '));
}

function printInfo(client, slot) {
    const info = client.slots[slot].info;
    console.log('fx: ' + (info.fx || '--'));
    for (let p = 0; p < info.count; p++) {
        console.log(
            'param ' + p + ': ' + info.names[p] +
            ' min=' + info.min[p] + ' max=' + info.max[p] +
            ' assign=' + info.assign[p] + ' curve=' + info.curve[p]
        );
    }
}

function parseOptions(argv) {
    const options = {
        timeout: 1500,
        channel: 1,
        panelPort: process.env.NTS3PANEL_PORT || '',
        nts3Port: process.env.NTS3_MIDI_PORT || '',
        verbose: false,
        json: false,
    };
    const rest = [];
    for (let i = 0; i < argv.length; i++) {
        const arg = argv[i];
        if (arg === '--panel-port') options.panelPort = argv[++i];
        else if (arg === '--nts3-port') options.nts3Port = argv[++i];
        else if (arg === '--timeout') options.timeout = Number(argv[++i]);
        else if (arg === '--channel') options.channel = Number(argv[++i]);
        else if (arg === '--verbose' || arg === '-v') options.verbose = true;
        else if (arg === '--json') options.json = true;
        else rest.push(arg);
    }
    return { options, rest };
}

function parseOnOff(text) {
    if (/^(on|1|true|yes)$/i.test(text)) return true;
    if (/^(off|0|false|no)$/i.test(text)) return false;
    throw new Error('expected on or off: ' + text);
}

function openTransports(options) {
    const ports = listAlsaPorts();
    const panelPort = findPanelPort(ports);
    const nts3Port = findNts3Port(ports);
    const panelPath = options.panelPort || (panelPort ? panelPort.rawPath : '');
    const nts3Address = options.nts3Port || (nts3Port ? nts3Port.address : '');
    return { ports, panelPort, nts3Port, panelPath, nts3Address };
}

function sendNts3(address, bytes) {
    if (!address) throw new Error('NTS-3 USB MIDI port not found; use --nts3-port hw:C,D,S');
    const result = spawnSync('amidi', ['-p', address, '-S', hexOf(bytes)], { encoding: 'utf8' });
    if (result.status !== 0) {
        throw new Error('amidi send failed on ' + address + ': ' + String(result.stderr || result.stdout).trim());
    }
}

function readNts3Program(address, timeoutMs) {
    if (!address) throw new Error('NTS-3 USB MIDI port not found; use --nts3-port hw:C,D,S');
    const seconds = Math.max(0.2, timeoutMs / 1000);
    const result = spawnSync('amidi', [
        '-p', address,
        '-S', 'F0 42 30 00 01 72 10 F7',
        '-d', '-t', String(seconds),
    ], { encoding: 'utf8', timeout: timeoutMs + 1500 });
    if (result.status !== 0) {
        throw new Error('amidi read failed on ' + address + ': ' + String(result.stderr || result.stdout).trim());
    }
    const bytes = parseHex(result.stdout);
    for (let i = 0; i < bytes.length; i++) {
        if (bytes[i] !== 0xF0) continue;
        const end = bytes.indexOf(0xF7, i + 1);
        if (end < 0) break;
        const frame = bytes.slice(i, end + 1);
        const program = parseNts3ProgramDump(frame);
        if (program) return program;
        i = end;
    }
    return null;
}

function printProgram(program) {
    if (!program) {
        console.log('no program dump');
        return;
    }
    console.log('program: ' + (program.name || '--'));
    console.log('routing: ' + program.routing + ' (' + program.routingName + ')');
    program.slots.forEach((slot, i) => {
        const flags = [];
        if (slot.on) flags.push('on');
        if (slot.frozen) flags.push('frozen');
        if (slot.depthFreeze) flags.push('depth-freeze');
        if (slot.releaseMode) flags.push('release');
        console.log(
            'FX' + (i + 1) + ': ' + (slot.name || '--') +
            ' flags=0x' + slot.flags.toString(16) +
            ' [' + (flags.length ? flags.join(',') : 'off') + ']' +
            ' x=' + slot.xPos + ' y=' + slot.yPos + ' depth=' + slot.depthPos
        );
    });
}

async function waitDelay(ms) {
    await new Promise((resolve) => setTimeout(resolve, ms));
}

async function main() {
    const { options, rest } = parseOptions(process.argv.slice(2));
    const command = rest[0] || 'help';
    const args = rest.slice(1);
    const transports = openTransports(options);

    if (command === 'help' || command === '-h' || command === '--help') {
        printHelp();
        return;
    }
    if (command === 'ports') {
        for (const p of transports.ports) {
            console.log(p.address + '  ' + p.name + '  ' + p.rawPath);
        }
        return;
    }

    let panel = null;
    let nts3Midi = null;

    const openPanel = () => {
        if (panel) return panel;
        if (!transports.panelPath) throw new Error('CLUE USB MIDI raw port not found; use --panel-port /dev/snd/midiCXDY');
        panel = new PanelLink(new RawMidiPort(transports.panelPath));
        panel.options = options;
        return panel;
    };

    const openNts3 = () => {
        if (!transports.nts3Address) throw new Error('NTS-3 USB MIDI port not found; use --nts3-port hw:C,D,S');
        if (!nts3Midi) {
            nts3Midi = new Nts3MidiControl({
                send: (bytes) => {
                    try {
                        sendNts3(transports.nts3Address, bytes);
                        return true;
                    } catch (err) {
                        console.error(err.message);
                        return false;
                    }
                },
                onLog: (text) => console.error(text),
            });
        }
        return nts3Midi;
    };

    const readSlotNow = (slot) => {
        const link = openPanel();
        if (!link.waitEvent(
            () => link.client.readSlot(slot),
            (ev) => ev.type === 'slot' && ev.slot === slot,
            options.timeout
        )) throw new Error('no slot reply from CLUE');
    };

    const pollSlot = (slot, predicate, timeout) => {
        const link = openPanel();
        const end = Date.now() + timeout;
        let nextSend = 0;
        while (Date.now() < end) {
            const now = Date.now();
            if (now >= nextSend) {
                link.client.readSlot(slot);
                nextSend = now + 120;
            }
            link.pump();
            if (predicate(link.client)) return true;
            sleep(5);
        }
        link.pump();
        return predicate(link.client);
    };

    const waitPanelWrite = (ms = 180) => {
        const link = openPanel();
        const end = Date.now() + ms;
        while (Date.now() < end) {
            link.pump();
            sleep(10);
        }
    };

    try {
        if (command === 'ping') {
            const link = openPanel();
            link.lastLog = null;
            link.client.ping();
            const end = Date.now() + options.timeout;
            while (Date.now() < end && !link.lastLog) {
                link.pump();
                sleep(5);
            }
            if (!link.lastLog) throw new Error('no ping reply from CLUE');
            console.log(link.lastLog.text);
            return;
        }

        if (command === 'read') {
            const slot = Number(args[0]);
            if (!Number.isInteger(slot) || slot < 0 || slot >= SLOT_COUNT) throw new Error('slot must be 0..3');
            const link = openPanel();
            link.waitEvent(
                () => link.client.getInfo(slot),
                (ev) => ev.type === 'info' && ev.slot === slot,
                Math.min(options.timeout, 800)
            );
            readSlotNow(slot);
            printSlot(link.client, slot);
            return;
        }

        if (command === 'info') {
            const slot = Number(args[0]);
            if (!Number.isInteger(slot) || slot < 0 || slot >= SLOT_COUNT) throw new Error('slot must be 0..3');
            const link = openPanel();
            if (!link.waitEvent(
                () => link.client.getInfo(slot),
                (ev) => ev.type === 'info' && ev.slot === slot,
                options.timeout
            )) throw new Error('no info reply from CLUE');
            printInfo(link.client, slot);
            return;
        }

        if (command === 'refresh') {
            const link = openPanel();
            link.client.refreshNames();
            const waitMs = Number(args[0] || 1000);
            const end = Date.now() + waitMs;
            while (Date.now() < end) {
                link.pump();
                sleep(20);
            }
            console.log('refresh requested');
            return;
        }

        if (command === 'prog') {
            const link = openPanel();
            if (!link.waitEvent(
                () => link.client.getProg(),
                (ev) => ev.type === 'program',
                options.timeout
            )) throw new Error('no program text reply from CLUE');
            console.log('display: ' + link.client.programInfo.display);
            return;
        }

        if (command === 'field') {
            const slot = Number(args[0]);
            const field = Number(args[1]);
            const value = Number(args[2]);
            if (!Number.isInteger(slot) || slot < 0 || slot >= SLOT_COUNT) throw new Error('slot must be 0..3');
            if (!Number.isInteger(field) || field < 0 || field >= FIELD_COUNT) throw new Error('field must be 0..11');
            if (!Number.isFinite(value)) throw new Error('value must be a number');
            const link = openPanel();
            link.client.setField(slot, field, value);
            console.log('slot ' + slot + ' ' + FIELD_NAMES[field] + ' = ' + value);
            return;
        }

        if (command === 'on' || command === 'freeze') {
            const slot = Number(args[0]);
            if (!Number.isInteger(slot) || slot < 0 || slot >= SLOT_COUNT) throw new Error('slot must be 0..3');
            const mode = args[1] || '';
            const link = openPanel();
            if (command === 'on') {
                if (/^toggle$/i.test(mode)) link.client.toggleOn(slot);
                else link.client.setOn(slot, parseOnOff(mode));
                const want = (link.client.slots[slot].fields[0] ?? 0) & 1;
                waitPanelWrite();
                if (args.includes('--wait')) {
                    pollSlot(slot, (c) => c.slots[slot].fields[0] !== null &&
                        (c.slots[slot].fields[0] & 1) === want, options.timeout);
                }
                console.log('slot ' + slot + ' ON = ' + (want ? 'on' : 'off'));
            } else {
                if (/^toggle$/i.test(mode)) link.client.toggleFreeze(slot);
                else link.client.setFreeze(slot, parseOnOff(mode));
                const want = link.client.isFrozen(slot) ? 1 : 0;
                waitPanelWrite();
                if (args.includes('--wait')) {
                    pollSlot(slot, (c) => c.slots[slot].fields[1] === want, options.timeout);
                }
                console.log('slot ' + slot + ' FREEZE = ' + (want ? 'on' : 'off'));
            }
            return;
        }

        if (command === 'param') {
            const slot = Number(args[0]);
            const param = Number(args[1]);
            const value = Number(args[2]);
            if (!Number.isInteger(slot) || slot < 0 || slot >= SLOT_COUNT) throw new Error('slot must be 0..3');
            if (!Number.isInteger(param) || param < 0 || param >= PARAM_COUNT) throw new Error('param must be 0..7');
            if (!Number.isFinite(value)) throw new Error('value must be a number');
            const link = openPanel();
            link.waitEvent(
                () => link.client.getInfo(slot),
                (ev) => ev.type === 'info' && ev.slot === slot,
                options.timeout
            );
            link.client.setParamActual(slot, param, value);
            const [min, max] = link.client.paramRange(slot, param);
            const actual = link.client.slots[slot].params[param];
            console.log('slot ' + slot + ' param ' + param + ' = ' + actual + ' (range ' + min + '..' + max + ')');
            waitPanelWrite();
            if (args.includes('--wait')) {
                const waitIdx = args.indexOf('--wait');
                const delayMs = Math.max(200, Number(args[waitIdx + 1]) || 900);
                sleep(delayMs);
                readSlotNow(slot);
                printSlot(link.client, slot);
            }
            return;
        }

        if (command === 'touch') {
            const x = Number(args[0]);
            const y = Number(args[1]);
            const down = /^(down|1|on)$/i.test(args[2] || '');
            if (!Number.isFinite(x) || !Number.isFinite(y)) throw new Error('usage: touch <x> <y> down|up');
            const link = openPanel();
            link.client.setTouch(x, y, down);
            console.log('touch ' + x + ' ' + y + ' ' + (down ? 'down' : 'up'));
            return;
        }

        if (command === 'pad') {
            const x = Number(args[0]);
            const y = Number(args[1]);
            const duration = Number(args[2] || 500);
            const latch = args.includes('--latch');
            if (!Number.isFinite(x) || !Number.isFinite(y)) throw new Error('usage: pad <x> <y> <ms> [--latch]');
            const link = openPanel();
            const touchPad = new TouchPad({
                sendTouch: (px, py, down) => link.client.setTouch(px, py, down),
                intervalMs: 70,
            });
            touchPad.press(x, y);
            await waitDelay(duration);
            if (latch) {
                touchPad.stop();
            } else {
                touchPad.release();
            }
            console.log('pad ' + x + ' ' + y + (latch ? ' latched' : ' released'));
            return;
        }

        if (command === 'wait') {
            const slot = Number(args[0]);
            const field = Number(args[1]);
            const value = Number(args[2]);
            const timeout = options.timeout;
            if (!Number.isInteger(slot) || slot < 0 || slot >= SLOT_COUNT) throw new Error('slot must be 0..3');
            if (!Number.isInteger(field) || field < 0 || field >= FIELD_COUNT) throw new Error('field must be 0..11');
            const link = openPanel();
            const ok = pollSlot(slot, (c) => c.slots[slot].fields[field] === value, timeout);
            console.log('slot ' + slot + ' ' + FIELD_NAMES[field] + ' = ' +
                link.client.slots[slot].fields[field] + (ok ? ' (matched)' : ' (timeout)'));
            process.exitCode = ok ? 0 : 1;
            return;
        }

        if (command === 'nts3') {
            const sub = args[0] || '';
            const nts3 = openNts3();
            if (sub === 'prog') {
                printProgram(readNts3Program(transports.nts3Address, options.timeout));
                return;
            }
            if (sub === 'freeze') {
                const slot = Number(args[1]);
                const on = parseOnOff(args[2]);
                nts3.setFxFreeze(slot, on, options.channel);
                console.log('NTS-3 FX' + (slot + 1) + ' freeze = ' + (on ? 'on' : 'off'));
                return;
            }
            if (sub === 'hold') {
                const slot = Number(args[1]);
                const on = parseOnOff(args[2]);
                nts3.setFxHold(slot, on, options.channel);
                console.log('NTS-3 FX' + (slot + 1) + ' hold = ' + (on ? 'on' : 'off'));
                return;
            }
            if (sub === 'on') {
                const slot = Number(args[1]);
                const on = parseOnOff(args[2]);
                nts3.setFxOn(slot, on, options.channel);
                console.log('NTS-3 FX' + (slot + 1) + ' on = ' + (on ? 'on' : 'off'));
                return;
            }
            if (sub === 'select') {
                const slot = Number(args[1]);
                const value = Number(args[2]);
                if (!Number.isInteger(slot) || slot < 0 || slot >= SLOT_COUNT) throw new Error('slot must be 0..3');
                nts3.selectEffect(slot, value, options.channel);
                console.log('NTS-3 FX' + (slot + 1) + ' select = ' + value);
                return;
            }
            if (sub === 'routing') {
                const index = Number(args[1]);
                if (!Number.isInteger(index) || index < 0 || index >= ROUTING_NAMES.length) throw new Error('routing must be 0..5');
                nts3.setRouting(index, options.channel);
                console.log('NTS-3 routing = ' + index + ' (' + ROUTING_NAMES[index] + ')');
                return;
            }
            if (sub === 'volume') {
                nts3.setMasterVolume(Number(args[1]), options.channel);
                console.log('NTS-3 volume = ' + args[1]);
                return;
            }
            if (sub === 'mute') {
                const on = parseOnOff(args[1]);
                nts3.setInputMute(on, options.channel);
                console.log('NTS-3 input mute = ' + (on ? 'on' : 'off'));
                return;
            }
            if (sub === 'clock') {
                const bpm = Number(args[1] || 120);
                const seconds = Number(args[2] || 2);
                const clock = new BpmClock({
                    sendClock: () => nts3.sendClock(),
                    getBpm: () => bpm,
                    intervalMs: 5,
                });
                clock.start();
                await waitDelay(seconds * 1000);
                clock.stop();
                console.log('NTS-3 clock ' + bpm + ' bpm for ' + seconds + ' s');
                return;
            }
            throw new Error('unknown nts3 command: ' + sub);
        }

        if (command === 'verify') {
            const check = args[0] || '';
            if (check === 'freeze') {
                const via = (() => {
                    const idx = args.indexOf('--via');
                    return idx >= 0 ? args[idx + 1] : 'panel';
                })();
                const slot = Number(args[1]);
                const on = parseOnOff(args[2]);
                if (!Number.isInteger(slot) || slot < 0 || slot >= SLOT_COUNT) throw new Error('slot must be 0..3');
                const link = openPanel();
                if (via === 'nts3') {
                    openNts3().setFxFreeze(slot, on, options.channel);
                    const timeout = options.timeout + 2500;
                    const ok = pollSlot(slot, (c) => c.slots[slot].fields[1] === (on ? 1 : 0), timeout);
                    console.log('verify freeze via nts3: ' + (ok ? 'PASS' : 'FAIL') +
                        ' (CLUE FREEZE=' + link.client.slots[slot].fields[1] + ')');
                    process.exitCode = ok ? 0 : 1;
                    return;
                }
                link.client.setFreeze(slot, on);
                waitPanelWrite(120);
                let slotDump = null;
                let ok = false;
                const end = Date.now() + options.timeout + 2500;
                while (Date.now() < end) {
                    const program = readNts3Program(transports.nts3Address, 350);
                    slotDump = program && program.slots[slot];
                    ok = !!slotDump && slotDump.frozen === on;
                    if (ok) break;
                    sleep(120);
                }
                console.log('verify freeze via panel: ' + (ok ? 'PASS' : 'FAIL') +
                    ' (NTS-3 flags=' + (slotDump ? '0x' + slotDump.flags.toString(16) : '--') + ')');
                process.exitCode = ok ? 0 : 1;
                return;
            }
            if (check === 'on') {
                const slot = Number(args[1]);
                const on = parseOnOff(args[2]);
                if (!Number.isInteger(slot) || slot < 0 || slot >= SLOT_COUNT) throw new Error('slot must be 0..3');
                const link = openPanel();
                link.client.setOn(slot, on);
                waitPanelWrite(120);
                let slotDump = null;
                let ok = false;
                const end = Date.now() + options.timeout + 2500;
                while (Date.now() < end) {
                    const program = readNts3Program(transports.nts3Address, 350);
                    slotDump = program && program.slots[slot];
                    ok = !!slotDump && slotDump.on === on;
                    if (ok) break;
                    sleep(120);
                }
                console.log('verify on via panel: ' + (ok ? 'PASS' : 'FAIL') +
                    ' (NTS-3 flags=' + (slotDump ? '0x' + slotDump.flags.toString(16) : '--') + ')');
                process.exitCode = ok ? 0 : 1;
                return;
            }
            throw new Error('unknown verify check: ' + check);
        }

        throw new Error('unknown command: ' + command + ' (try nts3panelctl help)');
    } finally {
        if (panel) panel.close();
    }
}

function printHelp() {
    console.log(`nts3panelctl [options] <command>

Options:
  --panel-port PATH    CLUE raw MIDI device (default auto, e.g. /dev/snd/midiC5D0)
  --nts3-port ADDR     NTS-3 ALSA MIDI address (default auto, e.g. hw:2,0,1)
  --timeout MS         response timeout (default 1500)
  --channel N          MIDI channel for NTS-3 messages (default 1)
  --verbose            print CLUE log messages

Panel commands (CLUE SysEx protocol):
  ports
  ping
  read <slot>                         read slot fields and parameter values
  info <slot>                         read effect name and parameter descriptors
  refresh [ms]                        request effect and parameter name rescrape
  prog                                read CLUE PROG display text
  field <slot> <field> <value>        write field 0..11
  on <slot> on|off|toggle [--wait]    write FLAGS bit 0
  freeze <slot> on|off|toggle [--wait] write FREEZE field
  param <slot> <param> <actual>       write parameter using INFO range
  touch <x> <y> down|up               send one panel touch frame
  pad <x> <y> <ms> [--latch]          hold touch with repeated frames
  wait <slot> <field> <value>         poll CLUE until field matches

NTS-3 USB MIDI verification commands:
  nts3 prog
  nts3 freeze <slot> on|off
  nts3 hold <slot> on|off
  nts3 on <slot> on|off
  nts3 select <slot> <0..127>
  nts3 routing <0..5>
  nts3 volume <0..127>
  nts3 mute on|off
  nts3 clock <bpm> <seconds>
  verify freeze <slot> on|off [--via panel|nts3]
  verify on <slot> on|off`);
}

main().catch((err) => {
    console.error(err && err.message ? err.message : String(err));
    process.exit(1);
});
