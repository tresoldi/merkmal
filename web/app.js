/* merkmal browser workbench.
 *
 * Main-thread WASM: operations are microsecond-fast, so no worker is needed.
 * The module exposes JSON-returning functions; JavaScript parses and renders. */

"use strict";

const $ = id => document.getElementById(id);

/* ---- WASM wrapper ---------------------------------------------------- */

let mk = null;

/* ccall hands every "string" argument to C as a NUL-terminated copy, so a
 * U+0000 inside the input would end it there: "p\0junk" would be answered as
 * "p", and a pasted model would register as whatever preceded the NUL, with
 * strict validation never seeing the rest. The C side cannot tell, so the
 * refusal is here, shaped like the adapter's own errors so renderError shows
 * it. The Python binding refuses the same input with ValueError. */
function nulArgumentError(types, args) {
  for (let i = 0; i < types.length; i++) {
    if (types[i] === "string" && typeof args[i] === "string" && args[i].includes("\u0000")) {
      return {
        ok: false,
        error: "invalid argument",
        detail: "the input contains a NUL character (U+0000), which cannot be passed on",
      };
    }
  }
  return null;
}

function hasExport(name) {
  return Boolean(mk && typeof mk["_" + name] === "function");
}

function call(name, types, ...args) {
  const refused = nulArgumentError(types, args);
  if (refused) return refused;
  if (!hasExport(name)) {
    return {
      ok: false,
      error: "rebuild required",
      detail: "WASM binary is missing `" + name + "`; run ./web/build-wasm.sh with Emscripten.",
    };
  }
  const ptr = mk.ccall(name, "number", types, args);
  const json = mk.UTF8ToString(ptr);
  mk.ccall("merkmal_free", null, ["number"], [ptr]);
  return JSON.parse(json);
}

/* ---- state ----------------------------------------------------------- */

let systems = [];
let activeTab = "features";
let lastMatrixData = null;
let lastRecognizedTokens = [];
let lastFocusedInput = null;
let currentFingerprint = null;
const STORAGE_KEY = "merkmal.customModels.v1";

/* ---- helpers --------------------------------------------------------- */

function esc(s) {
  return String(s)
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;");
}

function splitTokens(str) {
  return str
    .split(/[\s,]+/)
    .map(s => s.trim())
    .filter(Boolean);
}

function selectedSystem() { return $("system").value; }
function selectedWeights() { return $("weight-preset").value || ""; }
function selectedMissing() { return $("missing-policy").value || "system"; }
function selectedUnknown() { return $("unknown-policy").value || ""; }
function selectedInapp() { return $("inapp-policy").value || ""; }

function renderError(container, res) {
  let html = `<div class="error"><strong>${esc(res.error || "error")}</strong>`;
  if (res.detail) html += `: ${esc(res.detail)}`;
  if (res.diagnosis) {
    html += `<div class="diag">valid prefix: <code>${esc(res.diagnosis.valid_prefix || "(none)")}</code>`;
    if (res.diagnosis.offending) {
      html += ` · offending: <code>${esc(res.diagnosis.offending)}</code>`;
    }
    html += `</div>`;
  }
  if (res.normalized) {
    html += `<div class="diag">normalized form: <code>${esc(res.normalized)}</code></div>`;
  }
  html += `</div>`;
  container.innerHTML = html;
}

function fmtNum(v, digits = 4) {
  if (v === null || v === undefined || Number.isNaN(v)) return "—";
  return Number(v).toFixed(digits);
}

function fmtPct(v) {
  if (v === null || v === undefined || Number.isNaN(v)) return "—";
  return (Number(v) * 100).toFixed(1) + "%";
}

function downloadText(filename, content, mime) {
  const blob = new Blob([content], { type: mime });
  const url = URL.createObjectURL(blob);
  const a = document.createElement("a");
  a.href = url;
  a.download = filename;
  a.click();
  URL.revokeObjectURL(url);
}

/* ---- init ------------------------------------------------------------ */

(async function init() {
  try {
    mk = await createMerkmal();
  } catch (e) {
    $("status-banner").textContent = "Failed to load WebAssembly module: " + e.message;
    return;
  }

  const version = mk.ccall("merkmal_version", "string", [], []);
  $("version").textContent = "v" + version;
  fetch("BUILD_INFO", { cache: "no-cache" })
    .then(r => (r.ok ? r.text() : ""))
    .then(text => {
      const m = text.match(/^git_commit\s+(\S+)/m);
      if (m) $("version").textContent += " (" + m[1] + ")";
    })
    .catch(() => {});

  restoreSavedModels();
  refreshSystems();
  loadWeightPresets();
  enableInputs();
  bindEvents();
  refreshFingerprint();
})();

function restoreSavedModels() {
  try {
    const raw = localStorage.getItem(STORAGE_KEY);
    if (!raw) return;
    const saved = JSON.parse(raw);
    if (Array.isArray(saved)) {
      for (const text of saved) {
        if (typeof text === "string" && text.trim()) {
          call("merkmal_register_model", ["string"], text);
        }
      }
    }
  } catch (_) {}
}

function saveCustomModel(text) {
  try {
    const raw = localStorage.getItem(STORAGE_KEY);
    const arr = raw ? JSON.parse(raw) : [];
    if (!arr.includes(text)) {
      arr.push(text);
      localStorage.setItem(STORAGE_KEY, JSON.stringify(arr));
    }
  } catch (_) {}
}

