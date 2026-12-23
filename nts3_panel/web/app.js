/* NTS-3 CLUE web control over Web MIDI and BLE MIDI. */

import {
    CMD,
    SLOT_COUNT,
    PARAM_COUNT,
    FIELD_COUNT,
    ROUTING_NAMES,
    Nts3PanelClient,
    TouchPad,
    BpmClock,
    Nts3MidiControl,
    parseNts3ProgramDump,
    parseNts3ProgramNumber,
} from './nts3panel.js';

const $ = (id) => document.getElementById(id);

const BT_SERVICE = '03b80e5a-ede8-4b33-a751-6ce34ec4c700';
const BT_CHARACTERISTIC = '7772e5db-3868-4112-a1a9-f2669d106bf3';
const READ_INTERVAL_MS = 180;
const INFO_INTERVAL_MS = 1200;

const knobEls = Array.from({ length: SLOT_COUNT }, () => []);
const holdState = [false, false, false, false];

const connection = $('connection');
const connectionText = $('connectionText');
const portSelect = $('portSelect');
const logBox = $('log');
const menuBtn = $('menu-btn');
const menu = $('menu');
const menuOverlay = $('menu-overlay');
const menuClose = $('menu-close');

let currentScene = 'config';
let midi = null;
let portPairs = [];
let output = null;
let input = null;
let btChar = null;
let btDevice = null;
let btQueue = Promise.resolve();
let pollTimer = null;
let infoTimer = null;
let pollSlot = 0;
let infoSlot = 0;
let nts3Outputs = [];
let nts3Inputs = [];
let nts3Timer = null;
let nts3Rx = [];
let logLines = 0;
let inputMuted = false;

const client = new Nts3PanelClient({
    send: (bytes) => sendRaw(bytes),
    onLog: (text, cls) => addLog(text, cls),
    onChange: (event) => handleClientChange(event),
});
const slots = client.slots;
const programInfo = client.programInfo;

const nts3Midi = new Nts3MidiControl({
    send: (bytes) => {
        let sent = false;
        for (const out of nts3Outputs) {
            try {
                out.send(Uint8Array.from(bytes));
                sent = true;
            } catch (err) {
                addLog('NTS-3 MIDI send: ' + (err.message || err.name), 'err');
            }
        }
        return sent;
    },
    onLog: (text, cls) => addLog(text, cls),
});

function addLog(text, cls) {
    if (!logBox) return;
    if (logLines === 0) logBox.innerHTML = '';
    const line = document.createElement('div');
    line.textContent = text;
    if (cls) line.className = cls;
    logBox.appendChild(line);
    logBox.scrollTop = logBox.scrollHeight;
    logLines++;
}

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

function setConnection(on, text) {
    document.body.classList.toggle('connected', on);
    connection.classList.toggle('connected', on);
    connectionText.textContent = text;
    if (on && currentScene === 'config') showScene('main');
    else if (!on && currentScene === 'main') showScene('config');
}

function pairName(pair) {
    return pair.name || (pair.out && pair.out.name) || 'MIDI port';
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
    for (let i = 0; i < portPairs.length; i++) {
        const opt = document.createElement('option');
        opt.value = String(i);
        opt.textContent = pairName(portPairs[i]);
        portSelect.appendChild(opt);
    }
    if (previous && Number(previous) < portPairs.length) {
        portSelect.value = previous;
    } else {
        const clue = portPairs.findIndex((p) => /clue/i.test(pairName(p)));
        if (clue >= 0) portSelect.value = String(clue);
    }
}

