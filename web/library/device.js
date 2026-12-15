// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 M-Vave-OP1 contributors
// M-Vave-OP1's library, the part that talks to an FM-1 over USB-MIDI (Web MIDI, SysEx: web/EDITOR_PROTOCOL.md, "Whole
// .FM1 files"): the files MENU > USB DISK shows read as they are (FM1_GET, 80) and a file's project, extras and scenes
// written back into a slot (FM1_PUT, 81). The page (index.html) and the test (device_test.mjs, against a stand-in
// device) share it. A browser without Web MIDI (Safari, every browser on iOS) has none of this: there the files come
// from the drive (USB DISK) through the file picker.
import { parseFM1, crc32, SLOT_NAMES } from "../bounce/bounce.js";

export const FM1_GET = 80, FM1_PUT = 81, INFO = 1;
export const FILE_NAMES = ["CURRENT.FM1", "PROJ_A.FM1", "PROJ_B.FM1", "PROJ_C.FM1", "PROJ_D.FM1"];
const PIECE = 256, HEAD = 64, ENT = 16, PAYLOAD = 256;
const PARTS = ["PROJ", "XTRA", "SCNS"];

// an error with a code and its values, for the page's words (as bounce.js)
const fail = (code, message, args = []) => Object.assign(new Error(message), { code, args });
// what the device said no with (rc): 1 arguments, 2 the bytes, 3 playing, 4 flash, 5 stale
const RC = { 1: "devargs", 2: "devcheck", 3: "devplaying", 4: "devflash", 5: "devstale" };
const refuse = (rc) => fail(RC[rc] || "devrc", `The FM-1 refused (${rc}).`, [rc]);

export const u32 = (n) => Array.from({ length: 5 }, (_, i) => (n >>> (i * 7)) & (i === 4 ? 15 : 127));
export const r32 = (a, o = 0) => (a[o] | a[o + 1] << 7 | a[o + 2] << 14 | a[o + 3] << 21 | a[o + 4] << 28) >>> 0;
export function pack7(bytes) {
  const a = [];
  for (let off = 0; off < bytes.length; off += 7) {
    const c = bytes.subarray(off, off + 7);
    a.push(c.reduce((m, b, i) => m | (b >>> 7) << i, 0), ...Array.from(c, (b) => b & 127));
  }
  return a;
}
export function unpack7(a, size) {
  const out = new Uint8Array(size);
  let i = 0, j = 0;
  while (j < size) {
    const n = Math.min(7, size - j), mask = a[i++];
    if (mask == null || mask >>> n) throw fail("devreply", "The FM-1's answer cannot be read.");
    for (let k = 0; k < n; k++) {
      if (a[i] == null || a[i] > 127) throw fail("devreply", "The FM-1's answer cannot be read.");
      out[j++] = a[i++] | (mask >>> k & 1) << 7;
    }
  }
  return out;
}

// Web MIDI may be there and SysEx still refused (the user's answer, or a page not served over https)
export const midiSupported = (nav = globalThis.navigator) => !!(nav && nav.requestMIDIAccess);
const isFm1 = (p) => /felucca|jan3000|m-?vave|fm-?1/i.test(p.name || "") && p.state !== "disconnected";
// the FM-1's two ports, asked for (the browser's prompt), opened: a Device. Throws nomidi / denied / nodevice
export async function connect(nav = globalThis.navigator) {
  if (!midiSupported(nav)) throw fail("nomidi", "This browser has no Web MIDI.");
  let access;
  try { access = await nav.requestMIDIAccess({ sysex: true }); } catch { throw fail("denied", "MIDI was not allowed."); }
  const input = [...access.inputs.values()].find(isFm1), output = [...access.outputs.values()].find(isFm1);
  if (!input || !output) throw fail("nodevice", "No FM-1 found.");
  if (input.open) await input.open().catch(() => {});
  if (output.open) await output.open().catch(() => {});
  const dev = new Device(input, output);
  access.onstatechange = () => { if (input.state === "disconnected" || output.state === "disconnected") dev.close(); };
  return dev;
}

