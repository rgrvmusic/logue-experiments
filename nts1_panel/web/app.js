/* NTS-1 CLUE web control over Web MIDI and SysEx.
 * Web MIDI uses direct ports when available. Web Bluetooth uses the BLE MIDI service. */

const $ = (id) => document.getElementById(id);

const SYSEX_HEADER = [0xF0, 0x7D, 0x01];
const BT_SERVICE = '03b80e5a-ede8-4b33-a751-6ce34ec4c700';
const BT_CHARACTERISTIC = '7772e5db-3868-4112-a1a9-f2669d106bf3';
const CMD = {
    PING: 0x01,
    READ_ALL: 0x02,
    SET_PARAM: 0x03,
    SET_UNIT: 0x04,
    PING_REPLY: 0x41,
    VALUES: 0x42,
    EXT_VALUES: 0x46,
    PARAM_ACK: 0x43,
    UNIT_ACK: 0x44,
    GET_DESCS: 0x05,
    DESCS: 0x45,
    SEQ_PLAY: 0x10,
    SEQ_BPM: 0x11,
    SEQ_LEN: 0x12,
    SEQ_STEP: 0x13,
    SEQ_MOTION: 0x14,
    SEQ_CLEAR: 0x15,
    SEQ_CLOCK: 0x16,
};

const READ_PARAM_COUNT = 48;
const PARAM_NAMES = [
    'OSC SHAPE',
    'OSC SHIFT',
    'OSC LFO RATE',
    'OSC LFO DEPTH',
    'FILT CUTOFF',
    'FILT RESO',
    'FILT LFO RATE',
    'FILT LFO DEPTH',
    'AMP ATTACK',
    'AMP RELEASE',
    'AMP LFO RATE',
    'AMP LFO DEPTH',
    'MOD TIME',
    'MOD DEPTH',
    'DEL TIME',
    'DEL DEPTH',
    'DEL MIX',
    'REV TIME',
    'REV DEPTH',
    'REV MIX',
    '', '', '', '', '', '', '',
    '', '', '', '', '', '', '',
    '', '', '', '', '', '', '',
    '', '', '', '', '', '', '',
    '', '', '',
];

const UNIT_NAMES = [
    'OSC TYPE',
    'AMPEG TYPE',
    'FILT TYPE',
    'MOD TYPE',
    'DEL TYPE',
    'REV TYPE',
];



const unitNameCache = Array.from({ length: 6 }, () => []);
const unitParamCount = Array.from({ length: 6 }, () => []);
const EDIT_RANGES = {
    0: [20, 7],
    3: [27, 7],
    4: [34, 7],
    5: [41, 7],
};
const FIXED_RANGES = {
    0: [0, 4],
    1: [8, 4],
    2: [4, 4],
    3: [12, 13],
    4: [14, 15, 16],
    5: [17, 18, 19],
};
const EG_PARAM_NAMES = {
    ADSR: ["ATTACK", "DECAY", "SUSTAIN", "RELEASE"],
    AHR: ["ATTACK", "HOLD", "RELEASE"],
    AR: ["ATTACK", "RELEASE"],
    "AR LOOP": ["ATTACK", "RELEASE", "LOOP"],
    OPEN: [],
};
const EDIT_SLOT_MODULE = {};

function showKnob(index, on) {
    const knob = knobEls[index];
    if (!knob) return;
    knob.hidden = !on;
}

function refreshUnitKnobs(index) {
    const value = unitValues[index];
    const off = value === 0;
    if (index === 0) {
        for (let i = 0; i < 4; i++) showKnob(i, !off);
        const oscSlots = [20, 21, 22, 23, 24, 25, 26, 48, 49, 50];
        for (const slot of oscSlots) {
            const knob = knobEls[slot];
            const label = knob && knob.getAttribute('label');
            showKnob(slot, !off && !!label);
        }
    } else if (index === 1) {
        const unitName = (unitNameCache[index] && unitNameCache[index][value]) || '';
        const names = EG_PARAM_NAMES[unitName];
        const fixed = FIXED_RANGES[1];
        for (let i = 0; i < 4; i++) {
            const knob = knobEls[fixed[0] + i];
            if (!knob) continue;
            if (names) {
                showKnob(fixed[0] + i, i < names.length);
                if (i < names.length) knob.setAttribute('label', names[i]);
            } else {
                showKnob(fixed[0] + i, true);
            }
        }
    } else if (index === 2) {
        for (let i = 4; i <= 7; i++) showKnob(i, true);
    } else {
        const fixed = FIXED_RANGES[index];
        for (const slot of fixed) showKnob(slot, !off);
        const editRange = EDIT_RANGES[index];
        for (let i = 0; i < editRange[1]; i++) {
            const slot = editRange[0] + i;
            const knob = knobEls[slot];
            const label = knob && knob.getAttribute('label');
            showKnob(slot, !off && !!label);
        }
    }
}
function refreshAllUnitKnobs() {
    for (let i = 0; i < 6; i++) refreshUnitKnobs(i);
}

