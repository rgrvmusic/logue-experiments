/* Shared NTS-3 CLUE panel protocol and NTS-3 MIDI helpers.
 * Used by the web page and by nts3panelctl. */

export const SYSEX_HEADER = [0xF0, 0x7D, 0x03];

export const CMD = {
    PING: 0x01,
    READ_SLOT: 0x02,
    SET_FIELD: 0x03,
    SET_PARAM: 0x04,
    SET_TOUCH: 0x05,
    GET_INFO: 0x07,
    REFRESH_NAMES: 0x08,
    GET_PROG: 0x09,
    PING_REPLY: 0x41,
    SLOT_REPLY: 0x42,
    INFO_REPLY: 0x47,
    PROG_REPLY: 0x49,
};

export const SLOT_COUNT = 4;
export const PARAM_COUNT = 8;
export const FIELD_COUNT = 12;

export const FIELD_NAMES = [
    'FLAGS', 'FREEZE', 'RELMODE', 'INPUT', 'RELEASE', 'OUTGAIN',
    'DMASK', 'XMASK', 'YMASK', 'DPOS', 'XPOS', 'YPOS',
];

export const ROUTING_NAMES = ['Serial', 'SerPar', 'Parser', '1Para', '2by2', '3to1'];
export const ROUTING_VALUES = [0, 21, 42, 63, 84, 105];

export const NTS3_CC = {
    masterVolume: 7,
    inputMute: 15,
    totalPadX: 12,
    totalPadY: 13,
    totalDepth: 3,
    fxSelect: [80, 81, 82, 83],
    totalTouch: 102,
    totalFreeze: 103,
    fxTouch: [104, 108, 112, 116],
    fxFreeze: [105, 109, 113, 117],
    fxOnOff: [106, 110, 114, 118],
    masterVolumeLsb: 39,
    totalPadXLsb: 44,
    totalPadYLsb: 45,
    totalDepthLsb: 46,
};

export function nowMs() {
    return globalThis.performance && globalThis.performance.now
        ? globalThis.performance.now()
        : Date.now();
}

export function clamp(value, min, max) {
    return Math.max(min, Math.min(max, value));
}

export function encodeSysEx(cmd, data = []) {
    return [...SYSEX_HEADER, cmd, ...data, 0xF7];
}

export function midiToHost(data) {
    const out = [];
    for (let i = 0; i < data.length; i += 8) {
        const msb = data[i];
        for (let b = 0; b < 7 && i + 1 + b < data.length; b++) {
            out.push((data[i + 1 + b] & 0x7F) | (((msb >> b) & 1) << 7));
        }
    }
    return out;
}

export function ascii(bytes) {
    let text = '';
    for (const b of bytes) {
        if (b === 0) break;
        if (b >= 0x20 && b < 0x7F) text += String.fromCharCode(b);
    }
    return text;
}

export function buildCc(cc, value, channel = 1) {
    return [0xB0 | ((channel - 1) & 0x0F), cc & 0x7F, value & 0x7F];
}

export function buildNrpn(msb, lsb, value, channel = 1) {
    const status = 0xB0 | ((channel - 1) & 0x0F);
    return [
        status, 99, msb & 0x7F,
        status, 98, lsb & 0x7F,
        status, 6, (value >> 7) & 0x7F,
        status, 38, value & 0x7F,
    ];
}

export function buildRouting(routingIndex, channel = 1) {
    const value = ROUTING_VALUES[routingIndex] || 0;
    return buildNrpn(0, 0, value, channel);
}