function refreshSystems() {
  const result = call("merkmal_list_systems", []);
  if (!result.ok) return;
  systems = result.systems;
  const defaultSystem = result.default || (systems[0] ? systems[0].name : "");

  const sel = $("system");
  const prev = sel.value;
  sel.innerHTML = "";
  for (const s of systems) {
    const opt = document.createElement("option");
    opt.value = s.name;
    opt.textContent = s.name;
    sel.appendChild(opt);
  }
  if (prev && systems.some(s => s.name === prev)) {
    sel.value = prev;
  } else if (defaultSystem && systems.some(s => s.name === defaultSystem)) {
    sel.value = defaultSystem;
  }
  sel.disabled = false;
  updateSystemKind();
}

function loadWeightPresets() {
  const sel = $("weight-preset");
  sel.innerHTML = '<option value="">default</option>';
  if (hasExport("merkmal_weight_presets")) {
    const res = call("merkmal_weight_presets", []);
    if (res.ok && Array.isArray(res.presets)) {
      for (const p of res.presets) {
        const opt = document.createElement("option");
        opt.value = p;
        opt.textContent = p;
        sel.appendChild(opt);
      }
    }
  }
  sel.disabled = false;
  $("missing-policy").disabled = false;
  $("unknown-policy").disabled = false;
  $("inapp-policy").disabled = false;
}

function updateSystemKind() {
  const sys = systems.find(s => s.name === $("system").value);
  $("system-kind").textContent = sys ? sys.kind : "";
}

function enableInputs() {
  for (const el of document.querySelectorAll(
    ".tool-input input, .tool-input textarea, #register-model, #fp-toggle, #tok-chao"
  )) {
    el.disabled = false;
  }
}

function refreshFingerprint() {
  if (!hasExport("merkmal_system_fingerprint")) {
    $("fp-short").textContent = "n/a";
    return;
  }
  const sysFp = call("merkmal_system_fingerprint", ["string"], selectedSystem());
  if (!sysFp.ok) return;
  const op = {
    system_fingerprint: sysFp.digest,
    system: sysFp.system,
    kind: sysFp.kind,
    unicode_version: sysFp.unicode_version,
    data_profile: sysFp.data_profile,
    node_weights: selectedWeights() || null,
    missing: selectedMissing(),
    unknown: selectedUnknown() || null,
    inapplicable: selectedInapp() || null,
  };
  let digest = sysFp.digest;
  if (hasExport("merkmal_sha256")) {
    const h = call("merkmal_sha256", ["string"], JSON.stringify(op));
    if (h.ok) digest = h.digest;
  }
  currentFingerprint = { digest, system_digest: sysFp.digest, operation: op, system_payload: sysFp.payload };
  $("fp-short").textContent = digest.slice(0, 12);
  $("fp-payload").textContent = JSON.stringify(
    { operation_sha256: digest, system_sha256: sysFp.digest, ...op },
    null,
    2
  );
}

/* ---- tab switching & navigation -------------------------------------- */

function switchTab(tab) {
  activeTab = tab;
  for (const btn of document.querySelectorAll(".tab")) {
    btn.classList.toggle("on", btn.dataset.tab === tab);
  }
  for (const panel of document.querySelectorAll(".tab-content")) {
    panel.hidden = panel.id !== "tab-" + tab;
  }
  rerunActiveTab();
}

function inspectGrapheme(g) {
  $("feat-grapheme").value = g;
  switchTab("features");
}

function rerunActiveTab() {
  if (activeTab === "features") runFeatures();
  else if (activeTab === "distance") runCompare();
  else if (activeTab === "tokenizer") runTokenizer();
  else if (activeTab === "matrix") runMatrix();
  else if (activeTab === "queries") {
    runQueryMatch();
    runSegmentEdit();
    runQuerySet();
  } else if (activeTab === "uncertain") {
    runAbstract();
    runCandidates();
  } else if (activeTab === "natural") runNaturalClasses();
}

/* ---- 1. Features & Reading ------------------------------------------- */

function runFeatures() {
  const g = $("feat-grapheme").value.trim();
  const out = $("feat-result");
  if (!g) { out.innerHTML = ""; return; }

  const res = call("merkmal_grapheme_features", ["string", "string"], selectedSystem(), g);
  if (!res.ok) { renderError(out, res); return; }

  let html = "";
  if (hasExport("merkmal_reading")) {
    const rd = call("merkmal_reading", ["string", "string"], selectedSystem(), g);
    if (rd.ok) {
      html += `<div class="trace-box"><div class="trace-meta"><strong>Reading trace</strong> · path: <code>${esc(rd.path)}</code>`;
      if (rd.read_as) html += ` · read_as: <code>${esc(rd.read_as)}</code>`;
      if (rd.kinds && rd.kinds.length) html += ` · kinds: <code>${esc(rd.kinds.join(", "))}</code>`;
      html += `</div>`;
      if (rd.steps && rd.steps.length) {
        html += `<ul>` + rd.steps.map(s => `<li>${esc(s)}</li>`).join("") + `</ul>`;
      } else {
        html += `<div class="kv-label">Direct attested lookup (no transformation steps).</div>`;
      }
      html += `</div>`;
    }
  }

  html += `<div class="feature-list">` +
    res.features.map(f => `<span class="feature-pill">${esc(f)}</span>`).join("") +
    `</div>`;

  if (res.vector) {
    const nonZeroOnly = $("feat-nonzero").checked;
    const rows = [];
    for (let i = 0; i < res.vector.labels.length; i++) {
      const val = res.vector.values[i];
      if (nonZeroOnly && val === 0) continue;
      rows.push({ label: res.vector.labels[i], val });
    }
    html += `<div class="kv-label">Numeric vector (${rows.length} of ${res.vector.labels.length} dimensions shown):</div>`;
    html += `<table class="data-table"><thead><tr><th>Dimension</th><th class="num">Value</th></tr></thead><tbody>`;
    for (const r of rows) {
      const disp = r.val === null ? "?" : (Number.isInteger(r.val) ? (r.val > 0 ? "+" + r.val : String(r.val)) : fmtNum(r.val, 3));
      html += `<tr><td>${esc(r.label)}</td><td class="num">${esc(disp)}</td></tr>`;
    }
    html += `</tbody></table>`;
  }
  out.innerHTML = html;
}