function unitOptions(index) {
    const cached = unitNameCache[index] || [];
    const out = [];
    for (let i = 0; i < cached.length; i++) {
        if (cached[i]) out.push([cached[i], i]);
    }
    return out;
}

function refreshUnitSelect(index) {
    const select = unitEls[index];
    if (!select) return;
    const value = String(unitValues[index]);
    const wanted = unitOptions(index);
    const wantedValues = new Set(wanted.map(([, i]) => String(i)));
    for (const opt of Array.from(select.options)) {
        if (!wantedValues.has(opt.value)) select.remove(opt.index);
    }
    for (const [name, i] of wanted) {
        const v = String(i);
        let opt = Array.from(select.options).find((o) => o.value === v);
        if (!opt) {
            opt = new Option(name, v);
            select.add(opt);
        } else if (opt.textContent !== name) {
            opt.textContent = name;
        }
    }
    if (Array.from(select.options).some((o) => o.value === value)) {
        select.value = value;
    }
}

function applyUnitDescriptor(kind, a, b, c, name) {
    if (kind === 0) {
        if (a >= unitNameCache.length) return;
        unitNameCache[a][b] = name;
        unitParamCount[a][b] = c;
        refreshUnitSelect(a);
        refreshUnitKnobs(a);
    } else if (kind === 1) {
        const knob = knobEls[a];
        if (knob) {
            knob.setAttribute('label', name);
            refreshAllUnitKnobs();
        }
    }
}
const KNOB_GROUPS = [
    ['knobs-osc',        [0, 1, 20, 21, 22, 23, 24, 25, 26, 48, 49, 50]],
    ['knobs-osc-common', [2, 3]],
    ['knobs-filter',     [4, 5, 6, 7]],
    ['knobs-ampeg',      [8, 9, 10, 11]],
    ['knobs-mod',        [27, 28, 29, 30, 31, 32, 33, 12, 13]],
    ['knobs-delay',      [34, 35, 36, 37, 38, 39, 40, 14, 15, 16]],
    ['knobs-reverb',     [41, 42, 43, 44, 45, 46, 47, 17, 18, 19]],
];
const READ_INTERVAL_MS = 600;

const connection = $('connection');
const logBox = $('log');
const connectionText = $('connectionText');
const portSelect = $('portSelect');
const connectBtn = $('connectBtn');
const octaveLabel = $('octaveLabel');
const menuBtn = $('menu-btn');
const menu = $('menu');
const menuOverlay = $('menu-overlay');
const menuClose = $('menu-close');
let currentScene = 'config';

function openMenu(open) {
    menu.classList.toggle('open', open);
    menuOverlay.classList.toggle('active', open);
    menuBtn.setAttribute('aria-expanded', String(open));
    menu.setAttribute('aria-hidden', String(!open));
    menu.toggleAttribute('inert', !open);
}

function showScene(name) {
    currentScene = name;
    for (const scene of document.querySelectorAll('.scene')) {
        scene.classList.toggle('active', scene.id === 'scene-' + name);
    }
    for (const item of document.querySelectorAll('.nav-item')) {
        item.classList.toggle('active', item.dataset.scene === name);
    }
    openMenu(false);
}

let midi = null;
let portPairs = [];
let output = null;
let input = null;
let extInput = null;
let btChar = null;
let btDevice = null;
let btQueue = Promise.resolve();
let pollTimer = null;
let descTimer = null;
let descFetching = false;
let rxSysex = [];
let logLines = 0;
let piano = null;
let baseOctave = 4;

const knobEls = [];
const pendingSet = new Map();
const unitValues = new Array(UNIT_NAMES.length).fill(0);
const unitZeroStreak = new Array(UNIT_NAMES.length).fill(0);
const unitEls = [];

/* ---------------------------------------------------------------- logging */

function addLog(text, cls) {
    if (!logBox) return;
    if (logLines === 0) logBox.innerHTML = '';
    const line = document.createElement('div');
    line.textContent = text;
    if (cls) line.className = cls;
    logBox.appendChild(line);
    logLines++;
    if (logLines > 100) {
        logBox.removeChild(logBox.firstChild);
        logLines--;
    }
    logBox.scrollTop = logBox.scrollHeight;
}


function setConnection(on, text) {
    connection.classList.toggle('connected', on);
    document.body.classList.toggle('connected', on);
    connectionText.textContent = text;
    if (on && currentScene === 'config') showScene('main');
    else if (!on && currentScene === 'main') showScene('config');
}

/* ---------------------------------------------------------------- MIDI */

function pairName(pair) {
    return pair.out.name || pair.input.name || 'MIDI';
}

