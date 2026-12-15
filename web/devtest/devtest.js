// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 M-Vave-OP1 contributors
// The device test page: follows tools/fm1_devtest.py over its event stream (/api/events, EventSource; polling
// /api/state every 2 s when the stream is not there), shows the runs, a row's prof stages and recording, the
// console and the exports. Plain JS, no build step.
"use strict";

const $ = (id) => document.getElementById(id);
let state = null;
let selected = null;          // the row shown in the detail card: a row index, "fullload" or "own"

// ------------------------------------------------------------------ helpers ---
const api = (path, body) => fetch(path, body ? { method: "POST", headers: { "Content-Type": "application/json" },
                                                  body: JSON.stringify(body) } : {}).then((r) => r.json());
const txt = (id, s) => { $(id).textContent = s; };
const show = (id, on) => $(id).classList.toggle("hidden", !on);
const fmt = (v, d = 1) => (v === null || v === undefined) ? "–" : (typeof v === "number" ? v.toFixed(d) : String(v));
const num = (v) => (v === null || v === undefined) ? "–" : String(v);

function log(s) {
  const el = $("log");
  el.textContent += s + "\n";
  el.scrollTop = el.scrollHeight;
}

// ------------------------------------------------------------- connections ---
function renderConnections(c) {
  for (const k of ["midi", "console", "audio"]) {
    const d = $("dot-" + k), v = c[k] || {};
    d.className = "dot " + (v.found ? "on" : "off");
    txt("name-" + k, v.found ? v.name : "nicht gefunden");
  }
}

// ------------------------------------------------------------------ run list ---
function lightOf(row) {
  if (row.status === "running") return "running";
  return (row.verdict && row.verdict.light) || "";
}

function renderRows(rows) {
  const tb = $("rows");
  tb.innerHTML = "";
  rows.forEach((row, i) => {
    const a = row.analysis || {}, ref = a.ref || {};
    const tr = document.createElement("tr");
    if (selected === i) tr.classList.add("sel");
    tr.innerHTML = `<td><span class="light ${lightOf(row)}" title="${(row.verdict && row.verdict.reasons.join(", ")) || ""}"></span></td>
      <td>${row.engine} ${row.preset}${row.loaded_by === "manual" ? " (von Hand)" : ""}</td><td>${num(row.aux)}</td>
      <td>${num(row.expect)}</td><td>${row.cpu != null ? row.cpu + " % (" + row.cpu_text + ")" : "–"}</td>
      <td>${num(row.audio_late)}</td><td>${num(row.voices_shed)}</td>
      <td>${a.dropouts ? a.dropouts.length : "–"}</td><td>${a.clicks ? a.clicks.length : "–"}</td>
      <td>${ref.spectral_distance_db != null ? ref.spectral_distance_db + " dB" : "–"}</td>`;
    tr.onclick = () => { selected = i; renderDetail(); renderRows(state.rows || []); };
    tb.appendChild(tr);
  });
}

// --------------------------------------------------------------- the detail ---
function renderBars(prof) {
  const el = $("prof-bars");
  el.innerHTML = "";
  const stages = (prof && prof.stages) || {};
  for (const [name, s] of Object.entries(stages)) {
    const pct = Math.max(0, Math.min(100, s.max_pct));
    el.insertAdjacentHTML("beforeend", `<div>${name}</div><div class="track"><div class="fill ${pct > 85 ? "hot" : ""}" style="width:${pct}%"></div></div>
      <div class="num" title="avg ${s.avg_us} us, max ${s.max_us} us">${s.max_pct} %</div>`);
  }
  txt("prof-note", prof && prof.halves ? `${prof.halves} Halbpuffer à ${prof.half_us} us; der Balken ist das schlechteste Halbpuffer (max_pct), der Tooltip avg / max in us` : "keine prof-Ausgabe");
}