export function parseNts3ProgramDump(d) {
    if (!d || d.length < 8 || d[1] !== 0x42 || d[2] !== 0x30 || d[3] !== 0x00 ||
        d[4] !== 0x01 || d[5] !== 0x72 || d[6] !== 0x40) return null;
    const raw = midiToHost(d.slice(7, -1));
    if (raw.length < 504) return null;
    if (raw[0] !== 0x50 || raw[1] !== 0x52 || raw[2] !== 0x4F || raw[3] !== 0x47) return null;
    const slots = [];
    for (let i = 0; i < SLOT_COUNT; i++) {
        const o = 32 + 116 * i;
        const flags = raw[o + 32] || 0;
        slots.push({
            name: ascii(raw.slice(o + 12, o + 32)),
            flags,
            on: (flags & 1) !== 0,
            frozen: (flags & 2) !== 0,
            depthFreeze: (flags & 4) !== 0,
            releaseMode: (flags & 8) !== 0,
            input: raw[o + 33] || 0,
            releaseTime: (raw[o + 35] | (raw[o + 34] << 8)),
            outputGain: (raw[o + 37] | (raw[o + 36] << 8)),
            depthMask: (raw[o + 39] | (raw[o + 38] << 8)),
            xMask: (raw[o + 41] | (raw[o + 40] << 8)),
            yMask: (raw[o + 43] | (raw[o + 42] << 8)),
            depthPos: (raw[o + 45] | (raw[o + 44] << 8)),
            xPos: (raw[o + 47] | (raw[o + 46] << 8)),
            yPos: (raw[o + 49] | (raw[o + 48] << 8)),
        });
    }
    return {
        name: ascii(raw.slice(12, 28)),
        routing: raw[29],
        routingName: ROUTING_NAMES[raw[29]] || String(raw[29]),
        slots,
        raw,
    };
}

export function parseNts3ProgramNumber(d) {
    if (!d || d.length < 9 || d[1] !== 0x42 || d[2] !== 0x30 || d[3] !== 0x00 ||
        d[4] !== 0x01 || d[5] !== 0x72 || d[6] !== 0x5D) return null;
    return d[7] + (d[8] << 7) + 1;
}

export function createEmptySlots() {
    return Array.from({ length: SLOT_COUNT }, () => ({
        fields: new Array(FIELD_COUNT).fill(null),
        params: new Array(PARAM_COUNT).fill(null),
        info: {
            fx: '',
            count: 0,
            names: new Array(PARAM_COUNT).fill(''),
            min: new Array(PARAM_COUNT).fill(0),
            max: new Array(PARAM_COUNT).fill(1023),
            assign: new Array(PARAM_COUNT).fill(0),
            curve: new Array(PARAM_COUNT).fill(0),
        },
    }));
}

export function createProgramInfo() {
    return {
        number: null,
        name: '',
        routing: null,
        display: '',
        displayNumber: null,
        displayName: '',
    };
}

export class Nts3PanelClient {
    constructor({ send, onLog, onChange } = {}) {
        this.send = send || (() => false);
        this.onLog = onLog || (() => {});
        this.onChange = onChange || (() => {});
        this.slots = createEmptySlots();
        this.programInfo = createProgramInfo();
        this.pending = new Map();
        this.rxSysex = [];
    }

    sendSysEx(cmd, data = []) {
        return this.send(encodeSysEx(cmd, data));
    }

    feedMidiData(data) {
        for (const byte of data) this.feedMidiByte(byte);
    }

    feedMidiByte(byte) {
        if (byte >= 0xF8) return;
        if (byte === 0xF0) {
            this.rxSysex = [0xF0];
            return;
        }
        if (!this.rxSysex.length) return;
        this.rxSysex.push(byte);
        if (byte === 0xF7) {
            const msg = this.rxSysex;
            this.rxSysex = [];
            this.handleSysEx(msg);
        }
    }