function handleExternalMessage(data) {
    if (!data || data.length < 2) return;
    if (!connected()) return;
    const status = data[0] & 0xF0;
    if (status === 0x80 || status === 0x90) {
        const box = document.getElementById('extListenNotes');
        if (!box || !box.checked) return;
        const note = data[1] & 0x7F;
        const rawVel = data[data.length - 1] & 0x7F;
        const on = status === 0x90 && rawVel > 0;
        const vel = on ? rawVel : 0;
        const msg = on ? [0x90, note, vel] : [0x80, note, 0];
        sendRaw(msg);
    } else if (status === 0xB0) {
        const box = document.getElementById('extListenCC');
        if (!box || !box.checked) return;
        if (data.length < 3) return;
        sendRaw([0xB0, data[1] & 0x7F, data[2] & 0x7F]);
    }
}

function handleExternalMidi(event) {
    const data = event && event.data;
    if (!data) return;
    handleExternalMessage(Array.from(data));
}

let btKeyboardDevice = null;
let btKeyboardChar = null;
let btKeyboardStatus = 0;
let btKeyboardData = [];

function onBtKeyboardNotify(event) {
    const v = new Uint8Array(event.target.value.buffer);
    if (v.length < 2) return;
    let at = 1;
    if (v[at] & 0x80) at++;
    for (; at < v.length; at++) {
        const b = v[at];
        if (b >= 0xF8) continue;
        if (b & 0x80) {
            if (b >= 0xF0) { btKeyboardStatus = 0; btKeyboardData = []; continue; }
            btKeyboardStatus = b;
            btKeyboardData = [];
            continue;
        }
        if (!btKeyboardStatus) continue;
        btKeyboardData.push(b);
        const high = btKeyboardStatus & 0xF0;
        const need = (high === 0xC0 || high === 0xD0) ? 1 : 2;
        if (btKeyboardData.length >= need) {
            handleExternalMessage([btKeyboardStatus, ...btKeyboardData.slice(0, need)]);
            btKeyboardData = [];
        }
    }
}

async function connectBtKeyboard() {
    if (!navigator.bluetooth) {
        addLog('Web Bluetooth not available', 'err');
        return;
    }
    try {
        if (btKeyboardChar) {
            try { btKeyboardChar.removeEventListener('characteristicvaluechanged', onBtKeyboardNotify); } catch (e) {}
            await btKeyboardChar.stopNotifications().catch(() => {});
        }
        if (btKeyboardDevice) {
            try { btKeyboardDevice.gatt.disconnect(); } catch (e) {}
        }
        const device = await navigator.bluetooth.requestDevice({
            acceptAllDevices: true,
            optionalServices: [BT_SERVICE],
        });
        const server = await device.gatt.connect();
        const service = await server.getPrimaryService(BT_SERVICE);
        const chr = await service.getCharacteristic(BT_CHARACTERISTIC);
        await chr.startNotifications();
        chr.addEventListener('characteristicvaluechanged', onBtKeyboardNotify);
        btKeyboardDevice = device;
        btKeyboardChar = chr;
        btKeyboardStatus = 0; btKeyboardData = [];
        device.addEventListener('gattserverdisconnected', () => {
            if (btKeyboardDevice === device) {
                btKeyboardChar = null;
                btKeyboardDevice = null;
                addLog('BLE MIDI keyboard disconnected', 'err');
            }
        });
        addLog('BLE MIDI keyboard: ' + (device.name || 'connected'), 'ok');
    } catch (err) {
        addLog('BLE MIDI keyboard: ' + (err.message || err.name), 'err');
    }
}

function applyExternalMidi() {
    if (extInput && extInput.onmidimessage === handleExternalMidi) extInput.onmidimessage = null;
    extInput = null;
    if (!midi) return;
    const select = document.getElementById('extMidiSelect');
    const value = select ? select.value : '';
    if (!value) return;
    const all = Array.from(midi.inputs.values());
    const found = all.find((port) => String(port.id) === value);
    if (!found) return;
    if (found === input) return;
    extInput = found;
    extInput.onmidimessage = handleExternalMidi;
    if (extInput.open) extInput.open();
}

function refreshPorts() {
    if (!midi) return;
    const outs = Array.from(midi.outputs.values());
    const ins = Array.from(midi.inputs.values());
    portPairs = [];
    for (const out of outs) {
        const match = ins.find((i) => i.name === out.name) || ins[0];
        if (match) portPairs.push({ out, input: match, name: out.name });
    }
    if (!portPairs.length) {
        for (const inputPort of ins) {
            const match = outs.find((o) => o.name === inputPort.name) || outs[0];
            if (match) portPairs.push({ out: match, input: inputPort, name: inputPort.name });
        }
    }

    const previous = portSelect.value;
    portSelect.innerHTML = '';
    for (const pair of portPairs) {
        const opt = document.createElement('option');
        opt.value = String(portPairs.indexOf(pair));
        opt.textContent = pair.name;
        portSelect.appendChild(opt);
    }
    if (previous && Number(previous) < portPairs.length) {
        portSelect.value = previous;
    } else {
        const clue = portPairs.findIndex((p) => /clue/i.test(p.name));
        if (clue >= 0) portSelect.value = String(clue);
    }

    const extSelect = document.getElementById('extMidiSelect');
    if (extSelect) {
        const prevExt = extSelect.value;
        extSelect.innerHTML = '';
        extSelect.add(new Option('Off', ''));
        for (const port of ins) {
            const pname = port.name || 'MIDI input';
            if (port === input || /clue/i.test(pname)) continue;
            extSelect.add(new Option(pname, String(port.id)));
        }
        if (prevExt && Array.from(extSelect.options).some((o) => o.value === prevExt)) {
            extSelect.value = prevExt;
        }
    }
    applyExternalMidi();
}