function drawWave(canvas, wave, frames, marks) {
  const ctx = canvas.getContext("2d"), W = canvas.width, H = canvas.height;
  ctx.fillStyle = "#141415";
  ctx.fillRect(0, 0, W, H);
  if (!wave || !wave.length) return;
  ctx.strokeStyle = "#5fe08a";
  ctx.lineWidth = 1;
  const n = wave.length, mid = H / 2, scale = mid / 32768;
  for (let i = 0; i < n; i++) {
    const x = i / n * W;
    ctx.beginPath();
    ctx.moveTo(x, mid - wave[i][1] * scale);
    ctx.lineTo(x, mid - wave[i][0] * scale + 1);
    ctx.stroke();
  }
  // dropouts red, clicks yellow (their position in frames over the recording's length)
  for (const d of marks.dropouts || []) {
    const x0 = d.start / frames * W, x1 = Math.max(x0 + 2, d.end / frames * W);
    ctx.fillStyle = "rgba(224, 95, 95, .55)";
    ctx.fillRect(x0, 0, x1 - x0, H);
  }
  for (const c of marks.clicks || []) {
    const x = c.start / frames * W;
    ctx.fillStyle = "rgba(224, 196, 95, .9)";
    ctx.fillRect(x - 1, 0, 3, H);
  }
}

function drawSpec(canvas, bins) {
  const ctx = canvas.getContext("2d"), W = canvas.width, H = canvas.height;
  ctx.fillStyle = "#141415";
  ctx.fillRect(0, 0, W, H);
  if (!bins || !bins.length) return;
  const lo = -120, hi = 0, n = bins.length, bw = W / n;
  ctx.fillStyle = "#4f8de0";
  bins.forEach((b, i) => {
    const h = Math.max(0, (b.db - lo) / (hi - lo)) * H;
    ctx.fillRect(i * bw, H - h, Math.max(1, bw - 1), h);
  });
  ctx.fillStyle = "#9a9a9e";
  ctx.font = "11px sans-serif";
  for (const f of [100, 1000, 10000]) {
    const i = bins.findIndex((b) => b.f >= f);
    if (i >= 0) ctx.fillText(f >= 1000 ? (f / 1000) + " kHz" : f + " Hz", i * bw + 2, 12);
  }
}

function renderDetail() {
  const row = selected === "fullload" ? state.fullload : selected === "own" ? state.own : (state.rows || [])[selected];
  show("detail", !!row);
  if (!row) return;
  txt("detail-title", selected === "fullload" ? `Volllast, ${row.minutes} Minuten`
      : selected === "own" ? `Eigenes Pattern, ${row.seconds} s` : `${row.engine} ${row.preset}`);
  renderBars(row.prof);
  const a = row.analysis || {};
  drawWave($("wave"), row.waveform, a.frames || 1, a);
  drawSpec($("spec"), a.spectrum);
  const lv = a.levels || {}, ref = a.ref || {};
  const parts = [];
  if (a.frames) parts.push(`${a.seconds} s`);
  if (lv.peak_dbfs != null) parts.push(`Spitze ${lv.peak_dbfs} dBFS, RMS ${lv.rms_dbfs} dBFS, DC ${lv.dc}`);
  if (a.dropouts) parts.push(`${a.dropouts.length} Aussetzer` + (a.dropouts.length ? " (" + a.dropouts.map((d) => d.t + " s / " + d.frames + " Frames").join(", ") + ")" : ""));
  if (a.clicks) parts.push(`${a.clicks.length} Knacken` + (a.clicks.length ? " (" + a.clicks.map((c) => c.t + " s, x" + c.ratio).join(", ") + ")" : ""));
  if (ref.spectral_distance_db != null) parts.push(`zum Host-Render: Spektrum ${ref.spectral_distance_db} dB, Pegel ${ref.level_difference_db} dB`);
  txt("rec-note", parts.join(" · ") || "keine Aufnahme");
  const player = $("player");
  show("player", !!row.wav);
  if (row.wav && player.dataset.src !== row.wav) { player.src = "/rec/" + row.wav; player.dataset.src = row.wav; }
}