/* ---- 2. Compare & Cross-Theory --------------------------------------- */

function callCompare(sys, a, b) {
  if (hasExport("merkmal_segment_compare")) {
    return call(
      "merkmal_segment_compare",
      ["string", "string", "string", "string", "string", "string", "string"],
      sys, a, b, selectedWeights(), selectedMissing(), selectedUnknown(), selectedInapp()
    );
  }
  return call("merkmal_segment_distance", ["string", "string", "string"], sys, a, b);
}

function runCompare() {
  const a = $("dist-a").value.trim();
  const b = $("dist-b").value.trim();
  const c = $("dist-c").value.trim();
  const out = $("dist-result");
  if (!a || !b) { out.innerHTML = ""; return; }

  const res = callCompare(selectedSystem(), a, b);
  if (!res.ok) { renderError(out, res); return; }

  let html = `<div class="kv-grid">
    <div class="kv-card"><div class="kv-label">Distance</div><div class="kv-val">${fmtNum(res.distance)}</div></div>
    <div class="kv-card"><div class="kv-label">Coverage</div><div class="kv-val">${fmtPct(res.coverage)}</div></div>
    <div class="kv-card"><div class="kv-label">Comparability</div><div class="kv-val">${esc(res.comparability || "ok")}</div></div>`;
  if (res.dimensions_declared !== undefined) {
    html += `
    <div class="kv-card"><div class="kv-label">Numerator / Denom</div><div class="kv-val">${res.composite ? "composite" : fmtNum(res.numerator, 3) + " / " + fmtNum(res.denominator, 3)}</div></div>
    <div class="kv-card"><div class="kv-label">Dimensions (cmp/decl)</div><div class="kv-val">${res.dimensions_compared} / ${res.dimensions_declared}</div></div>
    <div class="kv-card"><div class="kv-label">Joint specification</div><div class="kv-val">${fmtPct(res.joint_specification)} (${res.dimensions_both}/${res.dimensions_either})</div></div>`;
  }
  html += `</div>`;

  if ($("dist-cross-sys").checked) {
    html += `<div class="kv-label">Cross-system comparison${c ? ` &amp; ordering claim d(${esc(a)}, ${esc(b)}) &lt; d(${esc(a)}, ${esc(c)})` : ""}:</div>`;
    html += `<table class="data-table"><thead><tr><th>System</th><th>Kind</th><th class="num">d(${esc(a)}, ${esc(b)})</th><th class="num">Coverage</th>`;
    if (c) html += `<th class="num">d(${esc(a)}, ${esc(c)})</th><th>d(A,B) &lt; d(A,C)?</th>`;
    html += `</tr></thead><tbody>`;
    for (const s of systems) {
      const r1 = callCompare(s.name, a, b);
      html += `<tr><td>${esc(s.name)}</td><td>${esc(s.kind)}</td>`;
      if (!r1.ok) {
        html += `<td colspan="${c ? 4 : 2}" class="tag-bad">${esc(r1.error)}</td></tr>`;
        continue;
      }
      html += `<td class="num">${fmtNum(r1.distance)}</td><td class="num">${fmtPct(r1.coverage)}</td>`;
      if (c) {
        const r2 = callCompare(s.name, a, c);
        if (!r2.ok) {
          html += `<td class="tag-bad">${esc(r2.error)}</td><td>—</td>`;
        } else {
          const holds = r1.distance < r2.distance;
          const eq = Math.abs(r1.distance - r2.distance) < 1e-12;
          const verdict = holds ? '<span class="tag-ok">yes (&lt;)</span>' : eq ? '<span class="tag-warn">tie (=)</span>' : '<span class="tag-bad">no (&gt;)</span>';
          html += `<td class="num">${fmtNum(r2.distance)}</td><td>${verdict}</td>`;
        }
      }
      html += `</tr>`;
    }
    html += `</tbody></table>`;
  }
  out.innerHTML = html;
}

/* ---- 3. Tokenizer & Wordlist Audit ----------------------------------- */

function runTokenizer() {
  const raw = $("tok-input").value;
  const out = $("tok-result");
  const lines = raw.split(/\r?\n/).map(l => l.trim()).filter(Boolean);
  if (!lines.length) {
    out.innerHTML = "";
    lastRecognizedTokens = [];
    $("tok-send-matrix").disabled = true;
    $("tok-send-nc").disabled = true;
    return;
  }

  const sysAware = $("tok-system").checked ? 1 : 0;
  const mergeTones = $("tok-merge").checked ? 1 : 0;
  const seenOk = new Set();
  const refusedMap = new Map();
  let totalTokens = 0;
  let okTokens = 0;
  let html = "";

  for (const line of lines) {
    const res = call("merkmal_tokenize", ["string", "string", "number", "number"], selectedSystem(), line, mergeTones, sysAware);
    if (!res.ok) { renderError(out, res); return; }
    html += `<div class="audit-line">`;
    if (lines.length > 1) html += `<span class="audit-src">${esc(line)}</span>`;
    html += `<div class="token-list">`;
    for (const seg of res.segments) {
      totalTokens++;
      if (seg.recognized) {
        okTokens++;
        seenOk.add(seg.grapheme);
      } else if (!refusedMap.has(seg.grapheme)) {
        const diag = call("merkmal_diagnose", ["string", "string"], selectedSystem(), seg.grapheme);
        refusedMap.set(seg.grapheme, diag);
      }
      const cls = seg.recognized ? "token ok tok-chip" : "token bad tok-chip";
      html += `<span class="${cls}" data-inspect="${esc(seg.grapheme)}" title="Click to inspect">${esc(seg.grapheme)}</span>`;
    }
    html += `</div></div>`;
  }

  lastRecognizedTokens = Array.from(seenOk);
  $("tok-send-matrix").disabled = lastRecognizedTokens.length === 0;
  $("tok-send-nc").disabled = lastRecognizedTokens.length === 0;

  let summary = `<div class="kv-label">Audit: ${okTokens}/${totalTokens} tokens recognized (${lastRecognizedTokens.length} unique recognized, ${refusedMap.size} unique refused). Click any token to inspect.</div>`;
  if (refusedMap.size > 0) {
    summary += `<table class="data-table"><thead><tr><th>Refused token</th><th>Status</th><th>Valid prefix</th><th>Offending</th></tr></thead><tbody>`;
    for (const [tok, d] of refusedMap.entries()) {
      summary += `<tr><td><code>${esc(tok)}</code></td><td class="tag-bad">${esc(d.status || d.error || "refused")}</td><td><code>${esc(d.valid_prefix || "")}</code></td><td><code>${esc(d.offending || "")}</code></td></tr>`;
    }
    summary += `</tbody></table>`;
  }
  out.innerHTML = summary + html;
  for (const el of out.querySelectorAll("[data-inspect]")) {
    el.addEventListener("click", () => inspectGrapheme(el.dataset.inspect));
  }
}