    handleSysEx(d) {
        if (d.length < 5 || d[1] !== 0x7D || d[2] !== 0x03) return;
        const cmd = d[3];
        if (cmd === CMD.PING_REPLY) {
            let text = '';
            for (let i = 5; i < d.length - 1; i++) text += String.fromCharCode(d[i]);
            this.onLog('CLUE replied: ' + text, 'ok');
        } else if (cmd === CMD.SLOT_REPLY) {
            if (d.length < 7) return;
            const slot = d[4];
            const count = d[5];
            if (slot >= SLOT_COUNT) return;
            let at = 6;
            const now = nowMs();
            for (let i = 0; i < count && at + 1 < d.length - 1; i++, at += 2) {
                const value = d[at] | (d[at + 1] << 7);
                if (i < FIELD_COUNT) {
                    this.slots[slot].fields[i] = value;
                } else if (i < FIELD_COUNT + PARAM_COUNT) {
                    const param = i - FIELD_COUNT;
                    const key = slot * PARAM_COUNT + param;
                    const pending = this.pending.get(key);
                    if (pending) {
                        if (now < pending.until && Math.abs(value - pending.value) > 1) continue;
                        if (Math.abs(value - pending.value) <= 1 || now >= pending.until) {
                            this.pending.delete(key);
                        }
                    }
                    this.slots[slot].params[param] = value;
                }
            }
            this.onChange({ type: 'slot', slot });
        } else if (cmd === CMD.INFO_REPLY) {
            if (d.length < 8) return;
            let at = 4;
            const slot = d[at++];
            if (slot >= SLOT_COUNT) return;
            const fxLen = d[at++];
            if (at + fxLen >= d.length - 1) return;
            let fx = '';
            for (let i = 0; i < fxLen; i++) fx += String.fromCharCode(d[at++]);
            const count = Math.min(d[at++] || 0, PARAM_COUNT);
            const info = this.slots[slot].info;
            info.fx = fx;
            info.count = count;
            for (let p = 0; p < PARAM_COUNT; p++) {
                info.names[p] = '';
                info.min[p] = 0;
                info.max[p] = 1023;
                info.assign[p] = 0;
                info.curve[p] = 0;
            }
            for (let p = 0; p < count; p++) {
                if (at >= d.length - 1) break;
                const nl = d[at++];
                if (at + nl + 6 > d.length - 1) break;
                let name = '';
                for (let i = 0; i < nl; i++) name += String.fromCharCode(d[at++]);
                const mn = d[at] | (d[at + 1] << 7);
                at += 2;
                let mx = d[at] | (d[at + 1] << 7);
                at += 2;
                if (mx < mn) mx = mn;
                const assign = d[at++];
                const curve = d[at++];
                info.names[p] = name;
                info.min[p] = mn;
                info.max[p] = mx;
                info.assign[p] = assign;
                info.curve[p] = curve;
            }
            this.onChange({ type: 'info', slot });
        } else if (cmd === CMD.PROG_REPLY) {
            if (d.length < 6) return;
            const len = d[4];
            if (d.length < 5 + len + 1) return;
            let text = '';
            for (let i = 0; i < len; i++) text += String.fromCharCode(d[5 + i]);
            this.programInfo.display = text;
            const match = text.match(/^(\d+)'(.*)$/);
            if (match) {
                this.programInfo.displayNumber = Number(match[1]);
                this.programInfo.displayName = match[2];
            }
            this.onChange({ type: 'program' });
        }
    }

    ping() { return this.sendSysEx(CMD.PING); }
    readSlot(slot) { return this.sendSysEx(CMD.READ_SLOT, [slot & 0x7F]); }
    getInfo(slot) { return this.sendSysEx(CMD.GET_INFO, [slot & 0x7F]); }
    refreshNames() { return this.sendSysEx(CMD.REFRESH_NAMES); }
    getProg() { return this.sendSysEx(CMD.GET_PROG); }

    setField(slot, field, value) {
        if (slot < 0 || slot >= SLOT_COUNT || field < 0 || field >= FIELD_COUNT) return false;
        const v = value & 0x3FFF;
        this.slots[slot].fields[field] = v;
        const sent = this.sendSysEx(CMD.SET_FIELD, [slot, field, v & 0x7F, (v >> 7) & 0x7F]);
        this.onChange({ type: 'slot', slot });
        return sent;
    }

    setOn(slot, on) {
        const flags = this.slots[slot].fields[0] ?? 0;
        const next = (flags & ~1) | (on ? 1 : 0);
        return this.setField(slot, 0, next);
    }

    toggleOn(slot) {
        const flags = this.slots[slot].fields[0] ?? 0;
        return this.setOn(slot, (flags & 1) === 0);
    }

    isFrozen(slot) {
        const value = this.slots[slot].fields[1];
        return value !== null && value !== undefined && value !== 0;
    }

    setFreeze(slot, on) {
        return this.setField(slot, 1, on ? 1 : 0);
    }

    toggleFreeze(slot) {
        return this.setFreeze(slot, !this.isFrozen(slot));
    }

    paramRange(slot, param) {
        const info = this.slots[slot].info;
        const hasName = info.count > 0 && param < info.count;
        const min = hasName ? info.min[param] : 0;
        let max = hasName ? info.max[param] : 1023;
        if (max <= min) max = min + 1;
        return [min, max];
    }

    normalizeParam(slot, param, actual) {
        const [min, max] = this.paramRange(slot, param);
        const a = clamp(Math.round(actual), min, max);
        if (max <= min) return 0;
        return clamp(Math.round(((a - min) * 1023) / (max - min)), 0, 1023);
    }

    actualFromNormalized(slot, param, norm) {
        const [min, max] = this.paramRange(slot, param);
        const n = clamp(Math.round(norm), 0, 1023);
        return min + Math.round((n * (max - min)) / 1023);
    }

    setParamActual(slot, param, actual) {
        if (slot < 0 || slot >= SLOT_COUNT || param < 0 || param >= PARAM_COUNT) return false;
        const [min, max] = this.paramRange(slot, param);
        const clamped = clamp(Math.round(Number(actual)), min, max);
        const norm = this.normalizeParam(slot, param, clamped);
        const expected = min + Math.round((norm * (max - min)) / 1023);
        this.pending.set(slot * PARAM_COUNT + param, { value: expected, until: nowMs() + 2500 });
        this.slots[slot].params[param] = expected;
        const sent = this.sendSysEx(CMD.SET_PARAM, [slot, param, norm & 0x7F, (norm >> 7) & 0x7F]);
        this.onChange({ type: 'slot', slot });
        return sent;
    }

    setParamNormalized(slot, param, norm) {
        if (slot < 0 || slot >= SLOT_COUNT || param < 0 || param >= PARAM_COUNT) return false;
        const n = clamp(Math.round(Number(norm)), 0, 1023);
        const expected = this.actualFromNormalized(slot, param, n);
        this.pending.set(slot * PARAM_COUNT + param, { value: expected, until: nowMs() + 2500 });
        this.slots[slot].params[param] = expected;
        const sent = this.sendSysEx(CMD.SET_PARAM, [slot, param, n & 0x7F, (n >> 7) & 0x7F]);
        this.onChange({ type: 'slot', slot });
        return sent;
    }

    setTouch(x, y, down) {
        const px = clamp(Math.round(x), 0, 1023);
        const py = clamp(Math.round(y), 0, 1023);
        return this.sendSysEx(CMD.SET_TOUCH, [
            px & 0x7F, (px >> 7) & 0x7F,
            py & 0x7F, (py >> 7) & 0x7F,
            down ? 1 : 0,
        ]);
    }
}

export class TouchPad {
    constructor({ sendTouch, onChange, intervalMs = 70 } = {}) {
        this.sendTouch = sendTouch || (() => {});
        this.onChange = onChange || (() => {});
        this.intervalMs = intervalMs;
        this.x = 512;
        this.y = 512;
        this.active = false;
        this.latch = false;
        this.tickCount = 0;
        this.timer = null;
        this._tick = () => this.tick();
    }

