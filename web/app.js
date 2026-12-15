import { Emp16MidiClient } from './midi.js';

/* Physical mappings confirmed in docs/hardware.md */
const PAD_TO_RGB_IDX = [11, 12, 19, 20, 10, 13, 18, 21, 9, 14, 17, 22, 8, 15, 16, 23];

const KNOB_LABELS = ['K1', 'K2', 'K3', 'K4', 'NAV'];
const KNOB_FULL_NAMES = ['Knob 1 (K1)', 'Knob 2 (K2)', 'Knob 3 (K3)', 'Knob 4 (K4)', 'Nav Encoder'];
const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
const BANK_MONO_BIT = [5, 4, 3, 2]; // A=5, B=4, C=3, D=2

function noteName(n) {
  const oct = Math.floor(n / 12) - 1;
  return `${NOTE_NAMES[n % 12]}${oct}`;
}

function rgb6ToCss([r, g, b]) {
  if (r === 0 && g === 0 && b === 0) return '#2c313b';
  const s = (v) => Math.min(255, Math.round((v * 255) / 63));
  return `rgb(${s(r)}, ${s(g)}, ${s(b)})`;
}

function rgb6ToHex([r, g, b]) {
  const h = (v) => Math.min(255, Math.round((v * 255) / 63)).toString(16).padStart(2, '0');
  return `#${h(r)}${h(g)}${h(b)}`;
}

function hexToRgb6(hex) {
  const v = parseInt(hex.slice(1), 16);
  return [
    Math.round((((v >> 16) & 0xFF) * 63) / 255),
    Math.round((((v >> 8) & 0xFF) * 63) / 255),
    Math.round(((v & 0xFF) * 63) / 255),
  ];
}

function buildDefaultState() {
  const palette = [];
  palette.push([0, 0, 0], [48, 0, 0], [0, 48, 0], [0, 0, 48], [48, 44, 0], [0, 48, 48], [48, 0, 48], [40, 40, 40]);
  for (let i = 8; i < 64; i++) {
    const h = Math.floor(((i - 8) * 192) / 56);
    let r = 0, g = 0, b = 0;
    if (h < 64) { r = 63 - h; g = h; }
    else if (h < 128) { g = 63 - (h - 64); b = h - 64; }
    else { b = 63 - (h - 128); r = h - 128; }
    palette.push([Math.floor((r * 3) / 4), Math.floor((g * 3) / 4), Math.floor((b * 3) / 4)]);
  }

  const bankColors = [3, 2, 4, 6];
  const pads = Array.from({ length: 4 }, (_, bank) =>
    Array.from({ length: 16 }, (_, p) => ({
      channel: 9,
      number: 36 + bank * 16 + p,
      idleColor: bankColors[bank],
      hitColor: 7,
      mode: 0,
    }))
  );

  const faders = Array.from({ length: 4 }, (_, i) => ({
    channel: 0,
    cc: 70 + i,
    minVal: 0,
    maxVal: 127,
    liveVal: 0,
  }));

  const encoders = Array.from({ length: 5 }, (_, i) => ({
    channel: 0,
    cc: 16 + i,
    mode: 0,
    liveVal: 64,
  }));

  return {
    fwVersion: null,
    activeBank: 0,
    externalLeds: false,
    bleEnabled: false,
    trsMirror: true,
    touchToSelect: true,
    oledLine1: 'READY',
    oledLine2: 'USB+BLE MIDI',
    padPressed: new Array(16).fill(false),
    dynamics: {
      threshold: 110,
      maxAdc: 2400,
      curve: 0,
      scanMs: 5,
      maskMs: 25,
      fullLevel: false,
    },
    pads,
    faders,
    encoders,
    palette,
    extRgbState: new Array(25).fill(0),
    fullLevelLedOverride: false,
    monoLedMask: 0,
    brushColor: 1,
    activeTab: 'control',
    selected: { type: 'pad', index: 0 },
  };
}

const midi = new Emp16MidiClient();
let state = buildDefaultState();

/* DOM refs */
const $ = (id) => document.getElementById(id);
const noticeEl = $('notice-banner');
const portSelect = $('port-select');
const connDot = $('conn-dot');
const fwBadge = $('fw-badge');
const logEl = $('midi-log');
let toastTimer = null;

function showToast(msg) {
  const t = $('toast');
  t.textContent = msg;
  t.classList.remove('hidden');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => t.classList.add('hidden'), 2200);
}

function showNotice(msg, isError = false) {
  if (!msg) {
    noticeEl.classList.add('hidden');
    return;
  }
  noticeEl.textContent = msg;
  noticeEl.classList.toggle('error', isError);
  noticeEl.classList.remove('hidden');
}

function appendLog(dir, bytes) {
  const now = new Date();
  const ts = now.toTimeString().slice(0, 8) + '.' + String(now.getMilliseconds()).padStart(3, '0');
  const hex = bytes.map((b) => b.toString(16).padStart(2, '0')).join(' ');
  const div = document.createElement('div');
  div.className = `log-entry ${dir}`;
  div.textContent = `[${ts}] ${dir.toUpperCase()}  ${hex}`;
  logEl.appendChild(div);
  while (logEl.children.length > 200) {
    logEl.removeChild(logEl.firstChild);
  }
  logEl.scrollTop = logEl.scrollHeight;
}

function setOledStatus(l1, l2) {
  state.oledLine1 = l1;
  state.oledLine2 = l2;
  renderOled();
}

/* --------------------------------------------------------------------------
 * Device Sync (SysEx 0x01..0x05)
 * -------------------------------------------------------------------------- */