// a storage object's payload out of a file's entry (the flash as it is: the commit record at 0, the payload from 256;
// the record: magic, type u16, copy u16, seq, len, crc). null: no such entry, or its record does not hold
function payloadOf(fm1, tag) {
  const e = fm1.entries.find((x) => x.tag === tag);
  if (!e || e.len < PAYLOAD) return null;
  const dv = new DataView(e.data.buffer, e.data.byteOffset, e.data.byteLength);
  const len = dv.getUint32(12, true), crc = dv.getUint32(16, true);
  if (PAYLOAD + len > e.len) return null;
  const bytes = e.data.subarray(PAYLOAD, PAYLOAD + len);
  return crc32(bytes) === crc ? { bytes, crc } : null;
}
// what FM1_PUT sends of a .FM1 file: its project, and its extras and scenes if they are this project's (they name it
// by the CRC of its payload, at byte 8 of theirs); else none (size 0: the slot's are not this project's any more)
export function partsOf(bytes) {
  const fm1 = parseFM1(bytes), proj = payloadOf(fm1, "PROJ");
  if (!proj) throw fail("noproj", "The file holds no project.");
  const own = (tag) => {
    const p = payloadOf(fm1, tag);
    return p && p.bytes.length >= 12 && new DataView(p.bytes.buffer, p.bytes.byteOffset).getUint32(8, true) === proj.crc ? p
                                                                                                                         : { bytes: new Uint8Array(0), crc: 0 };
  };
  return { name: fm1.name, parts: [proj, own("XTRA"), own("SCNS")] };
}