    emit() {
        this.onChange({ x: this.x, y: this.y, down: this.active, latch: this.latch });
    }

    send(x, y, down) {
        this.x = clamp(Math.round(x), 0, 1023);
        this.y = clamp(Math.round(y), 0, 1023);
        this.sendTouch(this.x, this.y, down);
        this.emit();
    }

    press(x, y) {
        this.active = true;
        this.send(x, y, true);
        this.start();
    }

    move(x, y) {
        if (!this.active) return;
        this.send(x, y, true);
    }

    tick() {
        if (!this.active) return;
        this.tickCount++;
        const nudge = this.tickCount & 1;
        this.sendTouch(this.x, clamp(this.y + nudge, 0, 1023), true);
        this.emit();
    }

    release() {
        if (!this.active) return;
        this.active = false;
        this.stop();
        this.send(this.x, this.y, false);
    }

    lift() {
        if (this.latch) return;
        this.release();
    }

    setLatch(on) {
        this.latch = !!on;
        if (!this.latch) this.release();
        else this.emit();
    }

    start() {
        if (this.timer) return;
        this.timer = setInterval(this._tick, this.intervalMs);
    }

    stop() {
        if (!this.timer) return;
        clearInterval(this.timer);
        this.timer = null;
    }
}

export class BpmClock {
    constructor({ sendClock, getBpm, intervalMs = 8 } = {}) {
        this.sendClock = sendClock || (() => false);
        this.getBpm = getBpm || (() => 120);
        this.intervalMs = intervalMs;
        this.running = false;
        this.nextAt = 0;
        this.timer = null;
        this._tick = () => this.tick();
    }