async function syncFromDevice() {
  if (!midi.isConnected()) return;
  try {
    const ping = await midi.requestSysEx(0x01);
    const maj = ping[0], min = ping[1];
    state.fwVersion = `v${maj}.${min}`;
    state.activeBank = ping[2] ?? 0;
    state.externalLeds = Boolean(ping[3]);
    state.bleEnabled = Boolean(ping[4]);

    fwBadge.textContent = `OpenFW ${state.fwVersion}`;
    fwBadge.classList.add('ok');

    if (maj > 0 || min >= 6) {
      const glob = await midi.requestSysEx(0x02);
      state.activeBank = glob[0];
      state.externalLeds = Boolean(glob[1]);
      state.bleEnabled = Boolean(glob[2]);
      state.trsMirror = Boolean(glob[3]);
      state.dynamics.threshold = (glob[4] << 7) | glob[5];
      state.dynamics.maxAdc = (glob[6] << 7) | glob[7];
      state.dynamics.curve = glob[8];
      state.dynamics.scanMs = glob[9];
      state.dynamics.maskMs = glob[10];
      state.dynamics.fullLevel = Boolean(glob[11]);

      for (let b = 0; b < 4; b++) {
        for (let start = 0; start < 16; start += 8) {
          const p = await midi.requestSysEx(0x03, [b, start, 8]);
          const count = p[2];
          for (let i = 0; i < count; i++) {
            const off = 3 + i * 5;
            state.pads[b][start + i] = {
              channel: p[off],
              number: p[off + 1],
              idleColor: p[off + 2],
              hitColor: p[off + 3],
              mode: p[off + 4],
            };
          }
        }
      }

      const ctrl = await midi.requestSysEx(0x04);
      for (let f = 0; f < 4; f++) {
        const o = f * 4;
        state.faders[f].channel = ctrl[o];
        state.faders[f].cc = ctrl[o + 1];
        state.faders[f].minVal = ctrl[o + 2];
        state.faders[f].maxVal = ctrl[o + 3];
      }
      for (let e = 0; e < 5; e++) {
        const o = 16 + e * 3;
        state.encoders[e].channel = ctrl[o];
        state.encoders[e].cc = ctrl[o + 1];
        state.encoders[e].mode = ctrl[o + 2];
      }

      for (let start = 0; start < 64; start += 16) {
        const pal = await midi.requestSysEx(0x05, [start, 16]);
        const count = pal[1];
        for (let i = 0; i < count; i++) {
          state.palette[start + i] = [pal[2 + i * 3], pal[3 + i * 3], pal[4 + i * 3]];
        }
      }
      state.oledLine1 = `SYNCED ${state.fwVersion.toUpperCase()}`;
      state.oledLine2 = 'READY';
      showNotice('');
      showToast(`Synced live config from EMP16 (${state.fwVersion})`);
    } else {
      showNotice(`Connected to ${state.fwVersion}. Flash v0.6+ to enable full config readback from the device.`);
    }
    renderAll();
  } catch (err) {
    showNotice(`Connected to port, but EMP16 did not reply to PING: ${err.message}`, true);
  }
}

/* --------------------------------------------------------------------------
 * Push helpers (live updates to EMP16)
 * -------------------------------------------------------------------------- */

function pushPadConfig(bank, padIdx) {
  const pc = state.pads[bank][padIdx];
  midi.sendSysEx(0x20, [bank, padIdx, pc.channel, pc.number, pc.idleColor, pc.hitColor, pc.mode]);
}

function pushFaderConfig(idx) {
  const fc = state.faders[idx];
  midi.sendSysEx(0x21, [idx, fc.channel, fc.cc, fc.minVal, fc.maxVal]);
}

function pushEncoderConfig(idx) {
  const ec = state.encoders[idx];
  midi.sendSysEx(0x22, [idx, ec.channel, ec.cc, ec.mode]);
}

function pushDynamics() {
  const d = state.dynamics;
  midi.sendSysEx(0x23, [
    (d.threshold >> 7) & 0x7F,
    d.threshold & 0x7F,
    d.curve,
    d.scanMs,
    d.maskMs,
    d.fullLevel ? 1 : 0,
    (d.maxAdc >> 7) & 0x7F,
    d.maxAdc & 0x7F,
  ]);
}

function pushPaletteSlot(idx) {
  const [r, g, b] = state.palette[idx];
  midi.sendSysEx(0x10, [idx, r, g, b]);
}

function pushRgbLed(ledIdx, colorIdx) {
  state.extRgbState[ledIdx] = colorIdx;
  midi.sendSysEx(0x11, [ledIdx, colorIdx]);
}

function pushMonoLeds() {
  midi.sendSysEx(0x12, [state.monoLedMask & 0x7F, (state.monoLedMask >> 7) & 0x03]);
}

/* --------------------------------------------------------------------------
 * Incoming live MIDI feedback from physical EMP16
 * -------------------------------------------------------------------------- */

