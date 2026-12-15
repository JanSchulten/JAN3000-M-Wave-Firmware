// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 M-Vave-OP1 contributors
// web/library/device.js against the firmware itself: tests/fm1x_test.c's "serve" is the FM-1 (its editor_fm1.c on a NOR
// image, slot B saved with FX TRACKS' lanes and three scenes), two stand-in MIDI ports carry the SysEx.
//   node web/library/device_test.mjs build/host/fm1x_test
// INFO's block; the list (CURRENT, PROJ_B); the files read whole and checked, a shared entry read once; PROJ_B's file
// written into slot C and read back (the project byte for byte, its extras and scenes its own); a file whose extras
// are another project's: sent without them; a damaged file refused before anything is sent; slot C emptied; two
// transfers at once refused; a device that went.
import { spawn } from "node:child_process";
import { createInterface } from "node:readline";
import { connect, partsOf, pack7, unpack7, u32, r32, FILE_NAMES } from "./device.js";
import { parseFM1, crc32 } from "../bounce/bounce.js";

const exe = process.argv[2] || "build/host/fm1x_test";
let bad = 0;
const check = (what, ok) => { console.log(`device: ${what.padEnd(100)} ${ok ? "ok" : "FAIL"}`); if (!ok) bad++; };

const child = spawn(exe, ["serve"], { stdio: ["pipe", "pipe", "inherit"] });
let sent = 0;
const input = { name: "Felucca", state: "connected", onmidimessage: null };
const output = { name: "Felucca", state: "connected", send(d) {
  if (d[0] !== 240 || d[1] !== 125 || d[2] !== 70 || d[3] !== 76 || d[d.length - 1] !== 247) throw new Error("no SysEx of the editor's");
  if (d.slice(4, -1).some((b) => b > 127)) throw new Error("a data byte above 127");
  sent++;
  child.stdin.write(d.slice(4, -1).join(" ") + "\n");
} };
createInterface({ input: child.stdout }).on("line", (l) => {
  if (input.onmidimessage) input.onmidimessage({ data: Uint8Array.from([240, 125, 70, 76, ...l.trim().split(" ").map(Number), 247]) });
});
const nav = { requestMIDIAccess: async (o) => { if (!o || !o.sysex) throw new Error("no sysex asked"); return { inputs: new Map([["i", input]]), outputs: new Map([["o", output]]) }; } };
const codeOf = async (p) => { try { await p; return "none"; } catch (e) { return e.code || e.message; } };