async function initMidiAccess() {
    if (!window.isSecureContext || !navigator.requestMIDIAccess) return false;
    if (!midi) {
        try {
            midi = await navigator.requestMIDIAccess({ sysex: true });
            midi.onstatechange = () => {
                refreshPorts();
                if (connected()) addLog('MIDI ports changed.', 'err');
            };
        } catch (err) {
            addLog('MIDI access refused: ' + err.name, 'err');
            return false;
        }
    }
    refreshPorts();
    return !!midi;
}

async function connect() {
    if (!window.isSecureContext) {
        setConnection(false, 'Not secure');
        addLog('Insecure page origin: Web MIDI is disabled. Use localhost or HTTPS.', 'err');
        return;
    }
    if (navigator.requestMIDIAccess) {
        if (await initMidiAccess()) {
            refreshPorts();
            if (portPairs.length) {
                connectMidi();
                return;
            }
        }
    }
    if (navigator.bluetooth) {
        await connectBluetooth();
        return;
    }
    setConnection(false, 'No MIDI');
    addLog('No MIDI transport available.', 'err');
}

function stopPolling() {
    if (pollTimer) clearInterval(pollTimer);
    pollTimer = null;
}

function stopDescriptorTimer() {
    if (descTimer) clearTimeout(descTimer);
    descTimer = null;
}

function startDescriptorTimer() {
    stopDescriptorTimer();
    descTimer = setTimeout(() => { if (connected()) fetchDescriptors(0); }, 1500);
}

function fetchDescriptors(pos = 0) {
    if (pos === 0) {
        if (descFetching) return;
        stopDescriptorTimer();
    }
    descFetching = true;
    sendSysEx(CMD.GET_DESCS, [pos & 0x7F]);
}

function startPolling() {
    stopPolling();
    descFetching = false;
    sendSysEx(CMD.PING);
    sendSysEx(CMD.READ_ALL);
    fetchDescriptors(0);
    pollTimer = setInterval(() => {
        if (connected()) sendSysEx(CMD.READ_ALL);
    }, READ_INTERVAL_MS);
}

function connectMidi() {
    const idx = Number(portSelect.value);
    const pair = portPairs[idx] || portPairs[0];
    if (input && input.onmidimessage) input.onmidimessage = null;
    if (btChar) {
        try { btChar.removeEventListener('characteristicvaluechanged', onBtNotify); } catch (e) {}
        btChar = null;
    }
    if (btDevice) {
        try { btDevice.gatt.disconnect(); } catch (e) {}
        btDevice = null;
    }
    if (piano) piano.releaseAll();

    output = pair.out;
    input = pair.input;
    input.onmidimessage = onMidiMessage;
    refreshPorts();
    applyExternalMidi();
    if (input.open) input.open();
    if (output.open) output.open();

    setConnection(true, 'Connected');
    addLog('Connected: ' + pair.out.name + ' / ' + pair.input.name, 'ok');
    startPolling();
}

async function connectBluetooth() {
    try {
        if (piano) piano.releaseAll();
        if (input && input.onmidimessage) input.onmidimessage = null;
        output = null;
        input = null;

        const device = await navigator.bluetooth.requestDevice({
            filters: [{ namePrefix: 'NTS1-CLUE' }],
            optionalServices: [BT_SERVICE],
        });
        const server = await device.gatt.connect();
        const service = await server.getPrimaryService(BT_SERVICE);
        const chr = await service.getCharacteristic(BT_CHARACTERISTIC);
        await chr.startNotifications();
        chr.addEventListener('characteristicvaluechanged', onBtNotify);

        btDevice = device;
        btChar = chr;
        device.addEventListener('gattserverdisconnected', () => {
            if (btDevice === device) {
                btChar = null;
                btDevice = null;
                stopPolling();
                descFetching = false; stopDescriptorTimer();
                setConnection(false, 'Disconnected');
                if (seqPlaying) { seqPlaying = false; $('seqPlay').textContent = 'Play'; stopSeqTimer(); setSeqCurrentStep(0); }
                addLog('Bluetooth disconnected.', 'err');
            }
        });

        setConnection(true, 'Bluetooth');
        addLog('Connected to NTS1-CLUE over Bluetooth', 'ok');
        startPolling();
    } catch (err) {
        setConnection(false, 'Bluetooth error');
        addLog('Bluetooth: ' + (err.message || err.name), 'err');
    }
}

