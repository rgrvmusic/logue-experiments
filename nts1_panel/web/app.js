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

const PARAM_NAMES = [
    'OSC SHAPE',
    'OSC SHIFT',
    'OSC LFO RATE',
    'OSC LFO DEPTH',
    'FILT CUTOFF',
    'FILT PEAK',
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
    '',
    '',
    '',
    '',
    '',
    '',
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
        refreshUnitSelect(a);
    } else if (kind === 1) {
        const knob = knobEls[a];
        if (knob) {
            knob.hidden = false;
            knob.setAttribute('label', name);
        }
    }
}
const KNOB_GROUPS = [
    ['knobs-osc',    [20, 21, 22, 23, 24, 25, 0, 1, 2, 3]],
    ['knobs-filter', [4, 5, 6, 7]],
    ['knobs-ampeg',  [8, 9, 10, 11]],
    ['knobs-mod',    [12, 13]],
    ['knobs-delay',  [14, 15, 16]],
    ['knobs-reverb', [17, 18, 19]],
];
const READ_INTERVAL_MS = 600;

const connection = $('connection');
const logBox = $('log');
const connectionText = $('connectionText');
const portSelect = $('portSelect');
const connectBtn = $('connectBtn');
const octaveLabel = $('octaveLabel');

let midi = null;
let portPairs = [];
let output = null;
let input = null;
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
}

/* ---------------------------------------------------------------- MIDI */

function pairName(pair) {
    return pair.out.name || pair.input.name || 'MIDI';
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

    if (!portPairs.length) {
    } else {
    }
}

