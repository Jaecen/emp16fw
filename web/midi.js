/* Web MIDI API client for EMP16 OpenFW (Firefox, Chrome, Edge — USB & BLE MIDI) */

export const SYSEX_HEADER = [0xF0, 0x7D, 0x45, 0x4D, 0x50, 0x16];

export class Emp16MidiClient {
  constructor() {
    this.access = null;
    this.input = null;
    this.output = null;
    this.onMessage = null;
    this.onLog = null;
    this.onPortsChanged = null;
    this._waiters = [];
  }

  static checkEnvironment() {
    if (!window.isSecureContext) {
      return {
        ok: false,
        reason:
          'Web MIDI requires a secure context (http://localhost or https://). Serve this folder with "python3 -m http.server 8000 -d web" and open http://localhost:8000.',
      };
    }
    if (typeof navigator.requestMIDIAccess !== 'function') {
      return {
        ok: false,
        reason: 'This browser does not expose navigator.requestMIDIAccess(). Use Firefox, Chrome, or Edge.',
      };
    }
    return { ok: true };
  }

  async init() {
    const env = Emp16MidiClient.checkEnvironment();
    if (!env.ok) {
      throw new Error(env.reason);
    }
    try {
      this.access = await navigator.requestMIDIAccess({ sysex: true });
    } catch (err) {
      const isFirefox = navigator.userAgent.toLowerCase().includes('firefox');
      const hint = isFirefox
        ? ' In Firefox, approve the Site Permission Add-on prompt for localhost to grant Web MIDI + SysEx access.'
        : '';
      throw new Error(`MIDI permission denied (${err.message}).${hint}`);
    }

    this.access.onstatechange = () => {
      if (this.onPortsChanged) {
        this.onPortsChanged(this.listPorts());
      }
    };
    return this.listPorts();
  }

  listPorts() {
    if (!this.access) return [];
    const inputs = Array.from(this.access.inputs.values());
    const outputs = Array.from(this.access.outputs.values());
    const ports = [];

    for (const out of outputs) {
      const matchIn = inputs.find((inp) => inp.name === out.name) || null;
      ports.push({
        id: out.id,
        name: out.name || out.id,
        output: out,
        input: matchIn,
      });
    }
    return ports;
  }

  selectPort(portId) {
    if (this.input) {
      this.input.onmidimessage = null;
    }
    const ports = this.listPorts();
    const chosen = ports.find((p) => p.id === portId) || null;
    this.output = chosen ? chosen.output : null;
    this.input = chosen ? chosen.input : null;

    if (this.input) {
      this.input.onmidimessage = (ev) => this._handleIncoming(ev.data);
    }
    return chosen;
  }

  isConnected() {
    return Boolean(this.output && this.input);
  }

  sendRaw(bytes) {
    if (!this.output) return;
    const arr = Array.from(bytes);
    this.output.send(arr);
    if (this.onLog) {
      this.onLog('tx', arr);
    }
  }

  sendSysEx(cmd, payload = []) {
    const msg = [...SYSEX_HEADER, cmd & 0x7F, ...payload.map((b) => b & 0x7F), 0xF7];
    this.sendRaw(msg);
  }

  requestSysEx(cmd, payload = [], timeoutMs = 600) {
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this._waiters = this._waiters.filter((w) => w !== waiter);
        reject(new Error(`Timeout waiting for SysEx reply to cmd 0x${cmd.toString(16)}`));
      }, timeoutMs);

      const waiter = { cmd, resolve, timer };
      this._waiters.push(waiter);
      this.sendSysEx(cmd, payload);
    });
  }

  _handleIncoming(data) {
    const bytes = Array.from(data);
    if (this.onLog) {
      this.onLog('rx', bytes);
    }

    // Check EMP16 SysEx reply
    if (
      bytes.length >= 8 &&
      bytes[0] === 0xF0 &&
      bytes[1] === 0x7D &&
      bytes[2] === 0x45 &&
      bytes[3] === 0x4D &&
      bytes[4] === 0x50 &&
      bytes[5] === 0x16 &&
      bytes[bytes.length - 1] === 0xF7
    ) {
      const cmd = bytes[6];
      const payload = bytes.slice(7, -1);
      const idx = this._waiters.findIndex((w) => w.cmd === cmd);
      if (idx !== -1) {
        const w = this._waiters.splice(idx, 1)[0];
        clearTimeout(w.timer);
        w.resolve(payload);
        return;
      }
    }

    if (this.onMessage) {
      this.onMessage(bytes);
    }
  }
}