function setupNts3Usb() {
    if (!midi) return;
    const outs = Array.from(midi.outputs.values());
    const ins = Array.from(midi.inputs.values());
    const match = (p) => /nts-?3|kaoss/i.test(p.name || '') && !/clue/i.test(p.name || '');
    for (const old of nts3Inputs) old.onmidimessage = null;
    nts3Outputs = outs.filter(match);
    nts3Inputs = ins.filter(match);
    const status = $('nts3Status');
    if (!nts3Outputs.length || !nts3Inputs.length) {
        if (status) status.textContent = 'NTS-3 USB MIDI: not found';
        return;
    }
    for (const inp of nts3Inputs) {
        if (inp.open) inp.open();
        inp.onmidimessage = onNts3Midi;
    }
    for (const out of nts3Outputs) {
        if (out.open) out.open();
    }
    if (status) status.textContent = 'NTS-3 USB MIDI: ' + (nts3Outputs[0].name || 'connected');
    if (nts3Timer) clearInterval(nts3Timer);
    nts3Timer = setInterval(requestNts3Program, 5000);
    requestNts3Program();
}

function requestNts3Program() {
    if (!nts3Outputs.length) return;
    const dumpReq = Uint8Array.from([0xF0, 0x42, 0x30, 0x00, 0x01, 0x72, 0x10, 0xF7]);
    const numReq = Uint8Array.from([0xF0, 0x42, 0x30, 0x00, 0x01, 0x72, 0x0D, 0xF7]);
    for (const out of nts3Outputs) {
        try {
            out.send(dumpReq);
            out.send(numReq);
        } catch (err) {
            addLog('NTS-3 USB request: ' + (err.message || err.name), 'err');
        }
    }
}

function onNts3Midi(event) {
    for (const byte of event.data) feedNts3Byte(byte);
}

function feedNts3Byte(byte) {
    if (byte >= 0xF8) return;
    if (byte === 0xF0) {
        nts3Rx = [0xF0];
        return;
    }
    if (!nts3Rx.length) return;
    nts3Rx.push(byte);
    if (byte === 0xF7) {
        const msg = nts3Rx;
        nts3Rx = [];
        handleNts3SysEx(msg);
    }
}

function syncRoutingSelect(routing) {
    const routingSelect = $('routingSelect');
    if (!routingSelect) return;
    if (document.activeElement === routingSelect) return;
    if (routing !== null && routing !== undefined && routing >= 0 && routing <= 5) {
        routingSelect.value = String(routing);
    }
}

function handleNts3SysEx(d) {
    const program = parseNts3ProgramDump(d);
    if (program) {
        programInfo.name = program.name;
        programInfo.routing = program.routing;
        syncRoutingSelect(program.routing);
        updateOverall();
        addLog('Program dump: name "' + program.name + '", routing ' + program.routing, 'ok');
        return;
    }
    const number = parseNts3ProgramNumber(d);
    if (number !== null) {
        programInfo.number = number;
        updateOverall();
    }
}

function updateOverall() {
    const number = programInfo.number !== null ? programInfo.number : programInfo.displayNumber;
    $('progNumber').textContent = number !== null && number !== undefined ? String(number) : '--';
    const name = programInfo.name || programInfo.displayName || '';
    $('progName').textContent = name || '--';
    const routing = programInfo.routing;
    $('progRouting').textContent = routing !== null && routing !== undefined
        ? (ROUTING_NAMES[routing] || String(routing))
        : '--';
    $('progDisplay').textContent = programInfo.display ? programInfo.display : '';
}

async function initMidiAccess() {
    if (!window.isSecureContext || !navigator.requestMIDIAccess) return false;
    if (!midi) {
        try {
            midi = await navigator.requestMIDIAccess({ sysex: true });
            midi.onstatechange = () => {
                refreshPorts();
                setupNts3Usb();
                if (connected()) addLog('MIDI ports changed.', 'err');
            };
        } catch (err) {
            addLog('MIDI access refused: ' + err.name, 'err');
            return false;
        }
    }
    refreshPorts();
    setupNts3Usb();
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
    if (infoTimer) clearInterval(infoTimer);
    pollTimer = null;
    infoTimer = null;
}

function startPolling() {
    stopPolling();
    client.ping();
    pollSlot = 0;
    infoSlot = 0;
    requestAllInfo();
    client.getProg();
    pollTimer = setInterval(pollNextSlot, READ_INTERVAL_MS);
    infoTimer = setInterval(pollNextInfo, INFO_INTERVAL_MS);
}

function pollNextSlot() {
    if (!connected()) return;
    client.readSlot(pollSlot & 0x7F);
    pollSlot = (pollSlot + 1) % SLOT_COUNT;
}