    currentBpm() {
        return clamp(Number(this.getBpm()) || 120, 20, 300);
    }

    tick() {
        if (!this.running) return;
        const interval = 60000 / this.currentBpm() / 24;
        const now = nowMs();
        let sent = 0;
        while (now >= this.nextAt && sent < 12) {
            this.sendClock();
            this.nextAt += interval;
            sent++;
        }
        if (now - this.nextAt > 1000) this.nextAt = now + interval;
    }

    start() {
        this.running = true;
        this.nextAt = nowMs();
        if (this.timer) clearInterval(this.timer);
        this.timer = setInterval(this._tick, this.intervalMs);
    }

    stop() {
        this.running = false;
        if (this.timer) clearInterval(this.timer);
        this.timer = null;
    }
}

export class Nts3MidiControl {
    constructor({ send, onLog } = {}) {
        this.send = send || (() => false);
        this.onLog = onLog || (() => {});
    }

    sendBytes(bytes) {
        const sent = this.send(bytes);
        if (!sent) this.onLog('NTS-3 USB MIDI port not available.', 'err');
        return sent;
    }

    setFxHold(slot, on, channel = 1) {
        return this.sendBytes(buildCc(NTS3_CC.fxTouch[slot], on ? 127 : 0, channel));
    }

    setFxFreeze(slot, on, channel = 1) {
        return this.sendBytes(buildCc(NTS3_CC.fxFreeze[slot], on ? 127 : 0, channel));
    }

    setFxOn(slot, on, channel = 1) {
        return this.sendBytes(buildCc(NTS3_CC.fxOnOff[slot], on ? 127 : 0, channel));
    }

    selectEffect(slot, value, channel = 1) {
        return this.sendBytes(buildCc(NTS3_CC.fxSelect[slot], clamp(Math.round(value), 0, 127), channel));
    }

    setRouting(index, channel = 1) {
        return this.sendBytes(buildRouting(index, channel));
    }

    setMasterVolume(value, channel = 1) {
        return this.sendBytes(buildCc(NTS3_CC.masterVolume, clamp(Math.round(value), 0, 127), channel));
    }

    setInputMute(on, channel = 1) {
        return this.sendBytes(buildCc(NTS3_CC.inputMute, on ? 127 : 0, channel));
    }

    sendClock() {
        return this.send([0xF8]);
    }
}