function handleLiveMidi(bytes) {
  if (bytes.length < 3) return;
  const status = bytes[0];
  const msg = status & 0xF0;
  const ch = status & 0x0F;
  const d1 = bytes[1];
  const d2 = bytes[2];

  if (msg === 0x90 || msg === 0x80) {
    const bankPads = state.pads[state.activeBank];
    const pIdx = bankPads.findIndex((p) => p.mode === 0 && p.channel === ch && p.number === d1);
    if (pIdx !== -1) {
      const tile = document.querySelector(`.pad-tile[data-pad="${pIdx}"]`);
      const isHit = msg === 0x90 && d2 > 0;
      state.padPressed[pIdx] = isHit;
      if (tile) tile.classList.toggle('hit', isHit);
      if (isHit) {
        setOledStatus(`PAD ${pIdx + 1} N${d1}`, `V:${d2} CH:${ch + 1}`);
        if (state.touchToSelect) {
          state.selected = { type: 'pad', index: pIdx };
          renderSelection();
          renderEditor();
        }
      } else {
        renderOled();
      }
    }
  } else if (msg === 0xB0) {
    // Faders
    const fIdx = state.faders.findIndex((f) => f.channel === ch && f.cc === d1);
    if (fIdx !== -1) {
      state.faders[fIdx].liveVal = d2;
      updateFaderVisual(fIdx);
      setOledStatus(`FADER ${fIdx + 1}`, `CC${d1} VAL:${d2}`);
      if (state.touchToSelect) {
        state.selected = { type: 'fader', index: fIdx };
        renderSelection();
        renderEditor();
      }
      return;
    }

    // Encoders
    const eIdx = state.encoders.findIndex((e) => e.channel === ch && e.cc === d1);
    if (eIdx !== -1) {
      const enc = state.encoders[eIdx];
      if (enc.mode === 0) enc.liveVal = d2;
      else if (enc.mode === 1) enc.liveVal = Math.max(0, Math.min(127, enc.liveVal + (d2 < 64 ? d2 : d2 - 128)));
      else enc.liveVal = Math.max(0, Math.min(127, enc.liveVal + (d2 - 64)));
      updateKnobVisual(eIdx);
      setOledStatus(KNOB_LABELS[eIdx], `CC${d1} VAL:${enc.liveVal}`);
      if (state.touchToSelect) {
        state.selected = { type: 'encoder', index: eIdx };
        renderSelection();
        renderEditor();
      }
      return;
    }

    // Physical matrix buttons (Ch 1 CC 100..122)
    if (ch === 0 && d1 >= 100 && d1 <= 122) {
      const btnIdx = d1 - 100;
      const el = document.querySelector(`.hw-btn[data-btn="${btnIdx}"]`);
      if (el) el.classList.toggle('pressed', d2 > 0);

      if (d2 > 0) {
        if (d1 === 100) { state.activeBank = 0; state.fullLevelLedOverride = false; setOledStatus('BANK A', 'NOTES 36-51'); renderAll(); }
        else if (d1 === 104) { state.activeBank = 1; state.fullLevelLedOverride = false; setOledStatus('BANK B', 'NOTES 52-67'); renderAll(); }
        else if (d1 === 108) { state.activeBank = 2; state.fullLevelLedOverride = false; setOledStatus('BANK C', 'NOTES 68-83'); renderAll(); }
        else if (d1 === 112) { state.activeBank = 3; state.fullLevelLedOverride = false; setOledStatus('BANK D', 'NOTES 84-99'); renderAll(); }
        else if (d1 === 120) {
          state.dynamics.fullLevel = !state.dynamics.fullLevel;
          state.fullLevelLedOverride = false;
          setOledStatus('FULL LEVEL', state.dynamics.fullLevel ? 'ON (127)' : 'OFF');
          renderTopToggles();
          renderHardwareButtons();
          renderDynamics();
        } else if (d1 === 109) {
          state.bleEnabled = !state.bleEnabled;
          setOledStatus('BLE MIDI', state.bleEnabled ? 'ON (31250)' : 'OFF');
          renderHardwareButtons();
        } else if (d1 === 101) {
          state.externalLeds = !state.externalLeds;
          if (!state.externalLeds) state.fullLevelLedOverride = false;
          setOledStatus('LED MODE', state.externalLeds ? 'EXTERNAL' : 'LOCAL');
          renderTopToggles();
          renderHardwareButtons();
          renderPads();
        }
      }
    }
  }
}

/* --------------------------------------------------------------------------
 * UI Rendering
 * -------------------------------------------------------------------------- */

function renderTopToggles() {
  $('tog-ext-led').classList.toggle('active', state.externalLeds);
  $('tog-touch-select').classList.toggle('active', state.touchToSelect);
  $('pad-hint').textContent = state.externalLeds
    ? `External LED paint mode: click any pad or RGB button to paint brush #${state.brushColor} \u2022 click mono buttons to toggle`
    : 'Click any pad, knob, or fader to edit \u2022 Shift+Click pad to preview hit LED';
}

function renderOled() {
  const bankCh = ['A', 'B', 'C', 'D'][state.activeBank] || 'A';
  $('oled-hdr').textContent = `EMP16 ${bankCh} ${state.bleEnabled ? 'BT' : '--'} ${state.dynamics.fullLevel ? 'FL' : '--'} ${state.externalLeds ? 'EXT' : 'LOC'}`;
  $('oled-l1').textContent = state.oledLine1;
  $('oled-l2').textContent = state.oledLine2;

  const mini = $('oled-mini-grid');
  if (mini.children.length !== 16) {
    mini.innerHTML = '';
    for (let row = 3; row >= 0; row--) {
      for (let col = 0; col < 4; col++) {
        const px = document.createElement('div');
        px.className = 'oled-px';
        px.dataset.miniPad = String(row * 4 + col);
        mini.appendChild(px);
      }
    }
  }
  for (const px of mini.children) {
    const idx = Number(px.dataset.miniPad);
    px.classList.toggle('lit', Boolean(state.padPressed[idx]));
  }
}

function renderHardwareButtons() {
  // Update mono buttons
  document.querySelectorAll('.hw-btn[data-mono]').forEach((btn) => {
    const bit = Number(btn.dataset.mono);
    let lit;
    if (state.externalLeds) {
      lit = Boolean(state.monoLedMask & (1 << bit));
    } else if (btn.dataset.bank !== undefined) {
      lit = Number(btn.dataset.bank) === state.activeBank;
    } else if (btn.dataset.action === 'menu') {
      lit = state.externalLeds;
    } else {
      lit = Boolean(state.monoLedMask & (1 << bit));
    }
    btn.classList.toggle('mono-on', lit);
  });

  // Update BLE wireless button
  const bleBtn = document.querySelector('.hw-btn[data-action="ble"]');
  if (bleBtn) bleBtn.classList.toggle('ble-on', state.bleEnabled);

  // Update RGB buttons (Full Level + 3 Seq/KnobBank + 5 Transport)
  document.querySelectorAll('.hw-btn[data-rgb]').forEach((btn) => {
    const rgbIdx = Number(btn.dataset.rgb);
    let colIdx;
    if (!state.externalLeds && !state.fullLevelLedOverride && btn.dataset.action === 'full-level') {
      colIdx = state.dynamics.fullLevel ? 1 : 0; // Red when Full Level active in local mode (matches firmware)
    } else {
      colIdx = state.extRgbState[rgbIdx] || 0;
    }
    const isLit = colIdx > 0;
    btn.classList.toggle('rgb-lit', isLit);
    if (isLit) {
      btn.style.setProperty('--btn-rgb', rgb6ToCss(state.palette[colIdx] || [0, 0, 0]));
    } else {
      btn.style.removeProperty('--btn-rgb');
    }
  });
}

