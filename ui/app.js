// Rinse UI. All cleaning happens in Rust (/api/run); this file handles the editor,
// highlighting, find & replace, tasks and settings. Edits go through execCommand so the
// browser's own undo/redo keeps working after every tool.
"use strict";

const $ = (id) => document.getElementById(id);
const ta = $("text");
// `rinse serve` (development in a browser) passes the token in the address's #fragment.
if (!window.RINSE_TOKEN) window.RINSE_TOKEN = new URLSearchParams(location.hash.slice(1)).get("token") || "";
const state = { omarchy: null, ops: [], aiTools: [], settings: {}, ranges: [], current: -1, findCount: 0, editing: null, ai: null };

async function api(path, body = {}) {
  const r = await fetch(path, {
    method: "POST",
    headers: { "Content-Type": "application/json", "X-Rinse-Token": window.RINSE_TOKEN },
    body: JSON.stringify(body),
  });
  const j = await r.json();
  if (j.error) throw new Error(j.error);
  return j;
}

// ---------- toast ----------
let toastTimer;
function toast(msg, error = false) {
  const t = $("toast");
  t.textContent = msg;
  t.classList.toggle("error", error);
  t.classList.add("show");
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => t.classList.remove("show"), error ? 4200 : 2200);
}

// ---------- editing (undo-friendly) ----------
// A text box always stores line breaks as \n, so Windows (\r\n) and old-Mac (\r) breaks
// are converted first. Otherwise the check below thought the insert had failed and did it
// a second time: the whole text doubled, or text after a selection vanished (review #3).
const lf = (s) => s.replace(/\r\n?/g, "\n");
function replaceRange(start, end, str) {
  str = lf(str);
  const top = ta.scrollTop;
  const before = ta.value;
  ta.focus();
  ta.setSelectionRange(start, end);
  let ok = false;
  try { ok = document.execCommand(str === "" ? "delete" : "insertText", false, str); } catch { ok = false; }
  // Fall back only if the editing command really didn't change anything.
  if (!ok || (ta.value === before && before.slice(start, end) !== str)) {
    ta.setRangeText(str, start, end, "end");
    ta.dispatchEvent(new Event("input"));
  }
  ta.scrollTop = top;
}

function setText(str) {
  replaceRange(0, ta.value.length, str);
  ta.setSelectionRange(0, 0);
  ta.scrollTop = 0;
}

/** The selection if there is one, otherwise the whole text. */
function target() {
  const [s, e] = [ta.selectionStart, ta.selectionEnd];
  // a selection covering everything (e.g. after Undo) just means "the whole text"
  if (s !== e && !(s === 0 && e === ta.value.length)) return { text: ta.value.slice(s, e), start: s, end: e, selection: true };
  return { text: ta.value, start: 0, end: ta.value.length, selection: false };
}

async function runSteps(steps, label, el) {
  const t = target();
  if (!t.text) return toast("Nothing to clean yet: paste some text first.");
  try {
    const snapshot = ta.value;
    const r = await api("/api/run", { text: t.text, steps });
    if (!r.changed) return toast(`${label}: already clean ✓`);
    // The text changed while the tool ran (typing, or another tool): don't paste the
    // result over the wrong spot (review #9).
    if (ta.value !== snapshot) return toast(`${label}: the text changed while it ran, so nothing was replaced. Try again.`, true);
    replaceRange(t.start, t.end, r.text);
    if (t.selection) ta.setSelectionRange(t.start, t.start + r.text.length);
    if (el) { el.classList.remove("flash"); void el.offsetWidth; el.classList.add("flash"); }
    if (state.settings.copy_after_clean && !t.selection) await copyAll(true);
    toast(`${label} ✓${t.selection ? " (selection)" : ""}${state.settings.copy_after_clean && !t.selection ? " · copied" : ""}`);
  } catch (e) {
    toast(`${label}: ${e.message}`, true);
  }
}
const runOp = (id, el) => runSteps([{ op: id }], state.ops.find((o) => o.id === id)?.label || id, el);

// Paste like any editor: into an empty box it fills it; otherwise it goes in at the cursor
// (or replaces the selected text). It never wipes out what's already there.
async function paste() {
  try {
    let { text } = await api("/api/clip/get");
    if (!text) return toast("The clipboard has no text.");
    const auto = state.settings.auto_clean_on_paste;
    if (auto) text = (await api("/api/run", { text, steps: [{ op: "smart_clean" }] })).text;
    const label = `${auto ? "Pasted and cleaned" : "Pasted"} ${text.length.toLocaleString()} characters`;
    if (!ta.value) {
      setText(text);
      return toast(label);
    }
    const [s, e] = [ta.selectionStart, ta.selectionEnd];
    text = lf(text);
    replaceRange(s, e, text);
    ta.setSelectionRange(s + text.length, s + text.length);
    toast(`${label} ${s === e ? "at the cursor" : "over the selection"} · Ctrl+Z to undo`);
  } catch (e) { toast(`Paste failed: ${e.message}`, true); }
}