/* ---- 4. Distance Matrix ---------------------------------------------- */

function runMatrix() {
  const tokens = splitTokens($("mat-input").value);
  const out = $("mat-result");
  if (!tokens.length) {
    out.innerHTML = "";
    lastMatrixData = null;
    $("mat-tsv").disabled = true;
    $("mat-csv").disabled = true;
    return;
  }

  const csv = tokens.join(",");
  const res = hasExport("merkmal_distance_matrix_ex")
    ? call(
        "merkmal_distance_matrix_ex",
        ["string", "string", "string", "string", "string", "string"],
        selectedSystem(), csv, selectedWeights(), selectedMissing(), selectedUnknown(), selectedInapp()
      )
    : call("merkmal_distance_matrix", ["string", "string"], selectedSystem(), csv);

  if (!res.ok) {
    lastMatrixData = null;
    $("mat-tsv").disabled = true;
    $("mat-csv").disabled = true;
    renderError(out, res);
    return;
  }

  lastMatrixData = res;
  $("mat-tsv").disabled = false;
  $("mat-csv").disabled = false;

  const showCov = $("mat-show-cov").checked && Array.isArray(res.coverage);
  const grid = showCov ? res.coverage : res.matrix;
  let html = `<div class="matrix-wrap"><table class="data-table"><thead><tr><th></th>`;
  for (let i = 0; i < res.segments.length; i++) {
    const cls = res.recognized[i] ? "" : "tag-bad";
    html += `<th class="num ${cls}">${esc(res.segments[i])}</th>`;
  }
  html += `</tr></thead><tbody>`;
  for (let i = 0; i < res.segments.length; i++) {
    const cls = res.recognized[i] ? "" : "tag-bad";
    html += `<tr><th class="${cls}">${esc(res.segments[i])}</th>`;
    for (let j = 0; j < res.segments.length; j++) {
      const v = grid[i][j];
      const bg = v !== null ? `background: rgba(139, 26, 26, ${(v * 0.22).toFixed(3)})` : "";
      html += `<td class="num" style="${bg}">${v === null ? "—" : (showCov ? fmtPct(v) : fmtNum(v, 3))}</td>`;
    }
    html += `</tr>`;
  }
  html += `</tbody></table></div>`;
  out.innerHTML = html;
}

function exportMatrix(sep, ext) {
  if (!lastMatrixData) return;
  const showCov = $("mat-show-cov").checked && Array.isArray(lastMatrixData.coverage);
  const grid = showCov ? lastMatrixData.coverage : lastMatrixData.matrix;
  const header = ["segment", ...lastMatrixData.segments].join(sep);
  const rows = lastMatrixData.segments.map((s, i) =>
    [s, ...grid[i].map(v => (v === null ? "" : String(v)))].join(sep)
  );
  downloadText(`merkmal-${selectedSystem()}-${showCov ? "coverage" : "distance"}.${ext}`, [header, ...rows].join("\n") + "\n", "text/plain;charset=utf-8");
}

/* ---- 5. Queries & Edits ---------------------------------------------- */

function runQueryMatch() {
  const q = $("q-bundle").value.trim();
  const out = $("q-match-result");
  if (!q) { out.innerHTML = ""; return; }

  let text = q;
  if ($("q-exact").checked) {
    const colsRes = call("merkmal_bundle_columns", ["string"], selectedSystem());
    if (!colsRes.ok) { renderError(out, colsRes); return; }
    const given = new Set(q.split(";").map(p => p.split("=")[0].trim()).filter(Boolean));
    const rest = colsRes.columns.map(c => c.name).filter(c => !given.has(c)).map(c => c + "=0");
    text = [q, ...rest].filter(Boolean).join(";");
  }

  const res = call("merkmal_bundle_matching", ["string", "string", "string"], selectedSystem(), text, selectedWeights());
  if (!res.ok) { renderError(out, res); return; }

  let html = `<div class="kv-label">${res.graphemes.length} matching segments in <code>${esc(selectedSystem())}</code>:</div>`;
  html += `<div class="chip-list">` +
    res.graphemes.slice(0, 200).map(g => `<span class="seg-chip" data-inspect="${esc(g)}">${esc(g)}</span>`).join("") +
    (res.graphemes.length > 200 ? `<span class="kv-label">… (+${res.graphemes.length - 200} more)</span>` : "") +
    `</div>`;
  out.innerHTML = html;
  for (const el of out.querySelectorAll("[data-inspect]")) {
    el.addEventListener("click", () => inspectGrapheme(el.dataset.inspect));
  }
}