function renderPads() {
  const grid = $('pad-grid');
  grid.innerHTML = '';
  const bankPads = state.pads[state.activeBank];

  // MPC physical layout: row 3 (PAD 13..16) on top, down to row 0 (PAD 1..4) on bottom
  for (let row = 3; row >= 0; row--) {
    for (let col = 0; col < 4; col++) {
      const pIdx = row * 4 + col;
      const pc = bankPads[pIdx];
      const rgbIdx = PAD_TO_RGB_IDX[pIdx];
      const colorSlot = state.externalLeds ? state.extRgbState[rgbIdx] : pc.idleColor;
      const cssColor = rgb6ToCss(state.palette[colorSlot] || [0, 0, 0]);

      const cell = document.createElement('div');
      cell.className = 'pad-cell';

      const tile = document.createElement('div');
      tile.className = 'pad-tile';
      tile.dataset.pad = String(pIdx);
      tile.style.setProperty('--pad-rgb', cssColor);
      if (state.selected.type === 'pad' && state.selected.index === pIdx) {
        tile.classList.add('selected');
      }
      if (state.padPressed[pIdx]) {
        tile.classList.add('hit');
      }

      const modeLabel = pc.mode === 0 ? noteName(pc.number) : `CC ${pc.number}`;
      const subLabel = pc.mode === 0
        ? `N${pc.number} \u2022 Ch${pc.channel + 1}`
        : `${pc.mode === 1 ? 'Mom' : 'Tog'} \u2022 Ch${pc.channel + 1}`;

      tile.innerHTML = `
        <div class="pad-top"><span class="mono">Ch${pc.channel + 1}</span><span class="mono">#${colorSlot}</span></div>
        <div class="pad-note">${modeLabel}</div>
        <div class="pad-sub">${subLabel}</div>
      `;

      tile.addEventListener('click', (ev) => {
        if (state.externalLeds) {
          pushRgbLed(rgbIdx, state.brushColor);
          renderPads();
          return;
        }
        if (ev.shiftKey && midi.isConnected()) {
          pushRgbLed(rgbIdx, pc.hitColor);
          tile.classList.add('hit');
          setTimeout(() => {
            pushRgbLed(rgbIdx, pc.idleColor);
            tile.classList.remove('hit');
          }, 220);
        }
        state.selected = { type: 'pad', index: pIdx };
        renderSelection();
        renderEditor();
      });

      const footer = document.createElement('div');
      footer.className = 'pad-footer';
      footer.innerHTML = `<span class="silk">PAD ${pIdx + 1}</span>${pIdx === 12 ? '<span class="silk silk-red">TAP</span>' : ''}`;

      cell.appendChild(tile);
      cell.appendChild(footer);
      grid.appendChild(cell);
    }
  }
}

function buildKnobElement(i) {
  const enc = state.encoders[i];
  const el = document.createElement('div');
  el.className = 'emp-knob';
  el.dataset.encoder = String(i);
  if (state.selected.type === 'encoder' && state.selected.index === i) {
    el.classList.add('selected');
  }
  const deg = Math.round(((enc.liveVal / 127) * 270) - 135);
  el.innerHTML = `
    <span class="emp-knob-lbl">${KNOB_LABELS[i]}</span>
    <div class="emp-knob-body">
      <div class="emp-knob-cap">
        <div class="emp-knob-pointer" style="transform:translateX(-50%) rotate(${deg}deg)"></div>
      </div>
    </div>
    <span class="emp-knob-meta mono">CC${enc.cc} &middot; ${enc.liveVal}</span>
  `;
  el.addEventListener('click', () => {
    state.selected = { type: 'encoder', index: i };
    renderSelection();
    renderEditor();
  });
  return el;
}

function renderKnobs() {
  const topRow = $('knob-top-row');
  topRow.innerHTML = '';
  for (let i = 0; i < 4; i++) {
    topRow.appendChild(buildKnobElement(i));
  }
  const navSlot = $('knob-nav-slot');
  navSlot.innerHTML = '';
  navSlot.appendChild(buildKnobElement(4));
}

function updateKnobVisual(idx) {
  const el = document.querySelector(`.emp-knob[data-encoder="${idx}"]`);
  if (!el) return;
  const enc = state.encoders[idx];
  const deg = Math.round(((enc.liveVal / 127) * 270) - 135);
  el.querySelector('.emp-knob-pointer').style.transform = `translateX(-50%) rotate(${deg}deg)`;
  el.querySelector('.emp-knob-meta').textContent = `CC${enc.cc} \u00B7 ${enc.liveVal}`;
}

function renderFaders() {
  const row = $('fader-row');
  row.innerHTML = '';
  state.faders.forEach((fad, i) => {
    const el = document.createElement('div');
    el.className = 'emp-fader';
    el.dataset.fader = String(i);
    if (state.selected.type === 'fader' && state.selected.index === i) {
      el.classList.add('selected');
    }
    const pct = Math.round((fad.liveVal / 127) * 100);
    // Cap travels inside 10%..90% so it never leaves the recessed slot
    const capBottom = 10 + (fad.liveVal / 127) * 80;
    el.innerHTML = `
      <span class="silk">F${i + 1}</span>
      <div class="emp-fader-slot-wrap">
        <div class="emp-fader-ticks"></div>
        <div class="emp-fader-slot">
          <div class="emp-fader-fill" style="height:${pct}%"></div>
        </div>
        <div class="emp-fader-cap" style="bottom:${capBottom}%"></div>
      </div>
      <span class="emp-fader-meta mono">CC${fad.cc} &middot; ${fad.liveVal}</span>
    `;
    el.addEventListener('click', () => {
      state.selected = { type: 'fader', index: i };
      renderSelection();
      renderEditor();
    });
    row.appendChild(el);
  });
}