async function copyAll(quiet = false) {
  if (!ta.value) return quiet || toast("Nothing to copy.");
  try {
    await api("/api/clip/set", { text: ta.value });
    if (!quiet) toast("Copied to the clipboard ✓");
  } catch (e) { toast(`Copy failed: ${e.message}`, true); }
}

async function rinseClipboard() {
  try {
    const { text } = await api("/api/clip/get");
    if (!text) return toast("The clipboard has no text.");
    const r = await api("/api/run", { text, steps: [{ op: "smart_clean" }] });
    if (!r.changed) return toast("Clipboard was already clean ✓");
    await api("/api/clip/set", { text: r.text });
    toast("Clipboard rinsed ✨ ready to paste anywhere");
  } catch (e) { toast(`Couldn't clean the clipboard: ${e.message}`, true); }
}

// ---------- highlight backdrop: find matches + hidden characters ----------
// The same lists as Rust's ops::is_invisible / is_odd_space, written as escapes so
// they can't be lost in an edit (review #17). Stray joiners are checked separately.
const ZERO = /[\u200B\u200C\u200E\u200F\u2060-\u2064\uFEFF\u00AD\u180E\uFFFC\u202A-\u202E\u2066-\u2069\u061C\u115F\u1160\u3164\uFFA0\u0000-\u0008\u000B-\u001F\u007F-\u009F]/;
const ODD = /[\u00A0\u1680\u2000-\u200A\u202F\u205F\u3000]/;
const EMOJI = /[\u{1F000}-\u{1FAFF}\u{2600}-\u{27BF}\u{2B00}-\u{2BFF}\uFE0F\u{2194}-\u{21FF}\u{2300}-\u{23FF}]/u;
const esc = (s) => s.replace(/[&<>]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;" })[c]);

function renderPlain(str, showHidden) {
  if (!showHidden) return esc(str);
  let out = "";
  const lines = str.split("\n");
  lines.forEach((line, i) => {
    const trail = line.match(/[ \t]+$/);
    const body = trail ? line.slice(0, trail.index) : line;
    const chars = [...body];
    chars.forEach((ch, j) => {
      // A joiner between two emoji belongs to the emoji; anywhere else it's junk.
      const strayJoiner = ch === "\u200D" && !(EMOJI.test(chars[j - 1] || "") && EMOJI.test(chars[j + 1] || ""));
      if (strayJoiner || ZERO.test(ch)) out += `<span class="z">${esc(ch)}</span>`;
      else if (ODD.test(ch)) out += `<span class="sp">${ch}</span>`;
      else if (ch === "\t") out += `<span class="tb">\t</span>`;
      else out += esc(ch);
    });
    if (trail) out += `<span class="tr">${trail[0]}</span>`;
    if (i < lines.length - 1) out += "\n";
  });
  return out;
}

let hlTimer;
function scheduleHighlight() { clearTimeout(hlTimer); hlTimer = setTimeout(renderHighlights, 60); }

// Marking hidden characters is drawn character by character, so it switches off for very
// long text instead of freezing the window on every key (review #16).
const SHOW_HIDDEN_LIMIT = 200000;
function renderHighlights() {
  const tooLong = ta.value.length > SHOW_HIDDEN_LIMIT;
  const show = $("showHidden").checked && !tooLong;
  $("showHidden").parentElement.title = tooLong ? "Too much text to mark hidden characters (over 200,000 characters). Smart Clean still removes them." : "";
  const findOn = !$("findbar").hidden && state.ranges.length;
  const hl = $("highlights");
  if (!show && !findOn) { hl.innerHTML = ""; return; }
  const text = ta.value;
  let html = "", pos = 0;
  if (findOn) {
    state.ranges.forEach(([s, e], i) => {
      if (s < pos) return;
      html += renderPlain(text.slice(pos, s), show);
      html += `<mark${i === state.current ? ' class="current"' : ""}>${renderPlain(text.slice(s, e), show)}</mark>`;
      pos = e;
    });
  }
  html += renderPlain(text.slice(pos), show);
  hl.innerHTML = html + "\n​";
  syncBackdrop();
}

function syncBackdrop() {
  const b = $("backdrop");
  b.style.width = ta.clientWidth + "px";
  b.scrollTop = ta.scrollTop;
}

// ---------- stats ----------
let statTimer;
function scheduleStats() { clearTimeout(statTimer); statTimer = setTimeout(updateStats, 150); }
let statSeq = 0;
async function updateStats() {
  const seq = ++statSeq;
  try {
    const s = await api("/api/stats", { text: ta.value });
    if (seq !== statSeq) return;  // a newer count is on its way (review #9)
    const n = (v, one, many) => `${v.toLocaleString()} ${v === 1 ? one : many}`;
    $("stWords").textContent = n(s.words, "word", "words");
    $("stChars").textContent = n(s.chars, "character", "characters");
    $("stLines").textContent = n(s.lines, "line", "lines");
    $("stParas").textContent = n(s.paragraphs, "paragraph", "paragraphs");
    const m = Math.floor(s.reading_seconds / 60), sec = s.reading_seconds % 60;
    $("stRead").textContent = s.words ? `~${m ? `${m} min ` : ""}${m < 5 ? `${sec} s` : ""} read` : "";
    const badge = $("hiddenBadge");
    badge.hidden = !s.hidden;
    badge.textContent = `⚠ ${n(s.hidden, "hidden character", "hidden characters")}`;
  } catch { /* stats are best-effort */ }
}

// ---------- find & replace ----------
function findQuery() {
  return {
    find: $("findInput").value,
    regex: $("regexToggle").getAttribute("aria-pressed") === "true",
    case: $("caseToggle").getAttribute("aria-pressed") === "true",
    word: $("wordToggle").getAttribute("aria-pressed") === "true",
  };
}

let findTimer, findSeq = 0;
function scheduleFind() { clearTimeout(findTimer); findTimer = setTimeout(runFind, 120); }
async function runFind(keepCurrent = false) {
  const q = findQuery();
  $("findError").hidden = true;
  if ($("findbar").hidden || !q.find) {
    findSeq++;
    state.ranges = []; state.current = -1; state.findCount = 0; state.findSpots = 0;
    $("findCount").textContent = ""; $("findCount").classList.remove("none");
    return renderHighlights();
  }
  const seq = ++findSeq;
  try {
    const r = await api("/api/find", { text: ta.value, ...q });
    if (seq !== findSeq) return;  // a newer search is on its way (review #9)
    state.ranges = r.ranges; state.findCount = r.count; state.findSpots = r.spots || 0;
    if (!keepCurrent || state.current >= state.ranges.length) {
      const caret = ta.selectionStart;
      const i = state.ranges.findIndex(([s]) => s >= caret);
      state.current = state.ranges.length ? (i === -1 ? 0 : i) : -1;
    }
  } catch (e) {
    state.ranges = []; state.current = -1; state.findCount = 0;
    $("findError").textContent = e.message; $("findError").hidden = false;
  }
  updateCount();
  renderHighlights();
}

function updateCount() {
  const c = $("findCount");
  const has = !!$("findInput").value;
  c.classList.toggle("none", has && state.findCount === 0 && !state.findSpots);
  // Empty matches (^, $, .*?) have nothing to highlight, but Replace all still inserts
  // at each spot, so say how many there are (review #12).
  c.textContent = !has ? "" : state.findCount === 0
    ? (state.findSpots ? `${state.findSpots.toLocaleString()} spots · Replace all` : "no matches")
    : `${state.current + 1} of ${state.findCount.toLocaleString()}${state.findCount > state.ranges.length ? "+" : ""}`;
}

function step(dir) {
  if (!state.ranges.length) return;
  state.current = (state.current + dir + state.ranges.length) % state.ranges.length;
  updateCount();
  // Move the "current" mark instead of redrawing every highlight (review #16).
  const marks = $("highlights").querySelectorAll("mark");
  if (marks.length === state.ranges.length) {
    $("highlights").querySelector("mark.current")?.classList.remove("current");
    marks[state.current]?.classList.add("current");
  } else renderHighlights();
  const cur = $("highlights").querySelector("mark.current");
  if (cur) ta.scrollTop = Math.max(0, cur.offsetTop - ta.clientHeight / 3);
  syncBackdrop();
}

async function replaceOne() {
  const range = state.ranges[state.current];
  if (!range) return;
  const [s, e] = range;
  const q = findQuery();
  const snapshot = ta.value;
  try {
    // once: replace just this match, never a second empty match after it (review #12).
    const r = await api("/api/replace", { text: ta.value.slice(s, e), ...q, replace: $("replaceInput").value, once: true });
    if (ta.value !== snapshot) return toast("The text changed, so nothing was replaced. Try again.", true);
    replaceRange(s, e, r.text);
    ta.setSelectionRange(s + r.text.length, s + r.text.length);
    await runFind();
    if (state.ranges.length) step(0);
  } catch (e) { toast(e.message, true); }
}

async function replaceAll() {
  const q = findQuery();
  if (!q.find) return;
  const snapshot = ta.value;
  try {
    const r = await api("/api/replace", { text: ta.value, ...q, replace: $("replaceInput").value });
    if (!r.count) return toast("No matches to replace.");
    if (ta.value !== snapshot) return toast("The text changed, so nothing was replaced. Try again.", true);
    const top = ta.scrollTop;
    replaceRange(0, ta.value.length, r.text);
    ta.scrollTop = top;
    toast(`Replaced ${r.count.toLocaleString()} match${r.count === 1 ? "" : "es"}`);
    runFind();
  } catch (e) { toast(e.message, true); }
}

function openFind(replace = false) {
  $("findbar").hidden = false;
  const sel = ta.value.slice(ta.selectionStart, ta.selectionEnd);
  if (sel && !sel.includes("\n") && sel.length < 200) $("findInput").value = sel;
  const box = replace ? $("replaceInput") : $("findInput");
  box.focus(); box.select();
  runFind();
}
function closeFind() {
  $("findbar").hidden = true; $("patterns").hidden = true;
  state.ranges = []; renderHighlights(); ta.focus();
}

const PATTERNS = [
  ["Tab", "\\t"], ["Line break", "\\n"], ["Blank line", "^[ \\t]*\\n"], ["Leading spaces", "^[ \\t]+"],
  ["Trailing spaces", "[ \\t]+$"], ["Two or more spaces", " {2,}"], ["Start of line", "^"], ["End of line", "$"],
  ["Any text (shortest)", ".*?"], ["Whole word", "\\bword\\b"], ["Digits", "\\d+"], ["Letters", "\\p{L}+"],
  ["Date 2026-11-03", "\\d{4}-\\d{2}-\\d{2}"], ["Date 11/3/2026", "\\d{1,2}/\\d{1,2}/\\d{2,4}"],
  ["Web address", "https?://\\S+"], ["Email address", "[\\w.+-]+@[\\w-]+(\\.[\\w-]+)+"],
  ["US phone", "\\(?\\d{3}\\)?[\\s.-]?\\d{3}[\\s.-]\\d{4}"], ["Capture group → use $1", "(…)"],
];
function buildPatterns() {
  const box = $("patterns");
  box.innerHTML = "";
  for (const [label, pat] of PATTERNS) {
    const b = document.createElement("button");
    b.type = "button"; b.className = "pattern";
    b.innerHTML = `<span>${esc(label)}</span><code>${esc(pat)}</code>`;
    b.onclick = () => {
      const inp = $("findInput");
      const insert = pat === "(…)" ? "()" : pat;
      inp.setRangeText(insert, inp.selectionStart, inp.selectionEnd, "end");
      if (pat === "(…)") inp.setSelectionRange(inp.selectionStart - 1, inp.selectionStart - 1);
      $("regexToggle").setAttribute("aria-pressed", "true");
      box.hidden = true; inp.focus(); runFind();
    };
    box.appendChild(b);
  }
}

// ---------- sidebar ----------
const GROUP_KEY = "rinse.closedGroups";
function closedGroups() { try { return new Set(JSON.parse(localStorage.getItem(GROUP_KEY) || "[]")); } catch { return new Set(); } }
function saveClosed(set) { try { localStorage.setItem(GROUP_KEY, JSON.stringify([...set])); } catch { /* ignore */ } }

function buildTools() {
  const filter = $("toolFilter").value.trim().toLowerCase();
  const box = $("tools");
  box.innerHTML = "";
  const closed = closedGroups();
  const groups = [["My tasks", null], ["AI · offline", "ai"], ...[...new Set(state.ops.map((o) => o.group))].map((g) => [g, state.ops.filter((o) => o.group === g)])];
  for (const [name, items] of groups) {
    const g = document.createElement("div");
    g.className = "group" + (closed.has(name) && !filter ? " closed" : "");
    const head = document.createElement("button");
    head.className = "group-head"; head.type = "button";
    head.innerHTML = `<span class="chev">▾</span>${esc(name)}`;
    head.onclick = (ev) => {
      if (ev.target.classList.contains("add")) return;
      const set = closedGroups();
      set.has(name) ? set.delete(name) : set.add(name);
      saveClosed(set); g.classList.toggle("closed");
    };
    const list = document.createElement("div");
    list.className = "group-items";
    if (items === null) {
      const add = document.createElement("span");
      add.className = "add"; add.title = "New task"; add.textContent = "+";
      add.onclick = () => openTask(null);
      head.appendChild(add);
      const tasks = (state.settings.tasks || []).filter((t) => !filter || t.name.toLowerCase().includes(filter));
      if (!tasks.length && !filter) list.innerHTML = `<div class="empty-note">Chain several tools into one click with +</div>`;
      tasks.forEach((t) => {
        const i = state.settings.tasks.indexOf(t);
        const b = toolButton(t.name, t.steps.map(stepLabel).join(" → "), () => runSteps(t.steps, t.name, b), true);
        const edit = document.createElement("span");
        edit.className = "edit"; edit.textContent = "✎"; edit.title = "Edit task";
        edit.onclick = (ev) => { ev.stopPropagation(); openTask(i); };
        b.appendChild(edit);
        list.appendChild(b);
      });
      if (filter && !tasks.length) continue;
    } else if (items === "ai") {
      const shown = state.aiTools.filter((t) => !filter || `${t.label} ${t.hint} ai`.toLowerCase().includes(filter));
      if (!shown.length) continue;
      shown.forEach((t) => {
        const b = toolButton(t.label, t.hint, () => aiRun(t));
        b.classList.add("ai");
        list.appendChild(b);
      });
    } else {
      const shown = items.filter((o) => !filter || `${o.label} ${o.hint} ${o.group}`.toLowerCase().includes(filter));
      if (!shown.length) continue;
      shown.forEach((o) => { const b = toolButton(o.label, o.hint, () => runOp(o.id, b)); list.appendChild(b); });
    }
    g.append(head, list);
    box.appendChild(g);
  }
}

function toolButton(label, hint, onClick, task = false) {
  const b = document.createElement("button");
  b.type = "button";
  b.className = "tool" + (task ? " task" : "");
  b.title = hint || label;
  b.innerHTML = `<span class="label">${esc(label)}</span>`;
  b.onclick = () => { onClick(); if (window.innerWidth <= 980) document.body.classList.remove("tools-open"); };
  return b;
}

function stepLabel(s) {
  if (s.op === "replace") return `Replace “${s.find || ""}”`;
  const o = state.ops.find((x) => x.id === s.op);
  if (!o) return s.op;
  // "Quote prefixes" alone is ambiguous: say whether it adds, removes or extracts
  return ["Remove", "Add", "Extract"].includes(o.group) ? `${o.group} ${o.label.toLowerCase()}` : o.label;
}

// ---------- task editor ----------
function openTask(index) {
  const task = index === null ? { name: "", steps: [] } : structuredClone(state.settings.tasks[index]);
  state.editing = { index, task };
  $("taskTitle").textContent = index === null ? "New task" : "Edit task";
  $("taskName").value = task.name;
  $("deleteTask").hidden = index === null;
  renderSteps();
  $("taskDialog").showModal();
  $("taskName").focus();
}

function renderSteps() {
  const ol = $("taskSteps");
  ol.innerHTML = "";
  const steps = state.editing.task.steps;
  if (!steps.length) ol.innerHTML = `<li class="empty-note">No steps yet: add some below.</li>`;
  steps.forEach((s, i) => {
    const li = document.createElement("li");
    li.className = "step";
    if (s.op === "replace") {
      const f = document.createElement("div");
      f.className = "replace-fields";
      f.innerHTML = `<input placeholder="Find" aria-label="Find"><input placeholder="Replace with" aria-label="Replace with">
        <div class="flags"><label><input type="checkbox" data-k="regex"> Regex</label><label><input type="checkbox" data-k="case"> Match case</label><label><input type="checkbox" data-k="word"> Whole words</label></div>`;
      const [fi, ri] = f.querySelectorAll("input:not([type])");
      fi.value = s.find || ""; ri.value = s.replace || "";
      fi.oninput = () => (s.find = fi.value); ri.oninput = () => (s.replace = ri.value);
      f.querySelectorAll("[data-k]").forEach((c) => { c.checked = !!s[c.dataset.k]; c.onchange = () => (s[c.dataset.k] = c.checked); });
      li.appendChild(f);
    } else {
      const n = document.createElement("span");
      n.className = "name"; n.textContent = stepLabel(s);
      li.appendChild(n);
    }
    const mk = (txt, title, fn, dis) => { const b = document.createElement("button"); b.type = "button"; b.className = "small ghost icon-btn";
      b.textContent = txt; b.title = title; b.disabled = dis; b.onclick = () => { fn(); renderSteps(); }; return b; };
    li.append(
      mk("↑", "Move up", () => steps.splice(i - 1, 0, steps.splice(i, 1)[0]), i === 0),
      mk("↓", "Move down", () => steps.splice(i + 1, 0, steps.splice(i, 1)[0]), i === steps.length - 1),
      mk("✕", "Remove", () => steps.splice(i, 1), false),
    );
    ol.appendChild(li);
  });
}

function buildStepPicker() {
  const sel = $("stepPicker");
  sel.innerHTML = `<option value="replace">Find & Replace…</option>`;
  for (const g of new Set(state.ops.map((o) => o.group))) {
    const og = document.createElement("optgroup");
    og.label = g;
    state.ops.filter((o) => o.group === g).forEach((o) => og.appendChild(new Option(o.label, o.id)));
    sel.appendChild(og);
  }
  sel.value = "smart_clean";
}

// ---------- AI (local Ollama) ----------
async function aiRun(tool) {
  const t = target();
  if (!t.text.trim()) return toast("Nothing to rewrite yet: paste some text first.");
  state.ai = { tool, target: t, snapshot: ta.value, id: null, result: "", done: false, stopped: false };
  $("aiTitle").textContent = tool.label;
  $("aiBefore").textContent = t.text;
  $("aiAfter").textContent = "";
  $("aiAfter").classList.add("typing");
  $("aiError").hidden = true;
  $("aiKeep").disabled = true;
  $("aiStop").hidden = false;
  aiStatus("Starting…", true);
  $("aiDialog").showModal();
  try {
    const r = await api("/api/ai/start", { tool: tool.id, text: t.text });
    if (!state.ai || state.ai.stopped) { api("/api/ai/cancel", { id: r.id }); return; }
    state.ai.id = r.id;
    aiPoll();
  } catch (e) { aiFail(e.message); }
}

function aiStatus(text, busy) {
  $("aiStatusText").textContent = text;
  $("aiSpinner").classList.toggle("off", !busy);
}

function aiFail(msg) {
  $("aiError").textContent = msg;
  $("aiError").hidden = false;
  $("aiAfter").classList.remove("typing");
  $("aiStop").hidden = true;
  aiStatus("Couldn't finish", false);
}

async function aiPoll() {
  const job = state.ai;
  if (!job || job.stopped || !$("aiDialog").open) return;
  try {
    const p = await api("/api/ai/poll", { id: job.id });
    if (job !== state.ai || job.stopped) return;
    const pane = $("aiAfter");
    const atBottom = pane.scrollTop + pane.clientHeight >= pane.scrollHeight - 30;
    pane.textContent = p.text;
    if (atBottom) pane.scrollTop = pane.scrollHeight;
    if (p.done) {
      job.done = true;
      pane.classList.remove("typing");
      $("aiStop").hidden = true;
      if (p.error) return aiFail(p.error);
      job.result = p.text;
      $("aiKeep").disabled = !p.text.trim();
      aiStatus(p.text.trim() ? "Done: keep it or discard it" : "The model returned nothing", false);
      $("aiKeep").focus();
      return;
    }
    aiStatus(p.status, true);
  } catch (e) { return aiFail(e.message); }
  setTimeout(aiPoll, 350);
}

function aiStop() {
  const job = state.ai;
  if (!job || job.done) return;
  job.stopped = true;
  if (job.id) api("/api/ai/cancel", { id: job.id }).catch(() => {});
  $("aiAfter").classList.remove("typing");
  $("aiStop").hidden = true;
  aiStatus("Stopped", false);
}

function aiClose() {
  aiStop();
  state.ai = null;
  if ($("aiDialog").open) $("aiDialog").close();
}

function aiKeep() {
  const job = state.ai;
  if (!job || !job.done || !job.result) return;
  if (ta.value !== job.snapshot) {
    aiClose();
    return toast("The text changed while the AI was writing, so nothing was replaced.", true);
  }
  const { start, end, selection } = job.target;
  replaceRange(start, end, job.result);
  if (selection) ta.setSelectionRange(start, start + job.result.length);
  aiClose();
  toast(`${job.tool.label} ✓ · Ctrl+Z to undo`);
}

async function fillModelPicker() {
  const sel = $("setModel"), note = $("modelNote");
  const current = state.settings.ai_model || "qwen3:4b-instruct";
  let info = { running: false, models: [] };
  try { info = await api("/api/ai/models"); } catch { /* server not running */ }
  const names = [...new Set([current, ...info.models])];
  sel.innerHTML = "";
  names.forEach((n) => sel.appendChild(new Option(info.running && !info.models.includes(n) ? `${n} (not downloaded)` : n, n)));
  sel.value = current;
  const thinking = (n) => /^qwen3:\d/.test(n) && !n.includes("instruct");
  if (info.running && !info.models.includes(current)) {
    note.innerHTML = `Download it once in a terminal: <code>ollama pull ${esc(current)}</code>`;
  } else if (thinking(current)) {
    note.textContent = "This is a “thinking” model: it reasons before answering, which makes rewrites very slow here. An “instruct” model is much faster.";
  } else {
    note.textContent = info.running ? "Runs on this laptop only. Cloud models are blocked." : "Runs on this laptop only. The AI server starts the first time you use an AI tool.";
  }
}

async function saveSettings(patch) {
  try {
    const r = await api("/api/settings", { patch });
    state.settings = r.settings;
  } catch (e) { toast(`Couldn't save settings: ${e.message}`, true); }
}

// ---------- wiring ----------
function wire() {
  ta.addEventListener("input", () => { scheduleStats(); if (!$("findbar").hidden && $("findInput").value) scheduleFind(); else scheduleHighlight(); });
  ta.addEventListener("scroll", syncBackdrop);
  new ResizeObserver(() => { syncBackdrop(); scheduleHighlight(); }).observe(ta);

  $("pasteBtn").onclick = paste;
  $("cleanBtn").onclick = () => runOp("smart_clean");
  $("compactBtn").onclick = () => runOp("compact");
  $("copyBtn").onclick = () => copyAll();
  $("clipBtn").onclick = rinseClipboard;
  $("undoBtn").onclick = () => { ta.focus(); document.execCommand("undo"); };
  $("redoBtn").onclick = () => { ta.focus(); document.execCommand("redo"); };
  $("clearBtn").onclick = () => { if (ta.value) { setText(""); toast("Cleared · Ctrl+Z brings it back"); } };
  $("findBtn").onclick = () => ($("findbar").hidden ? openFind() : closeFind());
  $("toolsToggle").onclick = () => document.body.classList.toggle("tools-open");
  $("hiddenBadge").onclick = () => runSteps([{ op: "remove_invisible" }, { op: "normalize_spaces" }], "Removed hidden characters");
  $("showHidden").onchange = () => { try { localStorage.setItem("rinse.showHidden", $("showHidden").checked ? "1" : ""); } catch { /* ignore */ } renderHighlights(); };
  $("toolFilter").oninput = buildTools;

  $("findInput").oninput = scheduleFind;
  for (const id of ["caseToggle", "wordToggle", "regexToggle"]) {
    $(id).onclick = () => { const b = $(id); b.setAttribute("aria-pressed", String(b.getAttribute("aria-pressed") !== "true")); runFind(); };
  }
  $("findInput").onkeydown = (e) => { if (e.key === "Enter") { e.preventDefault(); step(e.shiftKey ? -1 : 1); } };
  // stopPropagation: Ctrl+Enter here means Replace all, not also Smart Clean (review #10).
  $("replaceInput").onkeydown = (e) => { if (e.key === "Enter") { e.preventDefault(); e.stopPropagation(); e.ctrlKey ? replaceAll() : replaceOne(); } };
  $("prevMatch").onclick = () => step(-1);
  $("nextMatch").onclick = () => step(1);
  $("replaceOne").onclick = replaceOne;
  $("replaceAll").onclick = replaceAll;
  $("closeFind").onclick = closeFind;
  $("patternsBtn").onclick = () => ($("patterns").hidden = !$("patterns").hidden);

  // task dialog
  $("addStep").onclick = () => {
    const v = $("stepPicker").value;
    state.editing.task.steps.push(v === "replace" ? { op: "replace", find: "", replace: "", regex: false, case: false, word: false } : { op: v });
    renderSteps();
  };
  $("cancelTask").onclick = () => $("taskDialog").close();
  $("taskForm").onsubmit = async (e) => {
    e.preventDefault();
    const { index, task } = state.editing;
    task.name = $("taskName").value.trim();
    if (!task.name) return;
    if (!task.steps.length) return toast("Add at least one step.", true);
    const tasks = [...(state.settings.tasks || [])];
    if (index === null) tasks.push(task); else tasks[index] = task;
    await saveSettings({ tasks });
    $("taskDialog").close(); buildTools();
    toast(`Saved “${task.name}”`);
  };
  $("deleteTask").onclick = async () => {
    const { index, task } = state.editing;
    if (!confirmDelete(task.name)) return;
    const tasks = state.settings.tasks.filter((_, i) => i !== index);
    await saveSettings({ tasks });
    $("taskDialog").close(); buildTools();
    toast(`Deleted “${task.name}”`);
  };

  // settings dialog
  $("settingsBtn").onclick = () => {
    $("setAutoClean").checked = !!state.settings.auto_clean_on_paste;
    $("setCopyAfter").checked = !!state.settings.copy_after_clean;
    $("setTabWidth").value = state.settings.tab_width || 4;
    $("setQuotes").value = state.settings.smart_quotes || "straight";
    // Without Omarchy's theme files, Rinse shows Synthwave, so the picker says so (review #18).
    $("setTheme").value = state.settings.theme === "synthwave" || !state.omarchy ? "synthwave" : "omarchy";
    $("setTheme").disabled = !state.omarchy && state.settings.theme !== "synthwave";
    fillModelPicker();
    $("settingsDialog").showModal();
  };
  $("setAutoClean").onchange = (e) => saveSettings({ auto_clean_on_paste: e.target.checked });
  $("setCopyAfter").onchange = (e) => saveSettings({ copy_after_clean: e.target.checked });
  $("setQuotes").onchange = (e) => saveSettings({ smart_quotes: e.target.value });
  $("setTheme").onchange = async (e) => {
    await saveSettings({ theme: e.target.value });
    applyTheme();
    // The window matches its own background and glass to the choice.
    try { window.webkit.messageHandlers.rinse.postMessage("theme"); } catch { /* browser dev mode */ }
  };
  $("setModel").onchange = async (e) => { await saveSettings({ ai_model: e.target.value }); fillModelPicker(); };
  $("aiStop").onclick = aiStop;
  $("aiDiscard").onclick = aiClose;
  $("aiKeep").onclick = aiKeep;
  $("aiDialog").addEventListener("cancel", (e) => { e.preventDefault(); aiClose(); });
  $("setTabWidth").onchange = (e) => { const v = Math.min(16, Math.max(1, +e.target.value || 4)); saveSettings({ tab_width: v }); ta.style.tabSize = v; };

  // A file or link dropped anywhere but the text box does nothing (it used to replace the
  // whole page and lose the text, review #5). The window also refuses to navigate away.
  window.addEventListener("dragover", (e) => e.preventDefault());
  window.addEventListener("drop", (e) => e.preventDefault());

  // drag & drop a text file
  const wrap = $("editorWrap");
  wrap.addEventListener("dragover", (e) => { if ([...e.dataTransfer.types].includes("Files")) { e.preventDefault(); $("dropHint").hidden = false; } });
  wrap.addEventListener("dragleave", (e) => { if (!wrap.contains(e.relatedTarget)) $("dropHint").hidden = true; });
  wrap.addEventListener("drop", async (e) => {
    $("dropHint").hidden = true;
    const f = e.dataTransfer.files[0];
    if (!f) return;
    e.preventDefault();
    if (f.size > 20e6) return toast("That file is too big (20 MB max).", true);
    e.stopPropagation();
    setText(await f.text());
    toast(`Opened ${f.name}`);
  });

  document.addEventListener("keydown", (e) => {
    const k = e.key.toLowerCase();
    // While a dialog is open, its own fields get the keys, not the editor behind it (review #10).
    if (document.querySelector("dialog[open]")) return;
    if (e.ctrlKey && k === "enter") { e.preventDefault(); runOp("smart_clean"); }
    else if (e.ctrlKey && e.shiftKey && k === "v") { e.preventDefault(); paste(); }
    else if (e.ctrlKey && e.shiftKey && k === "c") { e.preventDefault(); copyAll(); }
    else if (e.ctrlKey && !e.shiftKey && k === "f") { e.preventDefault(); openFind(false); }
    else if (e.ctrlKey && !e.shiftKey && k === "h") { e.preventDefault(); openFind(true); }
    else if (k === "escape") {
      if (!$("patterns").hidden) $("patterns").hidden = true;
      else if (!$("findbar").hidden) closeFind();
      else document.body.classList.remove("tools-open");
    }
  });
  document.addEventListener("click", (e) => {
    if (!$("patterns").hidden && !e.target.closest("#patterns, #patternsBtn")) $("patterns").hidden = true;
  });
}

// ---------- theme: the running Omarchy theme (default) or Rinse's own Synthwave ----------
let themeVars = [];
function applyTheme() {
  const root = document.documentElement, t = state.omarchy;
  themeVars.forEach((k) => root.style.removeProperty(k));
  themeVars = [];
  const follow = t && state.settings.theme !== "synthwave";
  if (follow) for (const [k, v] of Object.entries(t.vars)) { root.style.setProperty(k, v); themeVars.push(k); }
  root.dataset.theme = follow ? "omarchy" : "synthwave";
  if (follow && t.glass) root.dataset.glass = ""; else delete root.dataset.glass;
}
// Called by the window whenever Omarchy switches themes or glass (no polling).
window.rinseTheme = (t) => { state.omarchy = t; applyTheme(); };

// The neon grid only moves while Rinse is in front: an idle or hidden window doesn't
// repaint 60 times a second (review #15).
function syncMotion() {
  document.documentElement.classList.toggle("still", document.hidden || !document.hasFocus());
}
window.addEventListener("focus", syncMotion);
window.addEventListener("blur", syncMotion);
document.addEventListener("visibilitychange", syncMotion);
syncMotion();

// A tiny in-page confirm (browser confirm() dialogs are avoided in the app window).
function confirmDelete(name) {
  const btn = $("deleteTask");
  if (btn.dataset.armed === "1") { btn.dataset.armed = ""; btn.textContent = "Delete"; return true; }
  btn.dataset.armed = "1"; btn.textContent = `Really delete “${name}”?`;
  setTimeout(() => { btn.dataset.armed = ""; btn.textContent = "Delete"; }, 4000);
  return false;
}

async function init() {
  try {
    const r = await api("/api/init");
    state.ops = r.ops; state.aiTools = r.ai_tools || []; state.settings = r.settings; state.omarchy = r.omarchy_theme || null;
    applyTheme();
  } catch (e) { toast(`Rinse couldn't start: ${e.message}`, true); return; }
  try { $("showHidden").checked = localStorage.getItem("rinse.showHidden") === "1"; } catch { /* ignore */ }
  ta.style.tabSize = state.settings.tab_width || 4;
  buildTools(); buildStepPicker(); buildPatterns(); wire(); updateStats();
  ta.focus();
}
init();