export class Device {
  constructor(input, output) {
    this.input = input; this.output = output; this.pending = null; this.closed = false; this.busy = false;
    this.onclose = null;
    input.onmidimessage = (e) => {
      const d = e.data, p = this.pending;
      if (d.length < 6 || d[0] !== 240 || d[1] !== 125 || d[2] !== 70 || d[3] !== 76 || d[d.length - 1] !== 247) return;
      if (p && p.cmd === d[4]) { this.pending = null; clearTimeout(p.timer); p.resolve(Array.from(d.slice(5, -1))); }
    };
  }
  close() {
    if (this.closed) return;
    this.closed = true;
    this.input.onmidimessage = null;
    if (this.pending) { const p = this.pending; this.pending = null; clearTimeout(p.timer); p.reject(fail("devgone", "The FM-1 is gone.")); }
    if (this.onclose) this.onclose();
  }
  // one request, its reply's bytes after the command. One at a time (the device answers in order)
  request(cmd, args = [], timeout = 2000) {
    if (this.closed) return Promise.reject(fail("devgone", "The FM-1 is gone."));
    if (this.pending) return Promise.reject(fail("devbusy", "The FM-1 is busy."));
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => { this.pending = null; reject(fail("devsilent", "The FM-1 does not answer.")); }, timeout);
      this.pending = { cmd, timer, resolve, reject };
      try { this.output.send([240, 125, 70, 76, cmd, ...args, 247]); }
      catch { clearTimeout(timer); this.pending = null; reject(fail("devgone", "The FM-1 is gone.")); }
    });
  }
  // a transfer at a time: fn runs alone (the page's buttons may be pressed twice)
  async alone(fn) {
    if (this.busy) throw fail("devbusy", "The FM-1 is busy.");
    this.busy = true;
    try { return await fn(); } finally { this.busy = false; }
  }
  // {version, get, put}: the firmware's name and whether it has FM1_GET / FM1_PUT (INFO's last block, 59 01 caps)
  async info() {
    const a = await this.request(INFO, [], 1500), z = a.indexOf(0);
    const caps = a.length >= 3 && a[a.length - 3] === 0x59 && a[a.length - 2] === 1 ? a[a.length - 1] : 0;
    return { version: String.fromCharCode(...a.slice(0, z < 0 ? 0 : z)), get: !!(caps & 1), put: !!(caps & 2) };
  }
  async piece(file, at, count) {
    const a = await this.request(FM1_GET, [1, file, ...u32(at), count & 127, count >>> 7], 2000);
    if (a[2]) throw refuse(a[2]);
    if (a[0] !== 1 || a[1] !== file || r32(a, 3) !== at || (a[8] | a[9] << 7) !== count) throw fail("devreply", "The FM-1's answer cannot be read.");
    return unpack7(a.slice(10), count);
  }
  async range(file, from, len, onBytes) {
    const out = new Uint8Array(len);
    for (let o = 0; o < len; o += PIECE) {
      const n = Math.min(PIECE, len - o);
      out.set(await this.piece(file, from + o, n), o);
      if (onBytes) onBytes(n);
    }
    return out;
  }
  // the files as they are now (the device stops, writes the music into its autosave): [{file 0..4, fileName, size,
  // slot, slotName, name, tags, table}] of those that are there, each one's header and entries read
  async list() {
    const a = await this.request(FM1_GET, [0], 6000);
    if (a[1]) throw refuse(a[1]);
    const out = [];
    for (let k = 0; k < 5; k++) {
      const size = r32(a, 2 + 5 * k);
      if (!size) continue;
      const head = await this.piece(k, 0, HEAD), n = head[6] | head[7] << 8;
      if (String.fromCharCode(...head.subarray(0, 4)) !== "FM1X" || n < 1 || n > 16 || size < HEAD + ENT * n)
        throw fail("devreply", "The FM-1's answer cannot be read.");
      const table = await this.piece(k, HEAD, ENT * n), dv = new DataView(table.buffer);
      const z = head.subarray(32, 48).indexOf(0);
      const ents = Array.from({ length: n }, (_, i) => ({ tag: String.fromCharCode(...table.subarray(ENT * i, ENT * i + 4)),
        off: dv.getUint32(ENT * i + 4, true), len: dv.getUint32(ENT * i + 8, true), crc: dv.getUint32(ENT * i + 12, true) }));
      out.push({ file: k, fileName: FILE_NAMES[k], size, slot: head[12], slotName: SLOT_NAMES[head[12]],
                 name: String.fromCharCode(...head.subarray(32, z < 0 ? 48 : 32 + z)), tags: ents.map((e) => e.tag), head, table, ents });
    }
    return out;
  }
  // the listed files whole: [{name, data}] as the drive would give them, checked (parseFM1). An entry the files share
  // (the settings, the sample, FM6's bank: the same flash) is read once. onProgress(done, total) in bytes
  async read(listed, onProgress = () => {}) {
    const seen = new Map(), key = (e) => `${e.off}:${e.len}:${e.crc}`, uniq = new Map();
    for (const f of listed) for (const e of f.ents) uniq.set(key(e), e.len);
    const total = [...uniq.values()].reduce((s, n) => s + n, 0);
    let done = 0;
    const out = [];
    for (const f of listed) {
      const data = new Uint8Array(f.size);
      data.set(f.head, 0);
      data.set(f.table, HEAD);
      let at = HEAD + f.table.length;
      for (const e of f.ents) {
        let b = seen.get(key(e));
        if (!b) {
          b = await this.range(f.file, at, e.len, (n) => onProgress(done += n, total));
          if (crc32(b) !== e.crc) throw fail("devchanged", "The FM-1 changed while it was read.");
          seen.set(key(e), b);
        }
        data.set(b, at);
        at += (e.len + 3) & ~3;
      }
      parseFM1(data);
      out.push({ name: f.fileName, data });
    }
    return out;
  }
  async put(args, timeout) {
    const a = await this.request(FM1_PUT, args, timeout);
    if (a[1]) throw refuse(a[1]);
  }
  async part(slot, part, bytes, crc, onBytes) {
    await this.put([0, slot, part, ...u32(bytes.length), ...u32(crc)], 6000);
    try {
      for (let o = 0; o < bytes.length; o += PIECE) {
        const c = bytes.subarray(o, o + PIECE);
        await this.put([1, ...u32(o), ...pack7(c)], 3000);
        if (onBytes) onBytes(c.length);
      }
      await this.put([2], 6000);
    } catch (err) {
      if (!this.closed && !this.pending) await this.request(FM1_PUT, [3], 1000).catch(() => {});
      throw err;
    }
  }
  // a .FM1 file's project, extras and scenes into slot 0..3 (what was there is replaced). onProgress(done, total)
  async write(slot, bytes, onProgress = () => {}) {
    const { parts } = partsOf(bytes), total = parts.reduce((s, p) => s + p.bytes.length, 0);
    let done = 0;
    for (let i = 0; i < PARTS.length; i++)
      await this.part(slot, i, parts[i].bytes, parts[i].bytes.length ? parts[i].crc : 0, (n) => onProgress(done += n, total));
  }
  // slot 0..3 emptied: no project, no extras, no scenes of it
  async erase(slot) {
    for (let i = 0; i < PARTS.length; i++) await this.part(slot, i, new Uint8Array(0), 0);
  }
}