function onBtNotify(event) {
    const v = new Uint8Array(event.target.value.buffer);
    if (v.length < 2) return;
    let at = 1;
    if (v[at] & 0x80) at++;
    for (; at < v.length; at++) {
        feedMidiByte(v[at]);
    }
}

function btWrite(bytes) {
    if (!btChar) return false;
    const data = Uint8Array.from(bytes);
    const chunks = [];
    let chunk = [];
    for (const b of data) {
        if (chunk.length === 3 || (chunk.length > 0 && b >= 0x80)) {
            chunks.push(chunk);
            chunk = [];
        }
        chunk.push(b);
    }
    if (chunk.length) chunks.push(chunk);
    for (const chunk of chunks) {
        const now = Date.now();
        const packet = new Uint8Array(2 + chunk.length);
        packet[0] = 0x80 | ((now >> 7) & 0x3F);
        packet[1] = 0x80 | (now & 0x7F);
        packet.set(chunk, 2);
        btQueue = btQueue.then(async () => {
            if (btChar.writeValue) {
                try {
                    await btChar.writeValue(packet);
                    return;
                } catch (err) {
                    if (!btChar.writeValueWithoutResponse) throw err;
                }
            }
            return btChar.writeValueWithoutResponse(packet);
        }).catch((err) => addLog('Bluetooth write: ' + err.message, 'err'));
    }
    return true;
}

function connected() {
    return !!(btChar || (output && input));
}

function sendRaw(bytes) {
    if (btChar) return btWrite(bytes);
    if (!output) return false;
    output.send(Uint8Array.from(bytes));
    return true;
}

function sendSysEx(cmd, data = []) {
    const bytes = [...SYSEX_HEADER, cmd, ...data, 0xF7];
    return sendRaw(bytes);
}

function onMidiMessage(event) {
    for (const byte of event.data) feedMidiByte(byte);
}

function feedMidiByte(byte) {
    if (byte >= 0xF8) return;
    if (byte === 0xF0) {
        rxSysex = [0xF0];
        return;
    }
    if (!rxSysex.length) return;
    rxSysex.push(byte);
    if (byte === 0xF7) {
        const msg = rxSysex;
        rxSysex = [];
        handleSysEx(msg);
    }
}

function handleSysEx(d) {
    if (d.length < 5 || d[1] !== 0x7D || d[2] !== 0x01) return;
    const cmd = d[3];
    if (cmd === CMD.PING_REPLY) {
        let text = '';
        for (let i = 5; i < d.length - 1; i++) text += String.fromCharCode(d[i]);
        addLog('CLUE replied: ' + text, 'ok');
    } else if (cmd === CMD.VALUES) {
        if (d.length < 7) return;
        const panelId = d[4];
        const count = d[5];
        if (count < 1 || d.length < 6 + count * 2 + 1) return;
        let at = 6;
        for (let i = 0; i < READ_PARAM_COUNT && i < count; i++, at += 2) {
            if (at + 1 >= d.length - 1) break;
            const value = d[at] | (d[at + 1] << 7);
            if (value > 1023) continue;
            const pending = pendingSet.get(i);
            if (pending) {
                if (performance.now() < pending.until && value !== pending.value) {
                    continue;
                }
                if (value === pending.value || performance.now() >= pending.until) {
                    pendingSet.delete(i);
                }
            }
            setKnobValue(i, value);
        }
        for (let i = 0; i < UNIT_NAMES.length && READ_PARAM_COUNT + i < count; i++, at += 2) {
            if (at + 1 >= d.length - 1) break;
            const uv = d[at] | (d[at + 1] << 7);
            if (uv > 24) continue;
            if (uv === 0 && unitValues[i] !== 0) {
                unitZeroStreak[i]++;
                if (unitZeroStreak[i] < 2) continue;
            } else {
                unitZeroStreak[i] = 0;
            }
            setUnitDisplay(i, uv);
        }
    } else if (cmd === CMD.EXT_VALUES) {
        if (d.length < 7) return;
        const count = d[5];
        if (d.length < 6 + count * 2 + 1) return;
        let at = 6;
        for (let i = 0; i < count && at + 1 < d.length - 1; i++, at += 2) {
            setKnobValue(READ_PARAM_COUNT + i, d[at] | (d[at + 1] << 7));
        }
    } else if (cmd === CMD.PARAM_ACK) {
        // Echo is optional; the poll keeps all knobs in sync.
    } else if (cmd === CMD.UNIT_ACK) {
        if (d.length > 5) setUnitDisplay(d[4], d[5]);
    } else if (cmd === CMD.DESCS) {
        if (d.length < 7) { descFetching = false; return; }
        const nextPos = d[4], count = d[5];
        let at = 6;
        for (let n = 0; n < count && at + 4 < d.length - 1; n++) {
            const kind = d[at++], a = d[at++], b = d[at++], c = d[at++], len = d[at++];
            if (at + len > d.length - 1) break;
            let name = '';
            for (let j = 0; j < len; j++) name += String.fromCharCode(d[at + j]);
            at += len;
            applyUnitDescriptor(kind, a, b, c, name);
        }
        if (count > 0 && nextPos > 0) fetchDescriptors(nextPos);
        else { descFetching = false; stopDescriptorTimer(); if (connected()) startDescriptorTimer(); }
    }
}