function pollNextInfo() {
    if (!connected()) return;
    client.getInfo(infoSlot & 0x7F);
    infoSlot = (infoSlot + 1) % SLOT_COUNT;
}

function requestAllInfo() {
    for (let s = 0; s < SLOT_COUNT; s++) client.getInfo(s);
}

function connectMidi() {
    const idx = Number(portSelect.value);
    const pair = portPairs[idx] || portPairs[0];
    if (!pair) {
        addLog('No matching MIDI port pair found.', 'err');
        return;
    }
    if (input && input.onmidimessage) input.onmidimessage = null;
    if (btChar) {
        try { btChar.removeEventListener('characteristicvaluechanged', onBtNotify); } catch (e) {}
        btChar = null;
    }
    if (btDevice) {
        try { btDevice.gatt.disconnect(); } catch (e) {}
        btDevice = null;
    }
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
        if (input && input.onmidimessage) input.onmidimessage = null;
        output = null;
        input = null;

        const device = await navigator.bluetooth.requestDevice({
            filters: [{ namePrefix: 'NTS3-CLUE' }],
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
        addLog('Connected to NTS3-CLUE over Bluetooth', 'ok');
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
    for (; at < v.length; at++) feedMidiByte(v[at]);
}

function btWrite(bytes) {
    if (!btChar) return false;
    for (const b of bytes) {
        const now = Date.now();
        const packet = new Uint8Array(3);
        packet[0] = 0x80 | ((now >> 7) & 0x3F);
        packet[1] = 0x80 | (now & 0x7F);
        packet[2] = b;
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

function onMidiMessage(event) {
    for (const byte of event.data) feedMidiByte(byte);
}

function feedMidiByte(byte) {
    client.feedMidiByte(byte);
}

function handleClientChange(event) {
    if (!event) return;
    if (event.type === 'slot' || event.type === 'info') updateSlotUI(event.slot);
    else if (event.type === 'program') updateOverall();
}

function makeKnobs() {
    for (let slot = 0; slot < SLOT_COUNT; slot++) {
        const group = $('knobs-fx' + (slot + 1));
        for (let param = 0; param < PARAM_COUNT; param++) {
            const el = document.createElement('pad-knob');
            el.setAttribute('label', 'PARAM ' + (param + 1));
            el.setAttribute('sublabel', 'SYSEX 0x04');
            el.setAttribute('cc', String(slot * PARAM_COUNT + param));
            el.setAttribute('min', '0');
            el.setAttribute('max', '1023');
            el.setAttribute('value', '0');
            el.setAttribute('default', '0');
            group.appendChild(el);
            knobEls[slot][param] = el;
        }
    }
}

function setKnobDisplay(slot, param, value) {
    const el = knobEls[slot][param];
    if (!el) return;
    const num = Math.round(Number(value));
    if (!Number.isFinite(num)) return;
    el.setAttribute('value', String(num));
    el.setAttribute('display', String(num));
}

function updateSlotUI(slot) {
    const data = slots[slot];
    const info = data.info;
    const flags = data.fields[0];
    const knownFlags = flags !== null;
    const on = knownFlags && (flags & 1) !== 0;
    const frozen = client.isFrozen(slot);
    const nameEl = $('fx-name-' + slot);
    const onBtn = $('fx-on-' + slot);

    if (nameEl) {
        const fx = info.fx || '';
        if (fx) nameEl.textContent = fx;
        else if (knownFlags && !on) nameEl.textContent = 'OFF';
        else nameEl.textContent = '--';
        nameEl.classList.toggle('off', knownFlags && !on);
        nameEl.classList.toggle('frozen', frozen);
    }
    if (onBtn) {
        onBtn.textContent = on ? 'ON' : 'OFF';
        onBtn.classList.toggle('active', on);
        onBtn.disabled = !knownFlags;
    }
    const holdBtn = $('fx-hold-' + slot);
    if (holdBtn) holdBtn.classList.toggle('active', holdState[slot]);
    const freezeBtn = $('fx-freeze-' + slot);
    if (freezeBtn) {
        freezeBtn.classList.toggle('active', frozen);
        freezeBtn.disabled = data.fields[1] === null;
    }

    for (let p = 0; p < PARAM_COUNT; p++) {
        const el = knobEls[slot][p];
        if (!el) continue;
        const hasName = info.count > 0 && p < info.count;
        el.hidden = info.count > 0 && p >= info.count;
        const label = hasName && info.names[p] ? info.names[p] : 'PARAM ' + (p + 1);
        if (el.getAttribute('label') !== label) el.setAttribute('label', label);
        const [mn, mx] = client.paramRange(slot, p);
        if (el.getAttribute('min') !== String(mn)) el.setAttribute('min', String(mn));
        if (el.getAttribute('max') !== String(mx)) el.setAttribute('max', String(mx));
        const value = data.params[p];
        if (value !== null) setKnobDisplay(slot, p, value);
    }
}

function updateAllSlots() {
    for (let s = 0; s < SLOT_COUNT; s++) updateSlotUI(s);
}

$('segments').addEventListener('cc-change', (event) => {
    const detail = event.detail || {};
    const cc = Number(detail.cc);
    const value = Number(detail.value);
    if (!Number.isInteger(cc) || cc < 0 || cc >= SLOT_COUNT * PARAM_COUNT) return;
    if (!Number.isFinite(value)) return;
    const slot = Math.floor(cc / PARAM_COUNT);
    const param = cc % PARAM_COUNT;
    client.setParamActual(slot, param, value);
});

for (let slot = 0; slot < SLOT_COUNT; slot++) {
    const onBtn = $('fx-on-' + slot);
    if (onBtn) {
        onBtn.addEventListener('click', () => {
            if (slots[slot].fields[0] === null) return;
            client.toggleOn(slot);
        });
    }
    const freezeBtn = $('fx-freeze-' + slot);
    if (freezeBtn) {
        freezeBtn.addEventListener('click', () => {
            if (slots[slot].fields[1] === null) return;
            client.toggleFreeze(slot);
        });
    }
    const holdBtn = $('fx-hold-' + slot);
    if (holdBtn) {
        holdBtn.addEventListener('click', () => {
            holdState[slot] = !holdState[slot];
            nts3Midi.setFxHold(slot, holdState[slot]);
            updateSlotUI(slot);
        });
    }
    const selectRange = $('fx-select-' + slot);
    const selectValue = $('fx-select-val-' + slot);
    if (selectRange) {
        selectRange.addEventListener('input', () => {
            if (selectValue) selectValue.textContent = selectRange.value;
        });
        selectRange.addEventListener('change', () => {
            const v = Number(selectRange.value);
            if (selectValue) selectValue.textContent = String(v);
            nts3Midi.selectEffect(slot, v);
        });
    }
}

const xyPad = $('xyPad');
const xyDot = $('xyDot');
const padReadout = $('padReadout');
const padHoldBtn = $('padHoldBtn');
let padPointer = null;
let padLastSend = 0;

function padCoords(event) {
    const rect = xyPad.getBoundingClientRect();
    const x = Math.max(0, Math.min(1023, Math.round(((event.clientX - rect.left) / rect.width) * 1023)));
    const y = Math.max(0, Math.min(1023, Math.round(((event.clientY - rect.top) / rect.height) * 1023)));
    return [x, y];
}

const touchPad = new TouchPad({
    sendTouch: (x, y, down) => client.setTouch(x, y, down),
    onChange: ({ x, y, down, latch }) => {
        xyDot.style.left = ((x / 1023) * 100) + '%';
        xyDot.style.top = ((y / 1023) * 100) + '%';
        xyPad.classList.toggle('active', down);
        padReadout.textContent = 'X ' + x + ' Y ' + y;
        if (padHoldBtn) {
            padHoldBtn.textContent = latch ? 'Latch ON' : 'Latch OFF';
            padHoldBtn.classList.toggle('active', latch);
        }
    },
    intervalMs: 70,
});

xyPad.addEventListener('pointerdown', (event) => {
    event.preventDefault();
    padPointer = event.pointerId;
    try { xyPad.setPointerCapture(event.pointerId); } catch (e) {}
    const [x, y] = padCoords(event);
    padLastSend = performance.now();
    touchPad.press(x, y);
});

xyPad.addEventListener('pointermove', (event) => {
    if (padPointer !== event.pointerId) return;
    const now = performance.now();
    if (now - padLastSend < 30) return;
    padLastSend = now;
    const [x, y] = padCoords(event);
    touchPad.move(x, y);
});

function endPad(event) {
    if (padPointer !== event.pointerId) return;
    padPointer = null;
    try { xyPad.releasePointerCapture(event.pointerId); } catch (e) {}
    const [x, y] = padCoords(event);
    touchPad.move(x, y);
    touchPad.lift();
}

xyPad.addEventListener('pointerup', endPad);
xyPad.addEventListener('pointercancel', endPad);

if (padHoldBtn) {
    padHoldBtn.addEventListener('click', () => {
        touchPad.setLatch(!touchPad.latch);
    });
}

const routingSelect = $('routingSelect');
if (routingSelect) {
    routingSelect.addEventListener('change', () => {
        nts3Midi.setRouting(Number(routingSelect.value));
    });
}

const masterVolume = $('masterVolume');
if (masterVolume) {
    masterVolume.addEventListener('input', () => {
        nts3Midi.setMasterVolume(Number(masterVolume.value));
    });
}

const inputMuteBtn = $('inputMute');
if (inputMuteBtn) {
    inputMuteBtn.addEventListener('click', () => {
        inputMuted = !inputMuted;
        inputMuteBtn.textContent = inputMuted ? 'ON' : 'OFF';
        inputMuteBtn.classList.toggle('active', inputMuted);
        nts3Midi.setInputMute(inputMuted);
    });
}

const bpmInput = $('bpmInput');
const bpmToggle = $('bpmToggle');
const bpmClock = new BpmClock({
    sendClock: () => nts3Midi.sendClock(),
    getBpm: () => Number(bpmInput ? bpmInput.value : 120),
});

function updateBpmButton() {
    if (!bpmToggle) return;
    bpmToggle.textContent = bpmClock.running ? 'Clock ON' : 'Clock OFF';
    bpmToggle.classList.toggle('active', bpmClock.running);
}

if (bpmToggle) {
    bpmToggle.addEventListener('click', () => {
        if (bpmClock.running) {
            bpmClock.stop();
        } else {
            if (bpmInput) {
                const bpm = Math.max(20, Math.min(300, Number(bpmInput.value) || 120));
                bpmInput.value = String(Math.round(bpm));
            }
            if (!nts3Outputs.length) addLog('BPM clock needs the NTS-3 USB MIDI port.', 'err');
            bpmClock.start();
        }
        updateBpmButton();
    });
}
if (bpmInput) {
    bpmInput.addEventListener('change', () => {
        const bpm = Math.max(20, Math.min(300, Number(bpmInput.value) || 120));
        bpmInput.value = String(Math.round(bpm));
        if (bpmClock.running) bpmClock.start();
    });
}

menuBtn.addEventListener('click', () => openMenu(!menu.classList.contains('open')));
menuClose.addEventListener('click', () => openMenu(false));
menuOverlay.addEventListener('click', () => openMenu(false));
for (const item of document.querySelectorAll('.nav-item')) {
    item.addEventListener('click', () => showScene(item.dataset.scene));
}

$('connectBtn').addEventListener('click', connect);
$('btBtn').addEventListener('click', connectBluetooth);
$('pingBtn').addEventListener('click', () => client.ping());
$('refreshNamesBtn').addEventListener('click', () => {
    client.refreshNames();
    requestAllInfo();
    addLog('Requested effect and parameter name refresh.', 'ok');
});
$('readProgramBtn').addEventListener('click', () => {
    client.getProg();
    requestNts3Program();
});
portSelect.addEventListener('change', () => {
    if (connected()) connectMidi();
});

makeKnobs();
updateAllSlots();
updateOverall();
updateBpmButton();