function runSegmentEdit() {
  const base = $("q-edit-base").value.trim();
  const edits = $("q-edit-cells").value.trim();
  const out = $("q-edit-result");
  if (!base) { out.innerHTML = ""; return; }

  const bRes = call("merkmal_bundle_from_grapheme", ["string", "string"], selectedSystem(), base);
  if (!bRes.ok) { renderError(out, bRes); return; }

  const merged = { ...bRes.cells };
  if (edits) {
    for (const part of edits.split(";")) {
      const idx = part.indexOf("=");
      if (idx === -1) continue;
      const k = part.slice(0, idx).trim();
      const v = part.slice(idx + 1).trim();
      if (k) merged[k] = v;
    }
  }
  const text = Object.entries(merged).map(([k, v]) => `${k}=${v}`).join(";");
  const mRes = call("merkmal_bundle_matching", ["string", "string", "string"], selectedSystem(), text, selectedWeights());
  if (!mRes.ok) { renderError(out, mRes); return; }

  let html = `<div class="kv-label">Compatible inventory segments (${mRes.graphemes.length}, nearest first):</div>`;
  if (mRes.graphemes.length) {
    html += `<div class="chip-list">` +
      mRes.graphemes.slice(0, 60).map(g => `<span class="seg-chip" data-inspect="${esc(g)}">${esc(g)}</span>`).join("") +
      `</div>`;
  } else {
    html += `<div class="kv-label">No inventory segment matches this exact edited bundle (the bundle itself is still valid for distance comparisons).</div>`;
  }
  out.innerHTML = html;
  for (const el of out.querySelectorAll("[data-inspect]")) {
    el.addEventListener("click", () => inspectGrapheme(el.dataset.inspect));
  }
}

// The maximal cliques of two or more vertices of the graph whose adjacency
// sets are `same`, as sorted index arrays in lexicographic order
// (Bron-Kerbosch), as in Python's _maximal_cliques. "Differs in no column" is
// not transitive when a cell is unknown, so groups are cliques, not components.
function maximalCliques(n, same) {
  const out = [];
  const extend = (clique, candidates, excluded) => {
    if (candidates.length === 0 && excluded.length === 0) {
      if (clique.length > 1) out.push([...clique].sort((a, b) => a - b));
      return;
    }
    for (const v of [...candidates].sort((a, b) => a - b)) {
      extend([...clique, v], candidates.filter(u => same[v].has(u)), excluded.filter(u => same[v].has(u)));
      candidates = candidates.filter(u => u !== v);
      excluded = [...excluded, v];
    }
  };
  extend([], Array.from({ length: n }, (_, i) => i), []);
  out.sort((a, b) => {
    for (let k = 0; k < Math.min(a.length, b.length); k++) if (a[k] !== b[k]) return a[k] - b[k];
    return a.length - b.length;
  });
  return out;
}

function computeMinimalMatrix(order, columns, rows) {
  const pairs = [];
  const same = order.map(() => new Set());
  const differs = (x, y) => x !== "?" && x !== "*" && y !== "?" && y !== "*" && x !== y;
  const colBits = columns.map(() => []);
  for (let i = 0; i < order.length; i++) {
    for (let j = i + 1; j < order.length; j++) {
      let hit = false;
      const rowDiffs = [];
      for (let c = 0; c < columns.length; c++) {
        const d = differs(rows[order[i]][columns[c]], rows[order[j]][columns[c]]);
        rowDiffs.push(d);
        if (d) hit = true;
      }
      if (hit) {
        const pIdx = pairs.length;
        pairs.push([i, j]);
        for (let c = 0; c < columns.length; c++) {
          if (rowDiffs[c]) colBits[c].push(pIdx);
        }
      } else {
        same[i].add(j);
        same[j].add(i);
      }
    }
  }
  const indistinguishable = maximalCliques(order.length, same).map(k => k.map(i => order[i]));
  if (pairs.length === 0) return { columns: [], method: "exact", indistinguishable };

  // Greedy set cover (fast & deterministic; exact for small sets via branch-and-bound up to 20 pairs)
  const covered = new Uint8Array(pairs.length);
  let remaining = pairs.length;
  const chosen = [];
  while (remaining > 0) {
    let bestC = -1;
    let bestGain = 0;
    for (let c = 0; c < columns.length; c++) {
      let gain = 0;
      for (const p of colBits[c]) if (!covered[p]) gain++;
      if (gain > bestGain) { bestGain = gain; bestC = c; }
    }
    if (bestC === -1) break;
    chosen.push(bestC);
    for (const p of colBits[bestC]) {
      if (!covered[p]) { covered[p] = 1; remaining--; }
    }
  }
  chosen.sort((a, b) => a - b);
  return { columns: chosen.map(c => columns[c]), method: "greedy", indistinguishable };
}