function renderFullload(fl) {
  show("fullload-card", !!fl);
  if (!fl) return;
  const a = fl.analysis || {};
  const v = fl.verdict || {};
  const sa = fl.status_after || {};
  $("fullload").innerHTML = `<div class="kv">
    <b>Stand</b><span><span class="light ${fl.status === "running" ? "running" : (v.light || "")}"></span> ${fl.status}${v.reasons && v.reasons.length ? " (" + v.reasons.join(", ") + ")" : ""}</span>
    <b>CPU</b><span>${fl.cpu != null ? fl.cpu + " % (" + fl.cpu_text + ")" : "–"}</span>
    <b>audio_late</b><span>${num(fl.audio_late)}</span>
    <b>voices_shed</b><span>${num(fl.voices_shed)}</span>
    <b>nested</b><span>${num(fl.nested)}</span>
    <b>audio_max_us</b><span>${num(sa.audio_max_us)}</span>
    <b>cpu2_stack</b><span>${num(sa.cpu2_stack)} von 2816</span>
    <b>Aussetzer / Knacken</b><span>${a.dropouts ? a.dropouts.length : "–"} / ${a.clicks ? a.clicks.length : "–"}</span>
    <b>von Hand</b><span>${fl.manual || ""}</span>
  </div><p class="small"><a href="#" id="show-fullload">Aufnahme und prof zeigen</a></p>`;
  $("show-fullload").onclick = (e) => { e.preventDefault(); selected = "fullload"; renderDetail(); renderRows(state.rows || []); };
}

function renderOwn(o) {
  show("own-card", !!o);
  if (!o) return;
  const a = o.analysis || {};
  const v = o.verdict || {};
  const sa = o.status_after || {};
  const ph = o.phase;
  $("own").innerHTML = `<div class="kv">
    <b>Stand</b><span><span class="light ${o.status === "running" ? "running" : (v.light || "")}"></span> ${o.status}${v.reasons && v.reasons.length ? " (" + v.reasons.join(", ") + ")" : ""}</span>
    <b>Loop</b><span>${o.loop_steps} Steps bei ${num(o.bpm)} BPM = ${num(o.loop_s)} s, ${num(o.loops)} Loops in ${num(o.seconds)} s</span>
    <b>Szene</b><span>${o.scene ? o.scene + " (per SysEx, geladen: " + (o.loaded_by || "–") + ")" : "das Pattern am Gerät"}</span>
    <b>Transport</b><span>${o.transport || "–"}${o.clock_pulses != null ? " (MIDI-Clock, " + o.clock_pulses + " Pulse)" : ""}, playing ${num(o.playing)}</span>
    <b>CPU</b><span>${o.cpu != null ? o.cpu + " % (" + o.cpu_text + ")" : "–"}</span>
    <b>audio_late</b><span>${num(o.audio_late)}${o.audio_late > 0 && o.loops ? " (" + (o.audio_late / o.loops).toFixed(2) + " je Loop)" : ""}</span>
    <b>voices_shed</b><span>${num(o.voices_shed)}</span>
    <b>audio_max_us</b><span>${num(sa.audio_max_us)}</span>
    <b>Aussetzer / Knacken</b><span>${a.dropouts ? a.dropouts.length : "–"} / ${a.clicks ? a.clicks.length : "–"}</span>
    <b>im Loop-Raster</b><span>${ph ? ph.grouped + " von " + ph.n + " an einer Stelle des Loops" + (ph.grouped === ph.n && ph.n > 1 ? ": das Loop-Ende" : ph.n > 1 ? ": verstreut, die Klänge selbst" : "") : "–"}</span>
    <b>von Hand</b><span>${o.manual || ""}</span>
  </div><p class="small"><a href="#" id="show-own">Aufnahme und prof zeigen</a></p>`;
  $("show-own").onclick = (e) => { e.preventDefault(); selected = "own"; renderDetail(); renderRows(state.rows || []); };
}

function renderFpu(f) {
  show("fpu-card", !!f);
  if (!f) return;
  txt("fpu", Object.entries(f).map(([k, v]) => `${k} ${v}`).join("\n"));
}

function renderConsole(entries) {
  const el = $("console");
  el.textContent = (entries || []).map((e) => `> ${e.cmd}\n${e.text}`).join("\n");
  el.scrollTop = el.scrollHeight;
}