/* ---------------------------------------------------------------- controls */

function makeKnobs() {
    for (const [groupId, indices] of KNOB_GROUPS) {
        const group = $(groupId);
        for (const i of indices) {
            const el = document.createElement('pad-knob');
            el.setAttribute('label', PARAM_NAMES[i]);
            el.setAttribute('sublabel', 'SYSEX 0x03');
            el.setAttribute('cc', String(i));
            el.setAttribute('min', '0');
            el.setAttribute('max', '1023');
            el.setAttribute('value', '0');
            el.setAttribute('default', '0');
            if (i >= 20) el.hidden = true;
            group.appendChild(el);
            knobEls[i] = el;
        }
    }
}

function setKnobValue(index, value) {
    const el = knobEls[index];
    if (!el) return;
    if (Number(el.getAttribute('value')) !== value) {
        el.setAttribute('value', String(value));
    }
    el.setAttribute('display', String(value));
}

$('segments').addEventListener('cc-change', (event) => {
    const { cc, value } = event.detail;
    if (cc < 0 || cc >= PARAM_NAMES.length) return;
    pendingSet.set(cc, { value, until: performance.now() + 600 });
    setKnobValue(cc, value);
    sendSysEx(CMD.SET_PARAM, [cc, value & 0x7F, (value >> 7) & 0x7F]);
    seqRecordKnob(cc, value);
});

function makeUnits() {
    for (let i = 0; i < UNIT_NAMES.length; i++) {
        const row = document.createElement('div');
        row.className = 'unit-row';
        const label = document.createElement('span');
        label.textContent = 'TYPE';
        const select = document.createElement('select');
        select.className = 'unit-select';
        unitOptions(i).forEach(([name, value]) => {
            select.add(new Option(name, String(value)));
        });
        select.addEventListener('change', () => {
            const value = Number(select.value);
            setUnitDisplay(i, value, true);
            sendSysEx(CMD.SET_UNIT, [i, value]);
            for (const delay of [550, 1100, 1800]) {
                setTimeout(() => {
                    if (!connected()) return;
                    descFetching = false;
                    fetchDescriptors(0);
                }, delay);
            }
        });
        row.append(label, select);
        const host = $('unit-' + i);
        if (host) host.appendChild(row);
        unitEls.push(select);
    }
}

function setUnitDisplay(index, value, forceClear = false) {
    const select = unitEls[index];
    if (!select) return;
    const oldValue = unitValues[index];
    if (oldValue !== value) {
        if (forceClear) {
        if (index === 0) {
            for (const slot of [0, 1]) {
                const knob = knobEls[slot];
                if (knob) knob.setAttribute('label', PARAM_NAMES[slot]);
            }
            for (const slot of [20, 21, 22, 23, 24, 25, 26, 48, 49, 50]) {
                const knob = knobEls[slot];
                if (knob) { knob.hidden = true; knob.setAttribute('label', ''); }
            }
        } else if (index >= 3) {
            for (const slot of FIXED_RANGES[index]) {
                const knob = knobEls[slot];
                if (knob) knob.setAttribute('label', PARAM_NAMES[slot]);
            }
            const range = EDIT_RANGES[index];
            if (range) {
                const [base, count] = range;
                for (let i = 0; i < count; i++) {
                    const knob = knobEls[base + i];
                    if (knob) { knob.hidden = true; knob.setAttribute('label', ''); }
                }
            }
        }
        }
    }
    unitValues[index] = value;
    const text = String(value);
    if (Array.from(select.options).some((o) => o.value === text)) {
        select.value = text;
    }
    refreshUnitKnobs(index);
}

/* ------------------------------------------------------------- fullscreen */

function wireFullscreen(button, target) {
    button.addEventListener('click', async () => {
        if (document.fullscreenElement) {
            if (document.exitFullscreen) await document.exitFullscreen();
        } else if (target.requestFullscreen) {
            await target.requestFullscreen().catch(() => {});
        }
    });

    target.addEventListener('click', async (e) => {
        if (!document.fullscreenElement) return;
        const rect = target.getBoundingClientRect();
        const x = e.clientX - rect.left;
        const y = e.clientY - rect.top;
        if (x >= rect.width - 42 && x <= rect.width - 10 &&
            y >= 10 && y <= 42) {
            if (document.exitFullscreen) await document.exitFullscreen();
        }
    });
}