function runQuerySet() {
  const segs = Array.from(new Set(splitTokens($("q-set").value)));
  const out = $("q-set-result");
  if (!segs.length) { out.innerHTML = ""; return; }

  const colsRes = call("merkmal_bundle_columns", ["string"], selectedSystem());
  if (!colsRes.ok) { renderError(out, colsRes); return; }
  const cols = colsRes.columns.map(c => c.name);
  const rows = {};
  for (const g of segs) {
    const b = call("merkmal_bundle_from_grapheme", ["string", "string"], selectedSystem(), g);
    if (!b.ok) { renderError(out, b); return; }
    rows[g] = b.cells;
  }

  // Shared single-valued features
  const shared = [];
  for (const col of cols) {
    const first = rows[segs[0]][col];
    if (!first || first === "0" || first === "?" || first === "*" || /[|&]|\.\./.test(first)) continue;
    if (segs.every(g => rows[g][col] === first)) shared.push([col, first]);
  }

  const mm = computeMinimalMatrix(segs, cols, rows);

  let html = `<div class="kv-label">Shared features (${shared.length}):</div><div class="feature-list">` +
    (shared.length ? shared.map(([k, v]) => `<span class="feature-pill">${esc(k)}=${esc(v)}</span>`).join("") : `<span class="kv-label">(none)</span>`) +
    `</div>`;

  html += `<div class="kv-label">Minimal distinguishing matrix (${mm.columns.length} columns):</div>`;
  html += `<table class="data-table"><thead><tr><th>Segment</th>` +
    mm.columns.map(c => `<th>${esc(c)}</th>`).join("") +
    `</tr></thead><tbody>`;
  for (const g of segs) {
    html += `<tr><th>${esc(g)}</th>` +
      mm.columns.map(c => `<td>${esc(rows[g][c])}</td>`).join("") +
      `</tr>`;
  }
  html += `</tbody></table>`;
  if (mm.indistinguishable.length) {
    html += `<div class="kv-label tag-warn">Indistinguishable groups in this system: ${esc(mm.indistinguishable.map(g => g.join(" = ")).join("; "))}</div>`;
  }
  out.innerHTML = html;
}

/* ---- 6. Uncertain & Reconstructions ---------------------------------- */

function resolveBundleInput(baseGrapheme, specText) {
  let merged = {};
  if (baseGrapheme) {
    const b = call("merkmal_bundle_from_grapheme", ["string", "string"], selectedSystem(), baseGrapheme);
    if (!b.ok) return b;
    merged = { ...b.cells };
  }
  if (specText) {
    for (const part of specText.split(";")) {
      const idx = part.indexOf("=");
      if (idx === -1) continue;
      const k = part.slice(0, idx).trim();
      const v = part.slice(idx + 1).trim();
      if (k) merged[k] = v;
    }
  }
  const text = Object.entries(merged).map(([k, v]) => `${k}=${v}`).join(";");
  return call("merkmal_bundle_parse", ["string", "string"], selectedSystem(), text);
}

function runAbstract() {
  const baseA = $("unc-base-a").value.trim();
  const specA = $("unc-spec-a").value.trim();
  const target = $("unc-target").value.trim();
  const out = $("unc-abs-result");
  if (!baseA && !specA) { out.innerHTML = ""; return; }

  const ba = resolveBundleInput(baseA, specA);
  if (!ba.ok) { renderError(out, ba); return; }

  let html = "";
  if (target) {
    const bb = target.includes("=")
      ? call("merkmal_bundle_parse", ["string", "string"], selectedSystem(), target)
      : call("merkmal_bundle_from_grapheme", ["string", "string"], selectedSystem(), target);
    if (!bb.ok) { renderError(out, bb); return; }
    const cmp = call("merkmal_bundle_compare", ["string", "string", "string", "string"], selectedSystem(), ba.text, bb.text, selectedWeights());
    if (!cmp.ok) { renderError(out, cmp); return; }
    html += `<div class="kv-grid">
      <div class="kv-card"><div class="kv-label">Point distance</div><div class="kv-val">${fmtNum(cmp.distance)}</div></div>
      <div class="kv-card"><div class="kv-label">Exact bounds [min, max]</div><div class="kv-val">[${fmtNum(cmp.minimum)}, ${fmtNum(cmp.maximum)}]</div></div>
      <div class="kv-card"><div class="kv-label">Coverage</div><div class="kv-val">${fmtPct(cmp.coverage)}</div></div>
      <div class="kv-card"><div class="kv-label">Comparability</div><div class="kv-val">${esc(cmp.comparability)}</div></div>
    </div>`;
  }

  const m = call("merkmal_bundle_matching", ["string", "string", "string"], selectedSystem(), ba.text, selectedWeights());
  if (m.ok) {
    html += `<div class="kv-label">Compatible graphemes (${m.graphemes.length}):</div><div class="chip-list">` +
      m.graphemes.slice(0, 80).map(g => `<span class="seg-chip" data-inspect="${esc(g)}">${esc(g)}</span>`).join("") +
      `</div>`;
  }
  out.innerHTML = html;
  for (const el of out.querySelectorAll("[data-inspect]")) {
    el.addEventListener("click", () => inspectGrapheme(el.dataset.inspect));
  }
}

function runCandidates() {
  const aList = splitTokens($("cand-a").value);
  const bRaw = $("cand-b").value.trim();
  const out = $("unc-cand-result");
  if (!aList.length || !bRaw) { out.innerHTML = ""; return; }

  const bIsSet = $("cand-b-set").checked ? 1 : 0;
  const bArg = bIsSet ? splitTokens(bRaw).join(",") : bRaw;
  const res = call(
    "merkmal_candidates_compare",
    ["string", "string", "string", "number", "string", "string", "string", "string"],
    selectedSystem(), aList.join(","), bArg, bIsSet,
    selectedWeights(), selectedMissing(), selectedUnknown(), selectedInapp()
  );
  if (!res.ok) { renderError(out, res); return; }

  out.innerHTML = `<div class="kv-grid">
    <div class="kv-card"><div class="kv-label">Minimum</div><div class="kv-val">${fmtNum(res.minimum)} (${esc(res.min_pair[0])}–${esc(res.min_pair[1])})</div></div>
    <div class="kv-card"><div class="kv-label">Maximum</div><div class="kv-val">${fmtNum(res.maximum)} (${esc(res.max_pair[0])}–${esc(res.max_pair[1])})</div></div>
    <div class="kv-card"><div class="kv-label">Mean</div><div class="kv-val">${fmtNum(res.mean)}</div></div>
    <div class="kv-card"><div class="kv-label">Pairs evaluated</div><div class="kv-val">${res.pairs}</div></div>
  </div>`;
}