async function connect() {
    if (!window.isSecureContext) {
        setConnection(false, 'Not secure');
        addLog('Insecure page origin: Web MIDI is disabled. Use localhost or HTTPS.', 'err');
        return;
    }
    if (navigator.requestMIDIAccess) {
        if (!midi) {
            try {
                midi = await navigator.requestMIDIAccess({ sysex: true });
                midi.onstatechange = () => {
                    refreshPorts();
                    if (connected()) addLog('MIDI ports changed.', 'err');
                };
            } catch (err) {
                addLog('MIDI access refused: ' + err.name, 'err');
            }
        }
        if (midi) {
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
                if (seqPlaying) { seqPlaying = false; $('seqPlay').textContent = 'Play'; }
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
        const panelId = d[4];
        const count = d[5];
        let at = 6;
        for (let i = 0; i < PARAM_NAMES.length && i < count; i++, at += 2) {
            if (at + 1 >= d.length - 1) break;
            const value = d[at] | (d[at + 1] << 7);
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
        for (let i = 0; i < UNIT_NAMES.length && PARAM_NAMES.length + i < count; i++, at += 2) {
            if (at + 1 >= d.length - 1) break;
            setUnitDisplay(i, d[at] | (d[at + 1] << 7));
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
            setUnitDisplay(i, value);
            sendSysEx(CMD.SET_UNIT, [i, value]);
            setTimeout(() => { if (connected()) fetchDescriptors(0); }, 350);
        });
        row.append(label, select);
        const host = $('unit-' + i);
        if (host) host.appendChild(row);
        unitEls.push(select);
    }
}

function setUnitDisplay(index, value) {
    const select = unitEls[index];
    if (!select) return;
    if (index === 0 && unitValues[0] !== value) {
        for (let i = 20; i < 26; i++) {
            const knob = knobEls[i];
            if (knob) { knob.hidden = true; knob.setAttribute('label', ''); }
        }
    }
    unitValues[index] = value;
    const text = String(value);
    if (Array.from(select.options).some((o) => o.value === text)) {
        select.value = text;
    }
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

const seqNote = new Array(64).fill(0);
const seqVel = new Array(64).fill(0);
const seqGate = new Array(64).fill(0);
const seqMotion = Array.from({ length: 64 }, () => new Array(64).fill(-1));
const seqStepEls = [];
let seqPlaying = false;
let seqParamIndex = 0;

function seqBpmValue() { return Math.max(30, Math.min(300, Number($('seqBpm').value) || 120)); }
function seqLenValue() { return Math.max(1, Math.min(64, Number($('seqLen').value) || 16)); }

function makeSequencer() {
    const grid = $('seqGrid');
    grid.innerHTML = '';
    for (let i = 0; i < 64; i++) {
        const b = document.createElement('button');
        b.className = 'seq-step';
        b.textContent = String(i + 1);
        b.addEventListener('click', () => toggleSeqStep(i));
        grid.appendChild(b);
        seqStepEls.push(b);
    }
    const param = $('seqParam');
    param.innerHTML = '';
    PARAM_NAMES.forEach((name, i) => param.add(new Option(name || ('EDIT ' + (i - 19)), String(i))));
    param.addEventListener('change', () => { seqParamIndex = Number(param.value); renderMotionLane(); });
    renderMotionLane();
    $('seqPlay').addEventListener('click', toggleSeqPlay);
    $('seqBpm').addEventListener('change', () => sendSysEx(CMD.SEQ_BPM, [seqBpmValue() & 0x7F, (seqBpmValue() >> 7) & 0x7F]));
    $('seqLen').addEventListener('change', () => { updateSeqLengthView(); sendSysEx(CMD.SEQ_LEN, [seqLenValue()]); });
    $('seqClear').addEventListener('click', clearSequencer);
    $('seqLaneClear').addEventListener('click', clearMotionLane);
    $('seqClock').addEventListener('change', () => {
        const ext = Number($('seqClock').value) === 1;
        $('seqBpm').disabled = ext;
        sendSysEx(CMD.SEQ_CLOCK, [ext ? 1 : 0]);
    });
    updateSeqLengthView();
}

function updateSeqLengthView() {
    const len = seqLenValue();
    seqStepEls.forEach((el, i) => { el.style.opacity = i < len ? '1' : '0.35'; });
}

function toggleSeqStep(i) {
    if (i >= seqLenValue()) return;
    const note = Math.max(1, Math.min(127, Number($('seqNote').value) || 60));
    const vel = Math.max(1, Math.min(127, Number($('seqVel').value) || 100));
    seqGate[i] = seqGate[i] ? 0 : 1;
    if (seqGate[i]) { seqNote[i] = note; seqVel[i] = vel; }
    seqStepEls[i].classList.toggle('active', !!seqGate[i]);
    sendSysEx(CMD.SEQ_STEP, [i, seqGate[i] ? seqNote[i] : 0, seqVel[i], seqGate[i]]);
}

function toggleSeqPlay() {
    seqPlaying = !seqPlaying;
    $('seqPlay').textContent = seqPlaying ? 'Stop' : 'Play';
    sendSysEx(CMD.SEQ_PLAY, [seqPlaying ? 1 : 0]);
}

function clearSequencer() {
    for (let i = 0; i < 64; i++) {
        seqGate[i] = 0; seqNote[i] = 0; seqVel[i] = 0;
        seqStepEls[i].classList.remove('active');
        for (let p = 0; p < seqMotion.length; p++) seqMotion[p][i] = -1;
    }
    renderMotionLane();
    sendSysEx(CMD.SEQ_CLEAR, []);
}

function sendSeqMotion(step, value) {
    const v = value < 0 ? 0x3FFF : value;
    sendSysEx(CMD.SEQ_MOTION, [step, seqParamIndex, v & 0x7F, (v >> 7) & 0x7F]);
}

function renderMotionLane() {
    const host = $('seqMotion');
    host.innerHTML = '';
    for (let i = 0; i < 64; i++) {
        const cell = document.createElement('div');
        cell.className = 'seq-motion-cell';
        const input = document.createElement('input');
        input.type = 'range'; input.min = '-1'; input.max = '1023'; input.step = '1';
        input.value = String(seqMotion[seqParamIndex][i]);
        const label = document.createElement('span');
        label.textContent = seqMotion[seqParamIndex][i] < 0 ? '-' : String(seqMotion[seqParamIndex][i]);
        input.addEventListener('input', () => {
            const v = Number(input.value);
            seqMotion[seqParamIndex][i] = v;
            label.textContent = v < 0 ? '-' : String(v);
            sendSeqMotion(i, v);
        });
        cell.append(input, label);
        host.appendChild(cell);
    }
}

function clearMotionLane() {
    for (let i = 0; i < 64; i++) {
        seqMotion[seqParamIndex][i] = -1;
        sendSeqMotion(i, -1);
    }
    renderMotionLane();
}

/* ---------------------------------------------------------------- startup */

connectBtn.addEventListener('click', connect);
$('btBtn').addEventListener('click', connectBluetooth);
$('pingBtn').addEventListener('click', () => sendSysEx(CMD.PING));
portSelect.addEventListener('change', () => {
    if (connected()) connect();
});

makeKnobs();
makeUnits();
makePiano();
makeSequencer();
refreshPorts();

if (!window.isSecureContext) {
    setConnection(false, 'Not secure');
    addLog('Insecure page origin: Web MIDI is disabled. Use localhost or HTTPS.', 'err');
} else {
}