function updateFaderVisual(idx) {
  const el = document.querySelector(`.emp-fader[data-fader="${idx}"]`);
  if (!el) return;
  const fad = state.faders[idx];
  const pct = Math.round((fad.liveVal / 127) * 100);
  const capBottom = 10 + (fad.liveVal / 127) * 80;
  el.querySelector('.emp-fader-fill').style.height = `${pct}%`;
  el.querySelector('.emp-fader-cap').style.bottom = `${capBottom}%`;
  el.querySelector('.emp-fader-meta').textContent = `CC${fad.cc} \u00B7 ${fad.liveVal}`;
}

function renderSelection() {
  document.querySelectorAll('.pad-tile, .emp-knob, .emp-fader').forEach((el) => el.classList.remove('selected'));
  if (state.selected.type === 'pad') {
    document.querySelector(`.pad-tile[data-pad="${state.selected.index}"]`)?.classList.add('selected');
  } else if (state.selected.type === 'fader') {
    document.querySelector(`.emp-fader[data-fader="${state.selected.index}"]`)?.classList.add('selected');
  } else if (state.selected.type === 'encoder') {
    document.querySelector(`.emp-knob[data-encoder="${state.selected.index}"]`)?.classList.add('selected');
  }
}

function buildMiniSwatchPicker(selectedSlot, onPick) {
  const wrap = document.createElement('div');
  wrap.className = 'swatch-picker';
  for (let i = 0; i < 16; i++) {
    const sw = document.createElement('div');
    sw.className = `swatch${i === selectedSlot ? ' active' : ''}`;
    sw.style.background = i === 0 ? '#11151c' : rgb6ToCss(state.palette[i]);
    sw.title = `Slot #${i}`;
    sw.addEventListener('click', () => onPick(i));
    wrap.appendChild(sw);
  }
  return wrap;
}

function renderEditor() {
  const container = $('editor-content');
  container.innerHTML = '';
  const stack = document.createElement('div');
  stack.className = 'form-stack';

  if (state.selected.type === 'pad') {
    const pIdx = state.selected.index;
    const bank = state.activeBank;
    const pc = state.pads[bank][pIdx];
    const bankLetter = ['A', 'B', 'C', 'D'][bank];

    stack.innerHTML = `
      <h3 class="editor-title">Pad ${pIdx + 1} (Bank ${bankLetter})</h3>
      <div class="field-row">
        <div class="field">
          <label>MIDI Channel (1-16)</label>
          <input type="number" id="ed-ch" min="1" max="16" value="${pc.channel + 1}" />
        </div>
        <div class="field">
          <label>Mode</label>
          <select id="ed-mode">
            <option value="0" ${pc.mode === 0 ? 'selected' : ''}>Note</option>
            <option value="1" ${pc.mode === 1 ? 'selected' : ''}>Momentary CC</option>
            <option value="2" ${pc.mode === 2 ? 'selected' : ''}>Toggle CC</option>
          </select>
        </div>
      </div>
      <div class="field">
        <label>${pc.mode === 0 ? 'MIDI Note' : 'MIDI CC'} <span id="ed-num-lbl" class="mono">${pc.number} (${noteName(pc.number)})</span></label>
        <input type="range" id="ed-num" min="0" max="127" value="${pc.number}" />
      </div>
      <div class="field">
        <label>Idle Color <span class="mono">#${pc.idleColor}</span></label>
        <div id="ed-idle-swatches"></div>
      </div>
      <div class="field">
        <label>Hit Color <span class="mono">#${pc.hitColor}</span></label>
        <div id="ed-hit-swatches"></div>
      </div>
    `;
    container.appendChild(stack);

    $('ed-ch').addEventListener('change', (e) => {
      pc.channel = Math.max(0, Math.min(15, Number(e.target.value) - 1));
      pushPadConfig(bank, pIdx);
      renderPads();
    });
    $('ed-mode').addEventListener('change', (e) => {
      pc.mode = Number(e.target.value);
      pushPadConfig(bank, pIdx);
      renderPads();
      renderEditor();
    });
    $('ed-num').addEventListener('input', (e) => {
      pc.number = Number(e.target.value);
      $('ed-num-lbl').textContent = `${pc.number} (${noteName(pc.number)})`;
      pushPadConfig(bank, pIdx);
      renderPads();
    });
    $('ed-idle-swatches').appendChild(buildMiniSwatchPicker(pc.idleColor, (slot) => {
      pc.idleColor = slot;
      pushPadConfig(bank, pIdx);
      renderPads();
      renderEditor();
    }));
    $('ed-hit-swatches').appendChild(buildMiniSwatchPicker(pc.hitColor, (slot) => {
      pc.hitColor = slot;
      pushPadConfig(bank, pIdx);
      renderEditor();
    }));
  } else if (state.selected.type === 'fader') {
    const fIdx = state.selected.index;
    const fc = state.faders[fIdx];
    stack.innerHTML = `
      <h3 class="editor-title">Fader ${fIdx + 1} (F${fIdx + 1})</h3>
      <div class="field-row">
        <div class="field">
          <label>MIDI Channel (1-16)</label>
          <input type="number" id="ed-f-ch" min="1" max="16" value="${fc.channel + 1}" />
        </div>
        <div class="field">
          <label>CC Number (0-127)</label>
          <input type="number" id="ed-f-cc" min="0" max="127" value="${fc.cc}" />
        </div>
      </div>
      <div class="field-row">
        <div class="field">
          <label>Min Value</label>
          <input type="number" id="ed-f-min" min="0" max="127" value="${fc.minVal}" />
        </div>
        <div class="field">
          <label>Max Value</label>
          <input type="number" id="ed-f-max" min="0" max="127" value="${fc.maxVal}" />
        </div>
      </div>
    `;
    container.appendChild(stack);
    const onChange = () => {
      fc.channel = Math.max(0, Math.min(15, Number($('ed-f-ch').value) - 1));
      fc.cc = Math.max(0, Math.min(127, Number($('ed-f-cc').value)));
      fc.minVal = Math.max(0, Math.min(127, Number($('ed-f-min').value)));
      fc.maxVal = Math.max(0, Math.min(127, Number($('ed-f-max').value)));
      pushFaderConfig(fIdx);
      renderFaders();
    };
    ['ed-f-ch', 'ed-f-cc', 'ed-f-min', 'ed-f-max'].forEach((id) => $(id).addEventListener('change', onChange));
  } else if (state.selected.type === 'encoder') {
    const eIdx = state.selected.index;
    const ec = state.encoders[eIdx];
    stack.innerHTML = `
      <h3 class="editor-title">${KNOB_FULL_NAMES[eIdx]}</h3>
      <div class="field-row">
        <div class="field">
          <label>MIDI Channel (1-16)</label>
          <input type="number" id="ed-e-ch" min="1" max="16" value="${ec.channel + 1}" />
        </div>
        <div class="field">
          <label>CC Number (0-127)</label>
          <input type="number" id="ed-e-cc" min="0" max="127" value="${ec.cc}" />
        </div>
      </div>
      <div class="field">
        <label>Encoder Mode</label>
        <select id="ed-e-mode">
          <option value="0" ${ec.mode === 0 ? 'selected' : ''}>Absolute (0-127)</option>
          <option value="1" ${ec.mode === 1 ? 'selected' : ''}>Relative (2's Comp: 1 / 127)</option>
          <option value="2" ${ec.mode === 2 ? 'selected' : ''}>Relative (Bin Offset: 65 / 63)</option>
        </select>
      </div>
    `;
    container.appendChild(stack);
    const onChange = () => {
      ec.channel = Math.max(0, Math.min(15, Number($('ed-e-ch').value) - 1));
      ec.cc = Math.max(0, Math.min(127, Number($('ed-e-cc').value)));
      ec.mode = Number($('ed-e-mode').value);
      pushEncoderConfig(eIdx);
      renderKnobs();
    };
    ['ed-e-ch', 'ed-e-cc', 'ed-e-mode'].forEach((id) => $(id).addEventListener('change', onChange));
  }
}