/* ---- 7. Natural Classes ---------------------------------------------- */

function runNaturalClasses() {
  const segs = splitTokens($("nc-input").value);
  const out = $("nc-result");
  if (!segs.length) { out.innerHTML = ""; return; }

  const res = call("merkmal_natural_classes", ["string", "string"], selectedSystem(), segs.join(","));
  if (!res.ok) { renderError(out, res); return; }

  let html = `<div class="kv-label">${res.segments.length} segments · ${res.class_count} natural classes · Frisch–Pierrehumbert–Broe (2004) similarity:</div>`;
  html += `<div class="matrix-wrap"><table class="data-table"><thead><tr><th></th>` +
    res.segments.map(s => `<th class="num">${esc(s)}</th>`).join("") +
    `</tr></thead><tbody>`;
  for (let i = 0; i < res.segments.length; i++) {
    html += `<tr><th>${esc(res.segments[i])}</th>`;
    for (let j = 0; j < res.segments.length; j++) {
      const v = res.similarity[i][j];
      const sh = res.shared[i][j];
      const bg = v !== null ? `background: rgba(26, 107, 58, ${(v * 0.25).toFixed(3)})` : "";
      html += `<td class="num" style="${bg}" title="${sh} shared classes">${fmtNum(v, 3)}</td>`;
    }
    html += `</tr>`;
  }
  html += `</tbody></table></div>`;

  html += `<details><summary>Inspect natural classes (${res.classes.length}${res.class_count > res.classes.length ? " of " + res.class_count : ""})</summary>`;
  html += `<table class="data-table"><thead><tr><th>Members</th><th>Shared feature atoms</th></tr></thead><tbody>`;
  for (const cls of res.classes) {
    html += `<tr><td>${esc(cls.members.join(" "))}</td><td>${esc(cls.features.join(", "))}</td></tr>`;
  }
  html += `</tbody></table></details>`;
  out.innerHTML = html;
}

/* ---- Custom models & events ------------------------------------------ */

function registerModel() {
  const text = $("model-text").value.trim();
  const status = $("model-status");
  if (!text) return;
  const res = call("merkmal_register_model", ["string"], text);
  if (!res.ok) {
    status.className = "model-status bad";
    status.textContent = (res.error || "error") + (res.detail ? ": " + res.detail : "");
    return;
  }
  if ($("model-persist").checked) saveCustomModel(text);
  status.className = "model-status ok";
  status.textContent = "Registered: " + res.name;
  refreshSystems();
  $("system").value = res.name;
  updateSystemKind();
  refreshFingerprint();
  rerunActiveTab();
}

