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
};

const PARAM_NAMES = [
    'OSC SHAPE',
    'OSC LFO DEPTH',
    'OSC LFO RATE',
    'FILT CUTOFF',
    'FILT PEAK',
    'AMP ATTACK',
    'AMP RELEASE',
    'MOD DEPTH',
    'DEL MIX',
    'REV MIX',
];

const UNIT_NAMES = [
    'OSC TYPE',
    'AMPEG TYPE',
    'FILT TYPE',
    'MOD TYPE',
    'DEL TYPE',
    'REV TYPE',
];

const MAX_UNIT_TYPE = 63;
const READ_INTERVAL_MS = 600;

const connection = $('connection');
const connectionText = $('connectionText');
const connectHint = $('connectHint');
const portSelect = $('portSelect');
const connectBtn = $('connectBtn');
const deviceMeta = $('deviceMeta');
const knobs = $('knobs');
const units = $('units');
const logBox = $('log');
const octaveLabel = $('octaveLabel');

let midi = null;
let portPairs = [];
let output = null;
let input = null;
let btChar = null;
let btDevice = null;
let btQueue = Promise.resolve();
let pollTimer = null;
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
    if (!text) return;
    if (logLines === 0) logBox.innerHTML = '';
    const line = document.createElement('div');
    line.textContent = (cls === 'err' ? 'error: ' : cls === 'ok' ? 'ok: ' : '') + text;
    logBox.appendChild(line);
    if (++logLines > 120) {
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
        connectHint.textContent = 'No MIDI ports found. Connect the CLUE over BLE MIDI and press Rescan.';
    } else {
        connectHint.textContent = `${portPairs.length} MIDI port pair(s). Choose NTS1-CLUE and press Connect.`;
    }
}

async function connect() {
    if (!window.isSecureContext) {
        setConnection(false, 'Not secure');
        connectHint.textContent = 'Web MIDI is blocked on plain HTTP. Use http://localhost:8000 or serve the page over HTTPS.';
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
    connectHint.textContent = 'No Web MIDI ports and Web Bluetooth is not available. Use Chrome on Android over HTTPS, or desktop Chrome with BLE MIDI.';
    addLog('No MIDI transport available.', 'err');
}

function stopPolling() {
    if (pollTimer) clearInterval(pollTimer);
    pollTimer = null;
}

function startPolling() {
    stopPolling();
    sendSysEx(CMD.PING);
    sendSysEx(CMD.READ_ALL);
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
    deviceMeta.textContent = 'Connected to ' + pair.name + '. Reading NTS-1 values over SysEx.';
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
                setConnection(false, 'Disconnected');
                addLog('Bluetooth disconnected.', 'err');
            }
        });

        setConnection(true, 'Bluetooth');
        deviceMeta.textContent = 'Connected to NTS1-CLUE over Bluetooth. Reading NTS-1 values over SysEx.';
        addLog('Connected to NTS1-CLUE over Bluetooth', 'ok');
        startPolling();
    } catch (err) {
        setConnection(false, 'Bluetooth error');
        connectHint.textContent = 'Bluetooth: ' + (err.message || err.name) + '. Press Connect Bluetooth to scan again.';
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
        deviceMeta.textContent = `NTS-1 connected. Panel ID ${panelId}. ${count} values.`;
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
    }
}

/* ---------------------------------------------------------------- controls */

function makeKnobs() {
    for (let i = 0; i < PARAM_NAMES.length; i++) {
        const el = document.createElement('pad-knob');
        el.setAttribute('label', PARAM_NAMES[i]);
        el.setAttribute('sublabel', 'SYSEX 0x03');
        el.setAttribute('cc', String(i));
        el.setAttribute('min', '0');
        el.setAttribute('max', '1023');
        el.setAttribute('value', '0');
        el.setAttribute('default', '0');
        knobs.appendChild(el);
        knobEls.push(el);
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

knobs.addEventListener('cc-change', (event) => {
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
        label.textContent = UNIT_NAMES[i];
        const minus = document.createElement('button');
        minus.className = 'octave-btn';
        minus.textContent = '-';
        const value = document.createElement('span');
        value.className = 'unit-value';
        value.textContent = '0';
        const plus = document.createElement('button');
        plus.className = 'octave-btn';
        plus.textContent = '+';
        minus.addEventListener('click', () => stepUnit(i, -1));
        plus.addEventListener('click', () => stepUnit(i, 1));
        row.append(label, minus, value, plus);
        units.appendChild(row);
        unitEls.push(value);
    }
}

function setUnitDisplay(index, value) {
    if (index < 0 || index >= unitEls.length) return;
    unitValues[index] = value;
    unitEls[index].textContent = String(value);
}

function stepUnit(index, delta) {
    const next = Math.max(0, Math.min(MAX_UNIT_TYPE, unitValues[index] + delta));
    setUnitDisplay(index, next);
    sendSysEx(CMD.SET_UNIT, [index, next]);
}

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
refreshPorts();

if (!window.isSecureContext) {
    setConnection(false, 'Not secure');
    connectHint.textContent = 'Web MIDI is blocked on plain HTTP. Use http://localhost:8000 or serve the page over HTTPS.';
    addLog('Insecure page origin: Web MIDI is disabled. Use localhost or HTTPS.', 'err');
} else {
    connectHint.textContent = 'Press Connect MIDI or Connect Bluetooth to start.';
}