function renderDynamics() {
  const d = state.dynamics;
  $('dyn-curve').value = String(d.curve);
  const flBtn = $('dyn-full-level');
  flBtn.textContent = d.fullLevel ? 'ON (127)' : 'Off';
  flBtn.classList.toggle('primary', d.fullLevel);
  $('dyn-thresh').value = String(d.threshold);
  $('dyn-thresh-val').textContent = String(d.threshold);
  $('dyn-max').value = String(d.maxAdc);
  $('dyn-max-val').textContent = String(d.maxAdc);
  $('dyn-scan').value = String(d.scanMs);
  $('dyn-scan-val').textContent = String(d.scanMs);
  $('dyn-mask').value = String(d.maskMs);
  $('dyn-mask-val').textContent = String(d.maskMs);
  drawCurveCanvas();
}

function drawCurveCanvas() {
  const c = $('curve-canvas');
  const ctx = c.getContext('2d');
  const w = c.width, h = c.height;
  ctx.clearRect(0, 0, w, h);

  ctx.strokeStyle = '#252c3b';
  ctx.lineWidth = 1;
  for (let i = 1; i < 4; i++) {
    ctx.beginPath();
    ctx.moveTo(0, (h * i) / 4);
    ctx.lineTo(w, (h * i) / 4);
    ctx.moveTo((w * i) / 4, 0);
    ctx.lineTo((w * i) / 4, h);
    ctx.stroke();
  }

  ctx.strokeStyle = '#3b82f6';
  ctx.lineWidth = 2.5;
  ctx.beginPath();
  const curve = state.dynamics.curve;
  for (let px = 0; px <= w; px++) {
    const x = px / w;
    let y = x;
    if (curve === 1) y = 1 - (1 - x) * (1 - x);
    else if (curve === 2) y = x * x;
    else if (curve === 3) y = 1;
    const py = h - 8 - y * (h - 16);
    if (px === 0) ctx.moveTo(px, py);
    else ctx.lineTo(px, py);
  }
  ctx.stroke();
}

function renderPalette() {
  const grid = $('palette-grid');
  grid.innerHTML = '';
  for (let i = 0; i < 64; i++) {
    const sw = document.createElement('div');
    sw.className = `swatch${i === state.brushColor ? ' active' : ''}`;
    sw.style.background = i === 0 ? '#11151c' : rgb6ToCss(state.palette[i]);
    sw.title = `Slot #${i} (${state.palette[i].join(',')})`;
    sw.addEventListener('click', () => {
      state.brushColor = i;
      renderPalette();
      renderTopToggles();
    });
    grid.appendChild(sw);
  }
  const rgb = state.palette[state.brushColor];
  $('brush-swatch').style.background = state.brushColor === 0 ? '#11151c' : rgb6ToCss(rgb);
  $('brush-label').textContent = `#${state.brushColor} (${rgb.join(', ')})`;
  $('palette-picker').value = rgb6ToHex(rgb);
}

function renderAll() {
  renderTopToggles();
  renderOled();
  renderHardwareButtons();
  renderPads();
  renderKnobs();
  renderFaders();
  renderEditor();
  renderDynamics();
  renderPalette();
}

/* --------------------------------------------------------------------------
 * Event Wiring
 * -------------------------------------------------------------------------- */