function bindEvents() {
  const onGlobalChange = () => {
    updateSystemKind();
    refreshFingerprint();
    rerunActiveTab();
  };
  $("system").addEventListener("change", onGlobalChange);
  $("weight-preset").addEventListener("change", onGlobalChange);
  $("missing-policy").addEventListener("change", onGlobalChange);
  $("unknown-policy").addEventListener("change", onGlobalChange);
  $("inapp-policy").addEventListener("change", onGlobalChange);

  $("fp-toggle").addEventListener("click", () => {
    $("fp-panel").hidden = !$("fp-panel").hidden;
  });
  $("fp-copy-digest").addEventListener("click", () => {
    if (currentFingerprint && navigator.clipboard) navigator.clipboard.writeText(currentFingerprint.digest);
  });
  $("fp-copy-payload").addEventListener("click", () => {
    if (currentFingerprint && navigator.clipboard) navigator.clipboard.writeText($("fp-payload").textContent);
  });

  for (const btn of document.querySelectorAll(".tab")) {
    btn.addEventListener("click", () => switchTab(btn.dataset.tab));
  }

  $("feat-grapheme").addEventListener("input", runFeatures);
  $("feat-nonzero").addEventListener("change", runFeatures);

  $("dist-a").addEventListener("input", runCompare);
  $("dist-b").addEventListener("input", runCompare);
  $("dist-c").addEventListener("input", runCompare);
  $("dist-cross-sys").addEventListener("change", runCompare);
  for (const btn of document.querySelectorAll("[data-dist-preset]")) {
    btn.addEventListener("click", () => {
      const [a, b, c] = btn.dataset.distPreset.split(",");
      $("dist-a").value = a || "";
      $("dist-b").value = b || "";
      $("dist-c").value = c || "";
      runCompare();
    });
  }

  $("tok-input").addEventListener("input", runTokenizer);
  $("tok-system").addEventListener("change", runTokenizer);
  $("tok-merge").addEventListener("change", runTokenizer);
  $("tok-chao").addEventListener("click", () => {
    const res = call("merkmal_ascii_chao_digits", ["string"], $("tok-input").value);
    if (res.ok) { $("tok-input").value = res.output; runTokenizer(); }
  });
  $("tok-send-matrix").addEventListener("click", () => {
    $("mat-input").value = lastRecognizedTokens.slice(0, 100).join(" ");
    switchTab("matrix");
  });
  $("tok-send-nc").addEventListener("click", () => {
    $("nc-input").value = lastRecognizedTokens.slice(0, 40).join(" ");
    switchTab("natural");
  });

  $("mat-input").addEventListener("input", runMatrix);
  $("mat-show-cov").addEventListener("change", runMatrix);
  $("mat-tsv").addEventListener("click", () => exportMatrix("\t", "tsv"));
  $("mat-csv").addEventListener("click", () => exportMatrix(",", "csv"));
  for (const btn of document.querySelectorAll("[data-mat-preset]")) {
    btn.addEventListener("click", () => {
      $("mat-input").value = btn.dataset.matPreset;
      runMatrix();
    });
  }

  $("q-bundle").addEventListener("input", runQueryMatch);
  $("q-exact").addEventListener("change", runQueryMatch);
  for (const btn of document.querySelectorAll("[data-q-preset]")) {
    btn.addEventListener("click", () => { $("q-bundle").value = btn.dataset.qPreset; runQueryMatch(); });
  }
  $("q-edit-base").addEventListener("input", runSegmentEdit);
  $("q-edit-cells").addEventListener("input", runSegmentEdit);
  for (const btn of document.querySelectorAll("[data-edit-preset]")) {
    btn.addEventListener("click", () => {
      const [base, cells] = btn.dataset.editPreset.split("|");
      $("q-edit-base").value = base;
      $("q-edit-cells").value = cells;
      runSegmentEdit();
    });
  }
  $("q-set").addEventListener("input", runQuerySet);
  for (const btn of document.querySelectorAll("[data-set-preset]")) {
    btn.addEventListener("click", () => { $("q-set").value = btn.dataset.setPreset; runQuerySet(); });
  }

  $("unc-base-a").addEventListener("input", runAbstract);
  $("unc-spec-a").addEventListener("input", runAbstract);
  $("unc-target").addEventListener("input", runAbstract);
  for (const btn of document.querySelectorAll("[data-abs-preset]")) {
    btn.addEventListener("click", () => {
      const [base, spec, target] = btn.dataset.absPreset.split("|");
      $("unc-base-a").value = base;
      $("unc-spec-a").value = spec;
      $("unc-target").value = target;
      runAbstract();
    });
  }

  $("cand-a").addEventListener("input", runCandidates);
  $("cand-b").addEventListener("input", runCandidates);
  $("cand-b-set").addEventListener("change", runCandidates);
  for (const btn of document.querySelectorAll("[data-cand-preset]")) {
    btn.addEventListener("click", () => {
      const [a, b, isSet] = btn.dataset.candPreset.split("|");
      $("cand-a").value = a;
      $("cand-b").value = b;
      $("cand-b-set").checked = isSet === "1";
      runCandidates();
    });
  }

  $("nc-input").addEventListener("input", runNaturalClasses);
  for (const btn of document.querySelectorAll("[data-nc-preset]")) {
    btn.addEventListener("click", () => { $("nc-input").value = btn.dataset.ncPreset; runNaturalClasses(); });
  }

  $("register-model").addEventListener("click", registerModel);
  $("tpl-categorical").addEventListener("click", () => {
    $("model-text").value =
      "@format_version 1\n@model custom-cat\n@type categorical\n@geometry merkmal-default\n" +
      "grapheme p consonant voiceless bilabial stop\n" +
      "grapheme b consonant voiced bilabial stop\n" +
      "grapheme t consonant voiceless alveolar stop\n";
  });
  $("tpl-valued").addEventListener("click", () => {
    $("model-text").value =
      "@format_version 1\n@model mini-spe\n@type valued\n@geometry merkmal-default\n" +
      "@feature voice Laryngeal\n@feature labial Labial\n@feature coronal Coronal\n" +
      "grapheme p voice=- labial=+ coronal=-\n" +
      "grapheme b voice=+ labial=+ coronal=-\n" +
      "grapheme t voice=- labial=- coronal=+\n";
  });
  $("model-file").addEventListener("change", e => {
    const file = e.target.files && e.target.files[0];
    if (!file) return;
    file.text().then(t => { $("model-text").value = t; });
  });
  $("model-clear-saved").addEventListener("click", () => {
    try { localStorage.removeItem(STORAGE_KEY); } catch (_) {}
    $("model-status").textContent = "Cleared saved models (reload to reset registry).";
  });

  /* Track focused text input for IPA keyboard */
  document.addEventListener("focusin", e => {
    if (e.target && (e.target.tagName === "INPUT" || e.target.tagName === "TEXTAREA")) {
      lastFocusedInput = e.target;
    }
  });
  $("ipa-grid").addEventListener("click", e => {
    const btn = e.target.closest("button");
    if (!btn) return;
    const ch = btn.dataset.char || btn.textContent;
    const target = lastFocusedInput || $("feat-grapheme");
    if (!target || target.disabled) return;
    const start = target.selectionStart || 0;
    const end = target.selectionEnd || 0;
    target.value = target.value.slice(0, start) + ch + target.value.slice(end);
    target.focus();
    target.setSelectionRange(start + ch.length, start + ch.length);
    target.dispatchEvent(new Event("input", { bubbles: true }));
  });

  /* Guide drawer */
  let guideIdx = 0;
  function renderGuide(idx) {
    guideIdx = idx;
    const step = GUIDE_STEPS[idx];
    $("guide-title").textContent = step.title;
    $("guide-body").innerHTML = step.content;
    $("guide-try").hidden = !step.example;
    const stepsEl = $("guide-steps");
    stepsEl.innerHTML = "";
    GUIDE_STEPS.forEach((s, i) => {
      const b = document.createElement("button");
      b.type = "button";
      b.textContent = String(i + 1);
      b.className = i === idx ? "current" : "";
      b.title = s.title;
      b.addEventListener("click", () => renderGuide(i));
      stepsEl.appendChild(b);
    });
  }
  $("guide-open").addEventListener("click", () => {
    renderGuide(guideIdx);
    $("guide").classList.add("open");
  });
  $("guide-close").addEventListener("click", () => $("guide").classList.remove("open"));
  $("guide-try").addEventListener("click", () => {
    const ex = GUIDE_STEPS[guideIdx].example;
    if (!ex) return;
    if (ex.inputs) {
      for (const [id, val] of Object.entries(ex.inputs)) {
        if ($(id)) $(id).value = val;
      }
    }
    switchTab(ex.tab);
    $("guide").classList.remove("open");
  });
}