wireFullscreen($('keyboardFullscreen'), $('keyboard-section'));

/* ---------------------------------------------------------------- keyboard */

function octaveName() {
    return 'C' + (baseOctave - 1) + ' - B' + baseOctave;
}

function makePiano() {
    if (piano) piano.destroy();
    piano = new PianoKeyboard('piano', {
        octaves: 2,
        baseOctave,
        showLabels: true,
    });
    piano.addEventListener('noteon', (event) => {
        sendRaw([0x90, event.detail.note, event.detail.velocity]);
    });
    piano.addEventListener('noteoff', (event) => {
        sendRaw([0x80, event.detail.note, 0]);
    });
    octaveLabel.textContent = octaveName();
}

function setOctave(value) {
    baseOctave = Math.max(1, Math.min(6, value));
    makePiano();
}

$('octaveDown').addEventListener('click', () => setOctave(baseOctave - 1));
$('octaveUp').addEventListener('click', () => setOctave(baseOctave + 1));

function releaseHeldNotes() {
    if (piano) piano.releaseAll();
}
document.addEventListener('visibilitychange', () => {
    if (document.hidden) releaseHeldNotes();
});
window.addEventListener('blur', releaseHeldNotes);
window.addEventListener('pagehide', releaseHeldNotes);

/* -------------------------------------------------------------- sequencer */

const SEQ_STEPS = 16;
const seqNote = new Array(SEQ_STEPS).fill(0);
const seqVel = new Array(SEQ_STEPS).fill(0);
const seqGate = new Array(SEQ_STEPS).fill(0);
const seqMotion = Array.from({ length: PARAM_NAMES.length }, () => new Array(SEQ_STEPS).fill(-1));
const seqStepEls = [];
let seqPlaying = false;
let seqMotionRec = false;
let seqCurrentStep = 0;
let seqTimer = null;

function seqBpmValue() { return Math.max(30, Math.min(300, Number($('seqBpm').value) || 120)); }

function seqParamName(index) {
    const label = knobEls[index] && knobEls[index].getAttribute('label');
    return label || PARAM_NAMES[index] || ('EDIT ' + (index - 19));
}

function makeSequencer() {
    const grid = $('seqGrid');
    grid.innerHTML = '';
    for (let i = 0; i < SEQ_STEPS; i++) {
        const b = document.createElement('button');
        b.className = 'seq-step';
        b.textContent = String(i + 1);
        b.addEventListener('click', () => toggleSeqStep(i));
        grid.appendChild(b);
        seqStepEls.push(b);
    }
    renderMotionList();
    $('seqPlay').addEventListener('click', toggleSeqPlay);
    $('seqRec').addEventListener('click', toggleSeqMotionRec);
    $('seqBpm').addEventListener('change', () => {
        sendSysEx(CMD.SEQ_BPM, [seqBpmValue() & 0x7F, (seqBpmValue() >> 7) & 0x7F]);
        if (seqPlaying) startSeqTimer();
    });
    $('seqClear').addEventListener('click', clearSequencer);
    $('seqMotionClear').addEventListener('click', clearMotion);
    $('seqClock').addEventListener('change', () => {
        const ext = Number($('seqClock').value) === 1;
        $('seqBpm').disabled = ext;
        sendSysEx(CMD.SEQ_CLOCK, [ext ? 1 : 0]);
        if (seqPlaying) startSeqTimer();
    });
    sendSysEx(CMD.SEQ_LEN, [SEQ_STEPS]);
}

function setSeqCurrentStep(step) {
    seqCurrentStep = step;
    seqStepEls.forEach((el, i) => el.classList.toggle('current', i === step));
}

function stopSeqTimer() {
    if (seqTimer) clearInterval(seqTimer);
    seqTimer = null;
}

function startSeqTimer() {
    stopSeqTimer();
    if (!seqPlaying || Number($('seqClock').value) === 1) return;
    const interval = Math.max(30, Math.round(60000 / seqBpmValue() / 4));
    setSeqCurrentStep(0);
    seqTimer = setInterval(() => {
        setSeqCurrentStep((seqCurrentStep + 1) % SEQ_STEPS);
    }, interval);
}

function toggleSeqStep(i) {
    const note = Math.max(1, Math.min(127, Number($('seqNote').value) || 60));
    const vel = Math.max(1, Math.min(127, Number($('seqVel').value) || 100));
    seqGate[i] = seqGate[i] ? 0 : 1;
    if (seqGate[i]) { seqNote[i] = note; seqVel[i] = vel; }
    seqStepEls[i].classList.toggle('active', !!seqGate[i]);
    setSeqCurrentStep(i);
    sendSysEx(CMD.SEQ_STEP, [i, seqGate[i] ? seqNote[i] : 0, seqVel[i], seqGate[i]]);
}