function populatePorts(ports) {
  const prev = portSelect.value;
  portSelect.innerHTML = '';
  if (ports.length === 0) {
    portSelect.innerHTML = '<option value="">No MIDI devices found</option>';
    setConnectedUI(false);
    return;
  }
  for (const p of ports) {
    const opt = document.createElement('option');
    opt.value = p.id;
    opt.textContent = p.name;
    portSelect.appendChild(opt);
  }

  const preferred =
    ports.find((p) => p.id === prev) ||
    ports.find((p) => p.name.toLowerCase().includes('emp16')) ||
    ports.find((p) => p.name.toLowerCase().includes('bluetooth')) ||
    ports[0];

  portSelect.value = preferred.id;
  midi.selectPort(preferred.id);
  setConnectedUI(midi.isConnected());
}

function setConnectedUI(ok) {
  connDot.classList.toggle('connected', ok);
  ['btn-sync', 'btn-save', 'btn-reset', 'btn-dfu'].forEach((id) => {
    $(id).disabled = !ok;
  });
  if (!ok) {
    fwBadge.textContent = 'Disconnected';
    fwBadge.classList.remove('ok');
  }
}

async function saveToFlash() {
  if (!midi.isConnected()) return;
  try {
    const ack = await midi.requestSysEx(0x30);
    setOledStatus('CONFIG SAVED', ack[0] === 0 ? 'FLASH OK' : 'FLASH ERR');
    showToast(ack[0] === 0 ? 'Saved configuration to EMP16 Flash!' : 'Flash save failed');
  } catch (err) {
    showToast(err.message);
  }
}

$('btn-connect').addEventListener('click', async () => {
  try {
    const ports = await midi.init();
    populatePorts(ports);
    if (midi.isConnected()) {
      await syncFromDevice();
    } else {
      showNotice('MIDI access granted, but no bidirectional MIDI ports were found. Connect the EMP16 over USB or Bluetooth.');
    }
  } catch (err) {
    showNotice(err.message, true);
  }
});

portSelect.addEventListener('change', async () => {
  midi.selectPort(portSelect.value);
  setConnectedUI(midi.isConnected());
  if (midi.isConnected()) {
    await syncFromDevice();
  }
});

$('btn-sync').addEventListener('click', () => syncFromDevice());
$('btn-save').addEventListener('click', () => saveToFlash());

$('btn-reset').addEventListener('click', async () => {
  if (!confirm('Reset EMP16 configuration in RAM to factory defaults?')) return;
  await midi.requestSysEx(0x31);
  await syncFromDevice();
  showToast('Restored factory defaults');
});

$('btn-dfu').addEventListener('click', () => {
  if (!confirm('Reboot EMP16 into USB DFU Bootloader mode?')) return;
  midi.sendSysEx(0x7F);
  setOledStatus('USB DFU MODE', 'READY TO FLASH');
  showToast('Sent Reboot-to-DFU command');
  setConnectedUI(false);
});

$('btn-export').addEventListener('click', () => {
  const blob = new Blob([JSON.stringify(state, null, 2)], { type: 'application/json' });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = 'emp16-preset.json';
  a.click();
  URL.revokeObjectURL(url);
});

$('file-import').addEventListener('change', async (ev) => {
  const file = ev.target.files[0];
  if (!file) return;
  try {
    const loaded = JSON.parse(await file.text());
    state = { ...buildDefaultState(), ...loaded };
    renderAll();
    if (midi.isConnected()) {
      for (let i = 0; i < 64; i++) pushPaletteSlot(i);
      for (let b = 0; b < 4; b++) {
        for (let p = 0; p < 16; p++) pushPadConfig(b, p);
      }
      for (let f = 0; f < 4; f++) pushFaderConfig(f);
      for (let e = 0; e < 5; e++) pushEncoderConfig(e);
      pushDynamics();
      midi.sendSysEx(0x13, [state.externalLeds ? 1 : 0]);
      midi.sendSysEx(0x14, [state.bleEnabled ? 1 : 0]);
      midi.sendSysEx(0x06, [state.activeBank]);
      showToast('Imported preset and pushed to EMP16 (click Save Flash to persist)');
    } else {
      showToast('Imported preset locally');
    }
  } catch (err) {
    showNotice(`Invalid JSON preset: ${err.message}`, true);
  }
  ev.target.value = '';
});

/* Utility bar toggles */
$('tog-ext-led').addEventListener('click', () => {
  state.externalLeds = !state.externalLeds;
  if (!state.externalLeds) state.fullLevelLedOverride = false;
  midi.sendSysEx(0x13, [state.externalLeds ? 1 : 0]);
  setOledStatus('LED MODE', state.externalLeds ? 'EXTERNAL' : 'LOCAL');
  renderTopToggles();
  renderHardwareButtons();
  renderPads();
});

$('tog-touch-select').addEventListener('click', () => {
  state.touchToSelect = !state.touchToSelect;
  renderTopToggles();
});