// ------------------------------------------------------------------ state ---
function render() {
  if (!state) return;
  renderConnections(state.connections || {});
  const ed = state.editor;
  txt("editor-line", "SysEx-Editor: " + (ed ? `Firmware ${ed.version}, ${ed.nengines} Engines, ${ed.ntrk} Spuren (Presets werden per SysEx geladen)` : (state.phase === "idle" ? "noch nicht gefragt" : "keine Antwort: Presets von Hand laden")));
  txt("host-line", "Host-Render: " + (state.host_render || "–"));
  const running = state.phase === "running";
  for (const id of ["run-all", "run-presets", "run-fullload", "run-fpu", "run-own"]) $(id).disabled = running;
  $("abort").disabled = !running;
  txt("phase", { idle: "bereit", running: "läuft: " + (state.step || "") + (state.message ? " – " + state.message : ""),
                 done: "fertig", aborted: "abgebrochen", error: "Fehler: " + state.message }[state.phase] || state.phase);
  $("bar").style.width = Math.round((state.progress || 0) * 100) + "%";
  show("waiting", !!state.waiting);
  if (state.waiting) txt("waiting-text", state.waiting.text);
  renderRows(state.rows || []);
  renderFullload(state.fullload);
  renderOwn(state.own);
  renderFpu(state.fpu);
  renderConsole(state.console_log);
  txt("out-line", "Ergebnisse unter " + (state.out || "–"));
  if (selected !== null) renderDetail();
}

function apply(ev) {
  if (ev.kind === "hello") { state = ev.state; render(); return; }
  if (!state) return;
  if (ev.kind === "state") {
    const { kind, t, ...rest } = ev;
    Object.assign(state, rest);
    if (rest.rows && selected === null && rest.rows.length && rest.rows[rest.rows.length - 1].status === "done") selected = rest.rows.length - 1;
    render();
  } else if (ev.kind === "console") {
    state.console_log = (state.console_log || []).concat([{ t: ev.t, cmd: ev.cmd, text: ev.text }]).slice(-40);
    renderConsole(state.console_log);
  } else if (ev.kind === "message") {
    log(ev.text);
  } else if (ev.kind === "row") {
    if (state.rows) state.rows[ev.index] = ev.row;
    if (selected === null || selected === ev.index) { selected = ev.index; renderDetail(); }
    renderRows(state.rows || []);
  }
}

let polling = null;
function connect() {
  if (!window.EventSource) return poll();
  const es = new EventSource("/api/events");
  es.onmessage = (e) => { try { apply(JSON.parse(e.data)); } catch (err) { console.error(err); } };
  es.onerror = () => { es.close(); poll(); };
}
function poll() {
  if (polling) return;
  const tick = () => api("/api/state").then((s) => { state = s; render(); }).catch(() => {});
  tick();
  polling = setInterval(tick, 2000);
}

// ---------------------------------------------------------------- buttons ---
$("run-all").onclick = () => api("/api/run", { what: "all" });
$("run-presets").onclick = () => api("/api/run", { what: "presets" });
$("run-fullload").onclick = () => api("/api/run", { what: "fullload" });
$("run-fpu").onclick = () => api("/api/run", { what: "fpu" });
$("run-own").onclick = () => api("/api/run", { what: "own" });
$("abort").onclick = () => api("/api/abort", {});
$("next").onclick = () => api("/api/next", {});
$("console-form").onsubmit = (e) => {
  e.preventDefault();
  const cmd = $("console-cmd").value.trim();
  if (!cmd) return;
  $("console-cmd").value = "";
  api("/api/console", { cmd }).then((r) => {
    if (r.error) log("Konsole: " + r.error);
    else if (polling) { state.console_log = (state.console_log || []).concat([r]).slice(-40); renderConsole(state.console_log); }
  });
};
$("copy-md").onclick = () => fetch("/api/export.md").then((r) => r.text()).then((t) => navigator.clipboard.writeText(t))
  .then(() => log("Markdown in die Zwischenablage kopiert")).catch(() => log("Kopieren ging nicht: den Markdown-Download nehmen"));

connect();