function toggleSeqPlay() {
    seqPlaying = !seqPlaying;
    $('seqPlay').textContent = seqPlaying ? 'Stop' : 'Play';
    sendSysEx(CMD.SEQ_PLAY, [seqPlaying ? 1 : 0]);
    if (seqPlaying) startSeqTimer();
    else { stopSeqTimer(); setSeqCurrentStep(0); }
}

function toggleSeqMotionRec() {
    seqMotionRec = !seqMotionRec;
    $('seqRec').classList.toggle('active', seqMotionRec);
    $('seqRec').textContent = seqMotionRec ? 'Rec on' : 'Rec motion';
}

function sendSeqMotion(step, param, value) {
    const v = value < 0 ? 0x3FFF : value;
    sendSysEx(CMD.SEQ_MOTION, [step, param, v & 0x7F, (v >> 7) & 0x7F]);
}

function seqRecordKnob(param, value) {
    if (!seqMotionRec || !connected()) return;
    if (param < 0 || param >= PARAM_NAMES.length) return;
    seqMotion[param][seqCurrentStep] = value;
    sendSeqMotion(seqCurrentStep, param, value);
    seqStepEls[seqCurrentStep].classList.add('motion');
    renderMotionList();
}

function renderMotionList() {
    const host = $('seqMotionList');
    if (!host) return;
    host.innerHTML = '';
    let count = 0;
    for (let step = 0; step < SEQ_STEPS; step++) {
        for (let p = 0; p < PARAM_NAMES.length; p++) {
            const value = seqMotion[p][step];
            if (value < 0) continue;
            count++;
            const row = document.createElement('div');
            row.className = 'seq-motion-item';
            const text = document.createElement('span');
            text.textContent = String(step + 1) + '  ' + seqParamName(p) + '  ' + value;
            const remove = document.createElement('button');
            remove.textContent = 'x';
            remove.addEventListener('click', () => {
                seqMotion[p][step] = -1;
                sendSeqMotion(step, p, -1);
                refreshMotionMarks();
                renderMotionList();
            });
            row.append(text, remove);
            host.appendChild(row);
        }
    }
    if (!count) {
        const empty = document.createElement('div');
        empty.className = 'seq-motion-empty';
        empty.textContent = 'No motion recorded';
        host.appendChild(empty);
    }
}

function refreshMotionMarks() {
    for (let step = 0; step < SEQ_STEPS; step++) {
        let has = false;
        for (let p = 0; p < PARAM_NAMES.length; p++) {
            if (seqMotion[p][step] >= 0) { has = true; break; }
        }
        seqStepEls[step].classList.toggle('motion', has);
    }
}

function clearMotion() {
    for (let step = 0; step < SEQ_STEPS; step++) {
        for (let p = 0; p < PARAM_NAMES.length; p++) {
            if (seqMotion[p][step] < 0) continue;
            seqMotion[p][step] = -1;
            sendSeqMotion(step, p, -1);
        }
    }
    refreshMotionMarks();
    renderMotionList();
}

function clearSequencer() {
    for (let i = 0; i < SEQ_STEPS; i++) {
        seqGate[i] = 0; seqNote[i] = 0; seqVel[i] = 0;
        seqStepEls[i].classList.remove('active');
        for (let p = 0; p < PARAM_NAMES.length; p++) seqMotion[p][i] = -1;
    }
    refreshMotionMarks();
    renderMotionList();
    sendSysEx(CMD.SEQ_CLEAR, []);
}

/* ---------------------------------------------------------------- startup */

menuBtn.addEventListener('click', () => openMenu(!menu.classList.contains('open')));
menuClose.addEventListener('click', () => openMenu(false));
menuOverlay.addEventListener('click', () => openMenu(false));
for (const item of document.querySelectorAll('.nav-item')) {
    item.addEventListener('click', () => showScene(item.dataset.scene));
}
openMenu(false);

connectBtn.addEventListener('click', connect);
$('btBtn').addEventListener('click', connectBluetooth);
$('btKeyboardBtn').addEventListener('click', connectBtKeyboard);
$('pingBtn').addEventListener('click', () => sendSysEx(CMD.PING));
portSelect.addEventListener('change', () => {
    if (connected()) connect();
});

const extSelectEl = document.getElementById('extMidiSelect');
if (extSelectEl) extSelectEl.addEventListener('change', applyExternalMidi);
for (const id of ['extListenNotes', 'extListenCC']) {
    const el = document.getElementById(id);
    if (el) el.addEventListener('change', applyExternalMidi);
}

makeKnobs();
makeUnits();
refreshAllUnitKnobs();
makePiano();
makeSequencer();
refreshPorts();
if (window.isSecureContext && navigator.requestMIDIAccess) initMidiAccess();

if (!window.isSecureContext) {
    setConnection(false, 'Not secure');
    addLog('Insecure page origin: Web MIDI is disabled. Use localhost or HTTPS.', 'err');
} else {
}