/* Physical chassis buttons wiring */
document.querySelectorAll('.hw-btn').forEach((btn) => {
  btn.addEventListener('click', (ev) => {
    const action = btn.dataset.action;
    const bank = btn.dataset.bank;
    const monoBit = btn.dataset.mono;
    const rgbIdx = btn.dataset.rgb;

    // MENU always toggles External LED mode both ways (matching physical MENU button).
    // Shift+Click in External mode still lets you toggle Menu's mono LED bit 0.
    if (action === 'menu' && !(state.externalLeds && ev.shiftKey)) {
      state.externalLeds = !state.externalLeds;
      if (!state.externalLeds) state.fullLevelLedOverride = false;
      midi.sendSysEx(0x13, [state.externalLeds ? 1 : 0]);
      setOledStatus('LED MODE', state.externalLeds ? 'EXTERNAL' : 'LOCAL');
      renderTopToggles();
      renderHardwareButtons();
      renderPads();
      return;
    }

    // External LED paint mode: direct LED control on every lit button
    if (state.externalLeds) {
      if (rgbIdx !== undefined) {
        const idx = Number(rgbIdx);
        const cur = state.extRgbState[idx] || 0;
        pushRgbLed(idx, cur === state.brushColor ? 0 : state.brushColor);
        if (idx === 24) state.fullLevelLedOverride = true;
        renderHardwareButtons();
        return;
      }
      if (monoBit !== undefined) {
        const bit = Number(monoBit);
        state.monoLedMask ^= (1 << bit);
        pushMonoLeds();
        renderHardwareButtons();
        return;
      }
    }

    // Normal mode: hardware-authentic actions
    if (bank !== undefined) {
      state.activeBank = Number(bank);
      state.fullLevelLedOverride = false;
      midi.sendSysEx(0x06, [state.activeBank]);
      const ranges = ['36-51', '52-67', '68-83', '84-99'];
      setOledStatus(`BANK ${['A', 'B', 'C', 'D'][state.activeBank]}`, `NOTES ${ranges[state.activeBank]}`);
      renderAll();
      return;
    }

    if (action === 'full-level') {
      // In LED & Palette tab (or Shift+Click), paint the Full Level RGB LED just like the other RGB buttons
      if (state.activeTab === 'palette' || ev.shiftKey) {
        const cur = state.fullLevelLedOverride
          ? (state.extRgbState[24] || 0)
          : (state.dynamics.fullLevel ? 1 : 0);
        const next = cur === state.brushColor ? 0 : state.brushColor;
        state.fullLevelLedOverride = true;
        pushRgbLed(24, next);
        renderHardwareButtons();
        return;
      }
      state.dynamics.fullLevel = !state.dynamics.fullLevel;
      state.fullLevelLedOverride = false;
      pushDynamics();
      setOledStatus('FULL LEVEL', state.dynamics.fullLevel ? 'ON (127)' : 'OFF');
      renderHardwareButtons();
      renderDynamics();
      return;
    }

    if (action === 'ble') {
      state.bleEnabled = !state.bleEnabled;
      midi.sendSysEx(0x14, [state.bleEnabled ? 1 : 0]);
      setOledStatus('BLE MIDI', state.bleEnabled ? 'ON (31250)' : 'OFF');
      renderHardwareButtons();
      return;
    }

    if (action === 'ok') {
      saveToFlash();
      return;
    }

    // Other RGB buttons (transport, knob bank, step, play/stop) toggle paint live
    if (rgbIdx !== undefined) {
      const idx = Number(rgbIdx);
      const cur = state.extRgbState[idx] || 0;
      pushRgbLed(idx, cur === state.brushColor ? 0 : state.brushColor);
      renderHardwareButtons();
      return;
    }

    // Other mono buttons (16 Level, Shift, Note Repeat) toggle their LED live
    if (monoBit !== undefined) {
      const bit = Number(monoBit);
      state.monoLedMask ^= (1 << bit);
      pushMonoLeds();
      renderHardwareButtons();
    }
  });
});

/* Dynamics controls */
$('dyn-full-level').addEventListener('click', () => {
  state.dynamics.fullLevel = !state.dynamics.fullLevel;
  state.fullLevelLedOverride = false;
  pushDynamics();
  setOledStatus('FULL LEVEL', state.dynamics.fullLevel ? 'ON (127)' : 'OFF');
  renderDynamics();
  renderHardwareButtons();
});

const onDynInput = () => {
  state.dynamics.curve = Number($('dyn-curve').value);
  state.dynamics.threshold = Number($('dyn-thresh').value);
  state.dynamics.maxAdc = Number($('dyn-max').value);
  state.dynamics.scanMs = Number($('dyn-scan').value);
  state.dynamics.maskMs = Number($('dyn-mask').value);
  renderDynamics();
  pushDynamics();
};
['dyn-curve', 'dyn-thresh', 'dyn-max', 'dyn-scan', 'dyn-mask'].forEach((id) => {
  $(id).addEventListener('input', onDynInput);
});

/* Palette studio */
$('palette-picker').addEventListener('input', (e) => {
  state.palette[state.brushColor] = hexToRgb6(e.target.value);
  pushPaletteSlot(state.brushColor);
  renderPalette();
  renderPads();
  renderHardwareButtons();
});

$('btn-led-rainbow').addEventListener('click', () => {
  if (!state.externalLeds) {
    state.externalLeds = true;
    midi.sendSysEx(0x13, [1]);
  }
  const payload = [8];
  for (let i = 0; i < 16; i++) {
    const col = 8 + Math.floor((i * 55) / 16);
    state.extRgbState[8 + i] = col;
    payload.push(col);
  }
  midi.sendSysEx(0x11, payload);
  renderTopToggles();
  renderOled();
  renderHardwareButtons();
  renderPads();
});

$('btn-led-clear').addEventListener('click', () => {
  state.extRgbState.fill(0);
  state.fullLevelLedOverride = false;
  state.monoLedMask = 0;
  midi.sendRaw([0xB0, 0x00, 0x00]);
  renderPads();
  renderHardwareButtons();
});

/* Tabs */
document.querySelectorAll('.tab').forEach((tab) => {
  tab.addEventListener('click', () => {
    state.activeTab = tab.dataset.tab;
    document.querySelectorAll('.tab').forEach((t) => t.classList.remove('active'));
    document.querySelectorAll('.tab-pane').forEach((p) => p.classList.remove('active'));
    tab.classList.add('active');
    $(`tab-${tab.dataset.tab}`).classList.add('active');
    if (tab.dataset.tab === 'dynamics') drawCurveCanvas();
  });
});

$('btn-clear-log').addEventListener('click', () => {
  logEl.innerHTML = '';
});

midi.onLog = appendLog;
midi.onMessage = handleLiveMidi;
midi.onPortsChanged = populatePorts;

/* Startup check */
const env = Emp16MidiClient.checkEnvironment();
if (!env.ok) {
  showNotice(env.reason, true);
}
renderAll();