try {
  const b = Uint8Array.from([0, 255, 128, 127, 1, 200, 7, 9, 250]);
  check("pack7 / unpack7 and the 32-bit numbers there and back", unpack7(pack7(b), b.length).every((v, i) => v === b[i]) && r32(u32(0xfedcba98)) === 0xfedcba98);
  check("no Web MIDI: nomidi; no FM-1 among the ports: nodevice",
        await codeOf(connect({})) === "nomidi" &&
        await codeOf(connect({ requestMIDIAccess: async () => ({ inputs: new Map(), outputs: new Map() }) })) === "nodevice");
  const dev = await connect(nav);
  const info = await dev.info();
  check("INFO: the firmware's name, FM1_GET and FM1_PUT both there", info.version === "FELUCCA TEST" && info.get && info.put);

  let list = await dev.list();
  check("the list: CURRENT and PROJ_B, each with PROJ XTRA SCNS", list.length === 2 && list[0].fileName === "CURRENT.FM1" && list[0].slot === 4 &&
        list[1].fileName === "PROJ_B.FM1" && list[1].slotName === "B" && list.every((f) => ["PROJ", "XTRA", "SCNS"].every((t) => f.tags.includes(t))));
  let steps = 0, last = [0, 0];
  const files = await dev.read(list, (d, t) => { steps++; last = [d, t]; });
  const fb = files.find((f) => f.name === "PROJ_B.FM1"), pb = parseFM1(fb.data);
  check("the files read whole: each an FM1X that holds (parseFM1), the progress up to its total",
        files.length === 2 && pb.slot === 1 && parseFM1(files[0].data).slot === 4 && steps > 4 && last[0] === last[1] && last[1] > 0);
  const own = partsOf(fb.data);
  check("PROJ_B's parts: a project of 3840 bytes, extras and scenes that are its own", own.parts[0].bytes.length === 3840 &&
        own.parts[1].bytes.length > 0 && own.parts[2].bytes.length > 0);

  let prog = [0, 0];
  await dev.write(2, fb.data, (d, t) => { prog = [d, t]; });
  list = await dev.list();
  const fc = (await dev.read(list)).find((f) => f.name === "PROJ_C.FM1");
  const back = fc && partsOf(fc.data);
  check("PROJ_B's file into slot C, read back as PROJ_C: the project byte for byte, its extras and scenes its own",
        !!fc && prog[0] === prog[1] && prog[1] === own.parts.reduce((s, p) => s + p.bytes.length, 0) &&
        back.parts[0].crc === own.parts[0].crc && back.parts[1].bytes.length === own.parts[1].bytes.length &&
        back.parts[2].bytes.length === own.parts[2].bytes.length);

  // extras of another project: the id at byte 8 of the payload changed, the entry's and the record's CRCs made to hold
  const other = fb.data.slice(), dv = new DataView(other.buffer);
  {
    const n = dv.getUint16(6, true);
    let at = 64 + 16 * n;
    for (let i = 0; i < n; i++) {
      const len = dv.getUint32(64 + 16 * i + 8, true);
      if (String.fromCharCode(...other.subarray(64 + 16 * i, 64 + 16 * i + 4)) === "XTRA") {
        other[at + 256 + 8] ^= 0x55;
        const pl = dv.getUint32(at + 12, true);
        dv.setUint32(at + 16, crc32(other.subarray(at + 256, at + 256 + pl)), true);
        dv.setUint32(64 + 16 * i + 12, crc32(other.subarray(at, at + len)), true);
      }
      at += (len + 3) & ~3;
    }
    dv.setUint32(48, crc32(other.subarray(64, 64 + 16 * n)), true);
  }
  const op = partsOf(other);
  check("a file whose extras name another project: sent without them (size 0), its scenes kept",
        op.parts[1].bytes.length === 0 && op.parts[2].bytes.length > 0);
  await dev.write(3, other);
  const fd = (await dev.read(await dev.list())).find((f) => f.name === "PROJ_D.FM1");
  check("  .. into slot D: a project there, no extras of its own in what comes back", !!fd && partsOf(fd.data).parts[1].bytes.length === 0 &&
        partsOf(fd.data).parts[2].bytes.length > 0);

  const cut = fb.data.slice();
  cut[cut.length - 9] ^= 1;
  const before = sent;
  check("a damaged file: refused (crc) before a byte is sent", await codeOf(dev.write(2, cut)) === "crc" && sent === before);
  check("a slot the device does not have: refused by it (devargs)", await codeOf(dev.write(4, fb.data)) === "devargs");

  await dev.erase(2);
  list = await dev.list();
  check("slot C emptied: no PROJ_C in the list, B and D as they were", !list.some((f) => f.fileName === FILE_NAMES[3]) &&
        list.some((f) => f.fileName === FILE_NAMES[2]) && list.some((f) => f.fileName === FILE_NAMES[4]));

  const both = dev.alone(() => dev.list());
  check("two transfers at once: the second refused (devbusy)", await codeOf(dev.alone(() => dev.list())) === "devbusy" && (await both).length === 3);
  let closed = 0;
  dev.onclose = () => { closed++; };
  dev.close();
  check("a device that went: its requests refused (devgone), the page told once", await codeOf(dev.list()) === "devgone" && closed === 1);
} catch (err) {
  console.log(err);
  bad++;
}
child.stdin.end();
console.log(bad ? `device: ${bad} FAILED` : "device: all ok");
process.exit(bad ? 1 : 0);
