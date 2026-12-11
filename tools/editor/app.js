/* SportDesk Studio – visueller Editor fuer das SportDesk-Display.
   Die Vorschau ist dieselbe Layout-Engine wie auf dem Display (LVGL, als WebAssembly), mit den echten Daten des
   Displays. Gespeichert wird ueber pclink (http://127.0.0.1:47812/api/ed/...), das die Daten prueft und abgleicht. */
"use strict";

const W = 480, H = 272, TOP = 36, NAV = 40;
const $ = (s, el = document) => el.querySelector(s);
const $$ = (s, el = document) => [...el.querySelectorAll(s)];
const esc = s => String(s ?? "").replace(/[&<>"']/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
const ic = hex => hex ? `&#x${hex};` : "";
const TOKENS = ["bg", "panel", "panel2", "panel3", "text", "dim", "accent", "live", "warn", "err", "pin", "fb", "gp", "pc", "claude", "discord", "keys"];
const TOKEN_NAMES = { bg: "Hintergrund", panel: "Fläche", panel2: "Fläche 2", panel3: "Fläche 3", text: "Text", dim: "Text gedämpft", accent: "Akzent", live: "Live / OK", warn: "Warnung", err: "Fehler", pin: "Markiert", fb: "Fußball", gp: "MotoGP", pc: "PC", claude: "Claude", discord: "Discord", keys: "Shortcuts" };
const TAB_INFO = { home: ["f015", "Start"], football: ["f1e3", "Fußball"], motogp: ["f21c", "MotoGP"], pc: ["f108", "PC"], claude: ["f075", "Claude"], keys: ["f11c", "Shortcuts"] };
const PROFILE_INFO = { standalone: ["f1eb", "Ohne PC", "Display läuft allein (kein PC verbunden)"], pc: ["f108", "Jeder PC", "Ein beliebiger PC ist verbunden"], "os:mac": ["f179", "Mac", "Ein Mac ist verbunden"], "os:win": ["f17a", "Windows", "Ein Windows-PC ist verbunden"] };

/* ------------------------------------------------------------------ Zustand */
const S = {
  M: null, api: {}, catalog: null, defs: {}, state: null,
  doc: null, sel: [], undo: [], redo: [], pending: null, pendingTimer: 0, changeNo: 0, savedNo: 0, saving: false,
  zoom: 2, grid: true, snap: true, playing: false, geom: [], dump: null, dumpAge: null, connected: false,
  imgs: new Set(), clip: null, thumbs: {}, loadedFonts: new Set(), lastNotice: 0, hover: null,
};
const prefs = JSON.parse(localStorage.getItem("sd-prefs") || "{}");
const savePrefs = () => localStorage.setItem("sd-prefs", JSON.stringify(prefs));

/* ------------------------------------------------------------------ Server */
async function api(path, body) {
  const opt = body === undefined ? {} : { method: "POST", headers: { "Content-Type": "application/json", "X-SportDesk": "1" }, body: JSON.stringify(body) };
  let r;
  try { r = await fetch("/api/ed/" + path, opt); }
  catch { throw new Error("pclink antwortet nicht – läuft SportDesk Link?"); }
  const ct = r.headers.get("content-type") || "";
  const data = ct.includes("json") ? await r.json() : await r.arrayBuffer();
  if (!r.ok) throw new Error((data && data.error) || `Fehler ${r.status}`);
  return data;
}

function toast(msg, err = false, ms = 3200) {
  const t = $("#toast");
  t.textContent = msg;
  t.className = "toast" + (err ? " err" : "");
  t.hidden = false;
  clearTimeout(toast.t);
  toast.t = setTimeout(() => (t.hidden = true), ms);
}

function modal(html, onReady) {
  $("#modalBox").innerHTML = html;
  $("#modal").hidden = false;
  return new Promise(res => {
    const close = v => { $("#modal").hidden = true; res(v); };
    $("#modal").onclick = e => { if (e.target.id === "modal") close(null); };
    $$("[data-r]", $("#modalBox")).forEach(b => (b.onclick = () => close(b.dataset.r === "ok" ? (onReady ? onReady() : true) : b.dataset.r === "cancel" ? null : b.dataset.r)));
    const inp = $("input", $("#modalBox"));
    if (inp) { inp.focus(); inp.select(); inp.onkeydown = e => { if (e.key === "Enter") close(onReady ? onReady() : true); }; }
  });
}
const ask = (title, text, ok = "OK", danger = false) => modal(`<h3>${esc(title)}</h3><p class="hint">${text}</p><div class="btns"><button class="ghost" data-r="cancel">Abbrechen</button><button class="primary ${danger ? "danger" : ""}" data-r="ok">${esc(ok)}</button></div>`);
const prompt2 = (title, value) => modal(`<h3>${esc(title)}</h3><input id="mIn" value="${esc(value)}" maxlength="40"><div class="btns"><button class="ghost" data-r="cancel">Abbrechen</button><button class="primary" data-r="ok">OK</button></div>`, () => $("#mIn").value.trim());

/* ------------------------------------------------------------------ WebAssembly-Vorschau */
const enc = new TextEncoder();
function heapStr(s) {
  const b = enc.encode(s);
  const p = S.M._malloc(b.length + 1);
  S.M.HEAPU8.set(b, p);
  S.M.HEAPU8[p + b.length] = 0;
  return [p, b.length];
}

async function initPreview() {
  S.M = await SportDeskPreview({ locateFile: f => f });
  const M = S.M, cw = (n, r, a) => M.cwrap(n, r, a);
  S.api = {
    init: cw("pv_init", null, []), tabs: cw("pv_tabs", null, ["string"]), font: cw("pv_font", null, ["string", "number", "number"]),
    image: cw("pv_image", null, ["number", "number", "number", "number"]), load: cw("pv_load", "string", ["number", "number"]),
    editing: cw("pv_editing", null, ["number"]), data: cw("pv_data", null, ["number"]), tick: cw("pv_tick", "number", ["number"]),
    fb: cw("pv_fb", "number", []), catalog: cw("pv_catalog", "string", []), geometry: cw("pv_geometry", "string", []), title: cw("pv_title", null, ["string"]),
  };
  S.api.init();
  S.api.title(" Start");
  S.catalog = JSON.parse(S.api.catalog());
  for (const d of S.catalog.widgets) {
    d.viewList = d.views.split("|").map(v => { const i = v.indexOf(":"); return [v.slice(0, i), v.slice(i + 1)]; });
    d.optSet = new Set(d.opts.split(",").filter(Boolean));
    S.defs[d.type] = d;
  }
}

async function loadFonts() {
  const names = ["FontAwesome"];
  for (const [fam, ws] of Object.entries(S.state.fonts)) for (const w of ws) names.push(`${fam}-${w}`);
  await Promise.all(names.map(async n => {
    try {
      const buf = new Uint8Array(await api(`font/${n}.ttf`));
      const p = S.M._malloc(buf.length);
      S.M.HEAPU8.set(buf, p);
      S.api.font(n, p, buf.length);
      S.M._free(p);
    } catch { /* Schrift fehlt: Engine nimmt Ersatz */ }
  }));
}

function cssFont(fam, weight) {
  if (!fam || fam === "System") return;
  const key = `${fam}-${weight}`;
  if (S.loadedFonts.has(key) || !(S.state.fonts[fam] || []).includes(weight)) return;
  S.loadedFonts.add(key);
  const f = new FontFace(`SD ${fam}`, `url(/api/ed/font/${key}.ttf)`, { weight: { Regular: 400, Medium: 500, Bold: 700 }[weight] || 400 });
  f.load().then(x => document.fonts.add(x)).catch(() => {});
}

function themeOf(id) { return S.state.themes.find(t => t.id === id) || S.state.themes.find(t => t.id === "T_nacht") || S.state.themes[0]; }

function payload(doc) {
  const th = themeOf(doc.theme);
  const d = { ...doc, widgets: doc.widgets.map(w => { const c = { ...w }; delete c.locked; delete c.name; return c; }) };
  if (th) d.themeData = { id: th.id, name: th.name, colors: th.colors, radius: th.radius, font: th.font, reduceMotion: th.reduceMotion };
  return JSON.stringify(d);
}

let renderQueued = false, lastHint = "";
function render() {
  if (renderQueued) return;
  renderQueued = true;
  requestAnimationFrame(() => {
    renderQueued = false;
    if (!S.doc) return;
    const [p, n] = heapStr(payload(S.doc));
    const r = S.api.load(p, n);
    S.M._free(p);
    if (r && r !== lastHint) toast(r, !/ausgelassen|Hinweis/.test(r));
    lastHint = r;
    S.api.tick(performance.now());
    S.geom = JSON.parse(S.api.geometry());
    drawOverlay();
  });
}

function frame() {
  if (S.M) {
    if (S.api.tick(performance.now())) {
      const ptr = S.api.fb();
      const img = new ImageData(new Uint8ClampedArray(S.M.HEAPU8.buffer, ptr, W * H * 4).slice(), W, H);
      $("#cv").getContext("2d").putImageData(img, 0, 0);
    }
  }
  requestAnimationFrame(frame);
}

/* ------------------------------------------------------------------ Echte Daten vom Display */
async function pollData() {
  try {
    const r = await api("data");
    S.connected = r.connected;
    if (r.dump) {
      S.dump = r.dump;
      S.dumpAge = r.age;
      for (const v of Object.values(r.dump.v || {})) {
        const id = v[5];
        if (v[0] === 6 && id && !S.imgs.has(id)) {   // 6 = Bild
          S.imgs.add(id);
          api("image/" + id).then(buf => {
            const dv = new DataView(buf), w = dv.getUint16(0, true), h = dv.getUint16(2, true);
            const px = new Uint8Array(buf, 4);
            const p = S.M._malloc(px.length);
            S.M.HEAPU8.set(px, p);
            S.api.image(id, w, h, p);
            S.M._free(p);
            render();
          }).catch(() => S.imgs.delete(id));
        }
      }
      const [p] = heapStr(JSON.stringify(r.dump));
      S.api.data(p);
      S.M._free(p);
    }
    $("#dataMeta").textContent = r.dump ? `Live-Daten vom Display` : (r.connected ? "warte auf Daten …" : "Display nicht verbunden – Werte zeigen „–“");
  } catch { $("#dataMeta").textContent = "pclink nicht erreichbar"; }
  setTimeout(pollData, document.hidden ? 6000 : 2000);
}

/* ------------------------------------------------------------------ Dokument, Verlauf */
function snapshot() { return JSON.stringify(S.doc); }
function change(fn, opts = {}) {
  if (!S.doc) return;
  if (!S.pending) S.pending = snapshot();
  fn(S.doc);
  S.changeNo++;
  clearTimeout(S.pendingTimer);
  if (opts.group) S.pendingTimer = setTimeout(commit, 700);
  else commit();
  render();
  markDirty();
  if (!opts.keepInspector) renderInspector();
  renderLayers();
}
function commit() {
  if (!S.pending) return;
  if (S.pending !== snapshot()) {
    S.undo.push(S.pending);
    if (S.undo.length > 200) S.undo.shift();
    S.redo = [];
  }
  S.pending = null;
  updUndo();
}
function undo() {
  commit();
  if (!S.undo.length) return;
  S.redo.push(snapshot());
  restore(S.undo.pop());
}
function redo() {
  if (!S.redo.length) return;
  S.undo.push(snapshot());
  restore(S.redo.pop());
}
function restore(js) {
  const rev = S.doc.rev;
  S.doc = JSON.parse(js);
  S.doc.rev = rev;
  S.sel = S.sel.filter(id => byId(id));
  S.changeNo++;
  markDirty(); render(); renderInspector(); renderLayers(); updUndo();
}
function updUndo() { $("#undo").disabled = !S.undo.length && !S.pending; $("#redo").disabled = !S.redo.length; }

function markDirty() {
  $("#dirty").hidden = S.changeNo === S.savedNo;
  $("#dirty").textContent = "nicht gesichert";
  clearTimeout(markDirty.t);
  markDirty.t = setTimeout(save, 1500);   // automatisch sichern (und aufs Display)
}

async function save() {
  clearTimeout(markDirty.t);
  if (!S.doc || S.saving || S.changeNo === S.savedNo) return;
  commit();
  S.saving = true;
  const no = S.changeNo;
  $("#saveBtn").disabled = true;
  $("#dirty").textContent = "sichert …";
  try {
    const r = await api("layout", { layout: S.doc, expectRev: S.doc.rev });
    S.doc.rev = r.rev; S.doc.updated = r.updated; S.doc.by = r.by;
    S.savedNo = no;
    const sum = S.state.layouts.find(l => l.id === r.id);
    if (sum) Object.assign(sum, { name: r.name, rev: r.rev, updated: r.updated, n: r.widgets.length, theme: r.theme });
    delete S.thumbs[r.id];
  } catch (e) {
    if (/inzwischen geändert/.test(e.message)) await conflict(e.message);
    else toast(e.message, true, 6000);
  } finally {
    S.saving = false;
    $("#saveBtn").disabled = false;
    $("#dirty").hidden = S.changeNo === S.savedNo;
    $("#dirty").textContent = "nicht gesichert";
    if (S.changeNo !== S.savedNo && S.savedNo === no) markDirty();
    renderPages();
  }
}

async function conflict(msg) {
  const r = await modal(`<h3>Seite wurde woanders geändert</h3><p class="hint">${esc(msg)}<br>Deine Fassung geht nicht verloren: du kannst sie als Kopie sichern.</p>
    <div class="btns"><button class="ghost" data-r="reload">Andere Fassung laden</button><button class="primary" data-r="copy">Meine als Kopie sichern</button></div>`);
  if (r === "copy") {
    const mine = JSON.parse(snapshot());
    const res = await api("layout/new", { name: (mine.name + " (meine Fassung)").slice(0, 40) });
    mine.id = res.id; mine.rev = res.rev; mine.name = res.name;
    const saved = await api("layout", { layout: mine, expectRev: res.rev });
    await refreshState();
    await openLayout(saved.id);
    toast("Als Kopie gesichert");
  } else if (r === "reload") {
    await openLayout(S.doc.id, true);
  }
}

/* ------------------------------------------------------------------ Hilfen */
const byId = id => S.doc && S.doc.widgets.find(w => w.id === id);
const sels = () => S.sel.map(byId).filter(Boolean);
const geomOf = id => S.geom.find(g => g.id === id);
const offY = () => (S.doc && S.doc.area === "content" ? TOP : 0);
const areaH = () => (S.doc && S.doc.area === "content" ? H - TOP - NAV : H);
const newId = () => "w" + Math.random().toString(16).slice(2, 8);
const isBox = w => w && w.type.startsWith("box.");
const children = id => S.doc.widgets.filter(w => w.in === id).sort((a, b) => (a.z || 0) - (b.z || 0));
const maxZ = () => Math.max(0, ...S.doc.widgets.filter(w => !w.in).map(w => w.z || 0));
function defName(w) { const d = S.defs[w.type]; return w.name || (w.opt && (w.opt.caption || (w.type === "deco.text" && w.opt.text))) || (d ? d.name : w.type); }
function colorCss(c, th) {
  if (!c) return "transparent";
  if (c[0] === "@") return (th || themeOf(S.doc?.theme))?.colors?.[c.slice(1)] || "#888";
  return c;
}

/* ------------------------------------------------------------------ Laden */
async function refreshState() {
  S.state = await api("state");
  renderLibrary(); renderPages(); renderProfiles(); renderThemes(); updateTabs(); renderSync(S.state.sync);
}

async function openLayout(id, force = false) {
  if (S.doc && !force && S.changeNo !== S.savedNo) await save();
  const l = await api("layout/" + id);
  S.doc = l;
  S.sel = []; S.undo = []; S.redo = []; S.pending = null;
  S.changeNo = S.savedNo = 0;
  prefs.last = id; savePrefs();
  $("#docName").textContent = l.name;
  S.grid = prefs.grid ?? true;
  S.snap = l.snap ?? true;
  $("#gridBtn").classList.toggle("on", S.grid);
  $("#snapBtn").classList.toggle("on", S.snap);
  markClean(); render(); renderInspector(); renderLayers(); renderPages(); renderThemes(); updUndo(); drawGrid(); updateTabs();
}
function markClean() { $("#dirty").hidden = true; }

/* ------------------------------------------------------------------ Zoom, Raster */
function setZoom(z) {
  S.zoom = clamp(Math.round(z * 8) / 8, 0.5, 5);
  const sc = $("#screen");
  sc.style.width = W * S.zoom + "px";
  sc.style.height = H * S.zoom + "px";
  $("#zoomVal").textContent = Math.round(S.zoom * 100) + " %";
  sc.classList.toggle("soft", S.zoom % 1 !== 0);   // krumme Zoomstufen glatt statt pixelig
  drawGrid(); drawOverlay();
}
function fitZoom() {
  const st = $("#stage");
  const pad = st.clientWidth < 700 ? 60 : 140;
  setZoom(Math.max(0.5, Math.floor(Math.min((st.clientWidth - pad) / (W + 36), (st.clientHeight - 170) / (H + 36)) * 8) / 8));
}
function drawGrid() {
  const g = $("#grid"), n = (S.doc?.grid || 8) * S.zoom;
  g.classList.toggle("on", S.grid && !S.playing);
  g.style.top = offY() * S.zoom + "px";
  g.style.height = areaH() * S.zoom + "px";
  g.style.bottom = "auto";
  const c = "rgba(255,255,255,.07)", c2 = "rgba(255,255,255,.13)";
  g.style.backgroundImage = `linear-gradient(${c} 1px, transparent 1px), linear-gradient(90deg, ${c} 1px, transparent 1px), linear-gradient(${c2} 1px, transparent 1px), linear-gradient(90deg, ${c2} 1px, transparent 1px)`;
  g.style.backgroundSize = `${n}px ${n}px, ${n}px ${n}px, ${n * 4}px ${n * 4}px, ${n * 4}px ${n * 4}px`;
  $("#screen").classList.toggle("content", S.doc?.area === "content");
}

/* ------------------------------------------------------------------ Auswahl-Overlay */
function drawOverlay(guides = [], tip = null) {
  const ov = $("#overlay"), z = S.zoom;
  ov.innerHTML = "";
  if (!S.doc || S.playing) return;
  const mk = (cls, x, y, w, h) => { const d = document.createElement("div"); d.className = cls; Object.assign(d.style, { left: x * z + "px", top: y * z + "px", width: w * z + "px", height: h * z + "px" }); ov.appendChild(d); return d; };
  if (S.hover && !S.sel.includes(S.hover)) { const g = geomOf(S.hover); if (g) mk("hoverbox", g.x, g.y, g.w, g.h); }
  if (S.dropTarget) { const g = geomOf(S.dropTarget); if (g) mk("hoverbox dropzone", g.x, g.y, g.w, g.h); }
  const multi = S.sel.length > 1;
  for (const id of S.sel) {
    const g = geomOf(id), w = byId(id);
    if (!g || !w) continue;
    const b = mk("selbox" + (multi ? " multi" : ""), g.x, g.y, g.w, g.h);
    if (!multi) {
      const l = document.createElement("div");
      l.className = "lbl";
      l.textContent = `${defName(w)}${w.locked ? " 🔒" : ""}`;
      b.appendChild(l);
      if (!w.locked && !w.in) for (const h of ["nw", "n", "ne", "e", "se", "s", "sw", "w"]) {
        const e = document.createElement("div");
        e.className = "h";
        e.dataset.h = h;
        const px = { n: .5, s: .5, e: 1, w: 0, nw: 0, ne: 1, sw: 0, se: 1 }[h], py = { n: 0, s: 1, e: .5, w: .5, nw: 0, ne: 0, sw: 1, se: 1 }[h];
        Object.assign(e.style, { left: `calc(${px * 100}% - 5px)`, top: `calc(${py * 100}% - 5px)`, cursor: { n: "ns", s: "ns", e: "ew", w: "ew", nw: "nwse", se: "nwse", ne: "nesw", sw: "nesw" }[h] + "-resize" });
        b.appendChild(e);
      }
    }
  }
  for (const g of guides) {
    const d = document.createElement("div");
    d.className = "guide " + g.d;
    if (g.d === "v") Object.assign(d.style, { left: g.p * z + "px", top: 0, height: H * z + "px" });
    else Object.assign(d.style, { top: g.p * z + "px", left: 0, width: W * z + "px" });
    ov.appendChild(d);
  }
  if (tip) { const t = document.createElement("div"); t.className = "size-tip"; t.textContent = tip.t; Object.assign(t.style, { left: tip.x * z + "px", top: tip.y * z + 6 + "px" }); ov.appendChild(t); }
  if (S.band) mk("band", S.band.x, S.band.y, S.band.w, S.band.h);
  $("#emptyHint").hidden = S.doc.widgets.length > 0;
}

function hitTest(px, py) {
  let best = null, bestScore = -1e9;
  for (const g of S.geom) {
    const w = byId(g.id);
    if (!w || w.hidden) continue;
    if (px < g.x || py < g.y || px >= g.x + g.w || py >= g.y + g.h) continue;
    const parent = w.in ? byId(w.in) : null;
    const score = (w.in ? 100000 + (parent?.z || 0) * 10 : 0) + (w.z || 0) * 10 + S.doc.widgets.indexOf(w) / 1000 - (isBox(w) ? 0.5 : 0);
    if (score > bestScore) { bestScore = score; best = w; }
  }
  return best;
}

function screenPt(e) {
  const r = $("#screen").getBoundingClientRect();
  return { x: (e.clientX - r.left) / S.zoom, y: (e.clientY - r.top) / S.zoom };
}

/* Fanglinien: Kanten/Mitten der anderen Widgets und der Flaeche */
function snapMove(box, ids, alt) {
  const guides = [];
  if (!S.snap || alt) return { x: box.x, y: box.y, guides };
  const oy = offY(), T = 5 / S.zoom;
  const vx = [0, W / 2, W], hy = [oy, oy + areaH() / 2, oy + areaH()];
  for (const g of S.geom) {
    const w = byId(g.id);
    if (!w || ids.includes(g.id) || w.in || ids.includes(w.in)) continue;
    vx.push(g.x, g.x + g.w / 2, g.x + g.w);
    hy.push(g.y, g.y + g.h / 2, g.y + g.h);
  }
  let x = box.x, y = box.y, bx = null, by = null;
  for (const [o, f] of [[0, 0], [box.w / 2, .5], [box.w, 1]]) for (const v of vx) { const d = Math.abs(box.x + o - v); if (d < T && (!bx || d < bx.d)) bx = { d, x: v - o, p: v }; }
  for (const [o] of [[0], [box.h / 2], [box.h]]) for (const v of hy) { const d = Math.abs(box.y + o - v); if (d < T && (!by || d < by.d)) by = { d, y: v - o, p: v }; }
  const gs = S.doc.grid || 8;
  if (bx) { x = bx.x; guides.push({ d: "v", p: bx.p }); } else x = Math.round(box.x / gs) * gs;
  if (by) { y = by.y; guides.push({ d: "h", p: by.p }); } else y = oy + Math.round((box.y - oy) / gs) * gs;
  return { x, y, guides };
}

/* ------------------------------------------------------------------ Maus auf der Buehne */
function onPointerDown(e) {
  if (!S.doc || S.playing || e.button !== 0) return;
  const p = screenPt(e), handle = e.target.dataset?.h;
  const ov = $("#overlay");
  ov.setPointerCapture(e.pointerId);
  if (handle) return startResize(e, p, handle);
  const w = hitTest(p.x, p.y);
  if (!w) {
    if (!e.shiftKey) S.sel = [];
    S.band = { x0: p.x, y0: p.y, x: p.x, y: p.y, w: 0, h: 0, base: [...S.sel] };
    drawOverlay(); renderInspector(); renderLayers();
    return;
  }
  if (e.shiftKey || e.metaKey || e.ctrlKey) {
    S.sel = S.sel.includes(w.id) ? S.sel.filter(i => i !== w.id) : [...S.sel, w.id];
    drawOverlay(); renderInspector(); renderLayers();
    return;
  }
  if (!S.sel.includes(w.id)) { S.sel = [w.id]; renderInspector(); renderLayers(); }
  const moving = sels().filter(x => !x.locked);
  if (!moving.length) return drawOverlay();
  S.drag = { kind: "move", p0: p, start: moving.map(x => ({ id: x.id, x: x.x, y: x.y, in: x.in })), moved: false, snap0: snapshot(), alt: e.altKey };
  drawOverlay();
}

function startResize(e, p, h) {
  const w = sels()[0];
  if (!w) return;
  S.drag = { kind: "resize", h, p0: p, w0: { x: w.x, y: w.y, w: w.w, h: w.h }, id: w.id, snap0: snapshot() };
}

function onPointerMove(e) {
  if (!S.doc) return;
  const p = screenPt(e);
  if (S.band) {
    const b = S.band;
    Object.assign(b, { x: Math.min(b.x0, p.x), y: Math.min(b.y0, p.y), w: Math.abs(p.x - b.x0), h: Math.abs(p.y - b.y0) });
    const hit = S.geom.filter(g => { const w = byId(g.id); return w && !w.in && !w.hidden && g.x < b.x + b.w && g.x + g.w > b.x && g.y < b.y + b.h && g.y + g.h > b.y; }).map(g => g.id);
    S.sel = [...new Set([...b.base, ...hit])];
    drawOverlay();
    return;
  }
  const d = S.drag;
  if (!d) {
    const w = hitTest(p.x, p.y);
    const id = w ? w.id : null;
    if (id !== S.hover) { S.hover = id; drawOverlay(); }
    return;
  }
  const dx = p.x - d.p0.x, dy = p.y - d.p0.y;
  if (d.kind === "move") {
    if (!d.moved && Math.hypot(dx, dy) * S.zoom < 3) return;
    d.moved = true;
    const lead = d.start[0], lw = byId(lead.id), lg = geomOf(lead.id) || { w: lw.w, h: lw.h };
    // Kinder eines Containers verlassen ihn beim Ziehen
    const base = lead.in ? { x: (d.g0 ||= geomOf(lead.id) || { x: 0, y: 0 }).x, y: d.g0.y - offY() } : { x: lead.x, y: lead.y };
    const want = { x: base.x + dx, y: base.y + offY() + dy, w: lg.w, h: lg.h };
    const sn = snapMove(want, d.start.map(s => s.id), e.altKey);
    const mx = sn.x - base.x, my = sn.y - offY() - base.y;
    // Ziel-Container suchen (nur fuer ein einzelnes Nicht-Container-Widget)
    S.dropTarget = null;
    if (d.start.length === 1 && !isBox(lw) && !e.altKey) {
      const c = S.geom.find(g => { const w = byId(g.id); return isBox(w) && g.id !== lw.in && p.x >= g.x && p.y >= g.y && p.x < g.x + g.w && p.y < g.y + g.h; });
      if (c) S.dropTarget = c.id;
    }
    for (const s of d.start) {
      const w = byId(s.id);
      if (s.in) { const g = d.g0; w.x = Math.round(g.x + mx); w.y = Math.round(g.y - offY() + my); w.w = g.w; w.h = g.h; delete w.in; w.z = maxZ() + 1; }
      else { w.x = Math.round(s.x + mx); w.y = Math.round(s.y + my); }
    }
    render();
    requestAnimationFrame(() => drawOverlay(sn.guides, { x: lead.in ? d.g0.x + mx : lead.x + mx, y: (lead.in ? d.g0.y : lead.y + offY()) + my + lg.h, t: `${Math.round(lw.x)}, ${Math.round(lw.y)}` }));
  } else if (d.kind === "resize") {
    const w = byId(d.id), w0 = d.w0, def = S.defs[w.type] || { minW: 8, minH: 8 }, gs = S.snap && !e.altKey ? (S.doc.grid || 8) : 1;
    let x = w0.x, y = w0.y, ww = w0.w, hh = w0.h;
    if (d.h.includes("e")) ww = w0.w + dx;
    if (d.h.includes("s")) hh = w0.h + dy;
    if (d.h.includes("w")) { ww = w0.w - dx; x = w0.x + dx; }
    if (d.h.includes("n")) { hh = w0.h - dy; y = w0.y + dy; }
    if (e.shiftKey) { const r = w0.w / w0.h; if (d.h === "n" || d.h === "s") ww = hh * r; else hh = ww / r; }
    const sx = v => Math.round(v / gs) * gs;
    if (d.h.includes("w")) { x = sx(x); ww = w0.x + w0.w - x; } else ww = sx(x + ww) - x;
    if (d.h.includes("n")) { y = sx(y); hh = w0.y + w0.h - y; } else hh = sx(y + hh) - y;
    ww = Math.max(def.minW || 8, ww); hh = Math.max(def.minH || 8, hh);
    if (d.h.includes("w")) x = w0.x + w0.w - ww;
    if (d.h.includes("n")) y = w0.y + w0.h - hh;
    Object.assign(w, { x: Math.round(x), y: Math.round(y), w: Math.round(ww), h: Math.round(hh) });
    render();
    requestAnimationFrame(() => drawOverlay([], { x: w.x, y: w.y + offY() + w.h, t: `${w.w} × ${w.h}` }));
  }
}

function onPointerUp(e) {
  if (S.band) { S.band = null; drawOverlay(); renderInspector(); renderLayers(); return; }
  const d = S.drag;
  S.drag = null;
  if (!d) return;
  if (d.kind === "move" && !d.moved) return drawOverlay();
  if (d.kind === "move" && S.dropTarget) {
    const w = byId(d.start[0].id), c = S.dropTarget;
    w.in = c;
    const sib = children(c).filter(x => x.id !== w.id);
    const cg = geomOf(c), p = screenPt(e), row = byId(c).type === "box.row";
    let idx = sib.findIndex(s => { const g = geomOf(s.id); return g && (row ? p.x < g.x + g.w / 2 : p.y < g.y + g.h / 2); });
    if (idx < 0) idx = sib.length;
    sib.splice(idx, 0, w);
    sib.forEach((s, i) => (s.z = i));
    void cg;
  } else if (d.kind === "move" && d.start.length === 1 && d.start[0].in === undefined) {
    // Reihenfolge in einem Container per Ziehen innerhalb aendern: nicht noetig fuer frei platzierte Widgets
  }
  S.dropTarget = null;
  // Widget ganz ausserhalb? zurueckholen
  for (const w of sels()) {
    if (w.in) continue;
    w.x = clamp(w.x, -w.w + 8, W - 8);
    w.y = clamp(w.y, -w.h + 8, areaH() - 8);
  }
  if (!S.pending) S.pending = d.snap0;
  S.changeNo++;
  commit(); render(); markDirty(); renderInspector(); renderLayers();
}

/* ------------------------------------------------------------------ Widgets anlegen, Befehle */
function addWidget(type, at, into) {
  const d = S.defs[type];
  if (!d || !S.doc) return;
  if (S.doc.widgets.length >= 60) return toast("Höchstens 60 Widgets pro Seite", true);
  const gs = S.doc.grid || 8, ah = areaH();
  let x = at ? at.x - d.w / 2 : (W - d.w) / 2, y = at ? at.y - offY() - d.h / 2 : (ah - d.h) / 2;
  x = clamp(Math.round(x / gs) * gs, 0, Math.max(0, W - d.w));
  y = clamp(Math.round(y / gs) * gs, 0, Math.max(0, ah - d.h));
  const w = { id: newId(), type, view: d.viewList[0][0], x, y, w: d.w, h: d.h, z: maxZ() + 1 };
  if (d.optSet.has("caption")) w.opt = { caption: d.name.replace(/-Last$/, "").slice(0, 40) };
  if (type === "deco.text") w.opt = { text: "Text" };
  if (type === "deco.icon") w.opt = { icon: "f005" };
  if (type === "sc.button" && S.state.shortcuts[0]) w.opt = { shortcut: S.state.shortcuts[0].id };
  if (type === "deco.shape") w.style = { radius: 16 };
  if (into) { w.in = into; w.z = children(into).length; }
  change(doc => doc.widgets.push(w));
  S.sel = [w.id];
  renderInspector(); renderLayers(); drawOverlay();
}

function deleteSel() {
  const ids = new Set(S.sel);
  if (!ids.size) return;
  for (const w of sels()) if (isBox(w)) children(w.id).forEach(c => ids.add(c.id));
  change(doc => { doc.widgets = doc.widgets.filter(w => !ids.has(w.id)); });
  S.sel = [];
  renderInspector(); drawOverlay();
}

function copySel(cut = false) {
  const ws = sels();
  if (!ws.length) return;
  const all = [...ws];
  for (const w of ws) if (isBox(w)) all.push(...children(w.id).filter(c => !ws.includes(c)));
  S.clip = JSON.stringify({ sportdesk: "widgets", widgets: all });
  navigator.clipboard?.writeText(S.clip).catch(() => {});
  if (cut) deleteSel(); else toast(`${all.length} kopiert`);
}

async function paste() {
  let txt = S.clip;
  try { const t = await navigator.clipboard.readText(); if (t && t.includes('"sportdesk":"widgets"')) txt = t; } catch { /* kein Zugriff */ }
  if (!txt) return;
  let data;
  try { data = JSON.parse(txt); } catch { return; }
  if (data.sportdesk !== "widgets" || !Array.isArray(data.widgets)) return;
  const map = {}, out = [];
  for (const w of data.widgets) { if (!S.defs[w.type]) continue; map[w.id] = newId(); }
  for (const w0 of data.widgets) {
    if (!map[w0.id]) continue;
    const w = JSON.parse(JSON.stringify(w0));
    w.id = map[w0.id];
    if (w.in) { if (map[w.in]) w.in = map[w.in]; else if (!byId(w.in)) delete w.in; }
    if (!w.in) { w.x += 16; w.y += 16; w.z = maxZ() + 1 + out.length; }
    out.push(w);
  }
  if (S.doc.widgets.length + out.length > 60) return toast("Höchstens 60 Widgets pro Seite", true);
  change(doc => doc.widgets.push(...out));
  S.sel = out.filter(w => !w.in || !map[Object.keys(map).find(k => map[k] === w.in)]).map(w => w.id);
  renderInspector(); renderLayers(); drawOverlay();
  S.clip = JSON.stringify({ sportdesk: "widgets", widgets: out });
}

function duplicateSel() { copySel(); paste(); }

function nudge(dx, dy) {
  const ws = sels().filter(w => !w.locked && !w.in);
  if (!ws.length) return;
  change(() => ws.forEach(w => { w.x += dx; w.y += dy; }), { group: true });
}

function arrange(dir) {
  const ws = sels().filter(w => !w.in);
  if (!ws.length) return;
  change(() => {
    const top = S.doc.widgets.filter(w => !w.in).sort((a, b) => (a.z || 0) - (b.z || 0));
    for (const w of ws) {
      const i = top.indexOf(w);
      top.splice(i, 1);
      if (dir === "front") top.push(w); else if (dir === "back") top.unshift(w);
      else if (dir === "up") top.splice(Math.min(top.length, i + 1), 0, w);
      else top.splice(Math.max(0, i - 1), 0, w);
    }
    top.forEach((w, i) => (w.z = i));
  });
}

function align(how) {
  const ws = sels().filter(w => !w.in && !w.locked);
  if (!ws.length) return;
  const single = ws.length === 1;
  const L = single ? 0 : Math.min(...ws.map(w => w.x)), R = single ? W : Math.max(...ws.map(w => w.x + w.w));
  const T = single ? 0 : Math.min(...ws.map(w => w.y)), B = single ? areaH() : Math.max(...ws.map(w => w.y + w.h));
  change(() => {
    if (how === "dh" || how === "dv") {
      const k = how === "dh" ? "x" : "y", s = how === "dh" ? "w" : "h";
      const sorted = [...ws].sort((a, b) => a[k] - b[k]);
      if (sorted.length < 3) return;
      const total = sorted.reduce((a, w) => a + w[s], 0), span = (how === "dh" ? R - L : B - T) - total, gap = span / (sorted.length - 1);
      let pos = how === "dh" ? L : T;
      for (const w of sorted) { w[k] = Math.round(pos); pos += w[s] + gap; }
      return;
    }
    for (const w of ws) {
      if (how === "l") w.x = L; if (how === "r") w.x = R - w.w; if (how === "c") w.x = Math.round((L + R - w.w) / 2);
      if (how === "t") w.y = T; if (how === "b") w.y = B - w.h; if (how === "m") w.y = Math.round((T + B - w.h) / 2);
    }
  });
}

function groupSel(kind = "box.row") {
  const ws = sels().filter(w => !w.in && !isBox(w));
  if (ws.length < 2) return toast("Mindestens zwei Widgets auswählen");
  const L = Math.min(...ws.map(w => w.x)), T = Math.min(...ws.map(w => w.y));
  const R = Math.max(...ws.map(w => w.x + w.w)), B = Math.max(...ws.map(w => w.y + w.h));
  const horiz = (R - L) >= (B - T);
  const c = { id: newId(), type: horiz ? "box.row" : "box.col", view: horiz ? "row" : "col", x: L, y: T, w: R - L, h: B - T, z: maxZ() + 1, opt: { gap: 8, justify: "between", cross: "center" } };
  void kind;
  change(doc => {
    doc.widgets.push(c);
    ws.sort((a, b) => horiz ? a.x - b.x : a.y - b.y).forEach((w, i) => { w.in = c.id; w.z = i; });
  });
  S.sel = [c.id];
  renderInspector();
}

function ungroupSel() {
  const c = sels().find(isBox);
  if (!c) return;
  change(doc => {
    for (const k of children(c.id)) { const g = geomOf(k.id); delete k.in; if (g) { k.x = g.x; k.y = g.y - offY(); k.w = g.w; k.h = g.h; } k.z = maxZ() + 1; }
    doc.widgets = doc.widgets.filter(w => w.id !== c.id);
  });
  S.sel = [];
  renderInspector();
}

/* ------------------------------------------------------------------ Bibliothek */
function renderLibrary() {
  const q = ($("#libSearch").value || "").toLowerCase();
  const cats = {};
  for (const d of S.catalog.widgets) {
    if (q && !(`${d.name} ${d.desc} ${d.cat}`.toLowerCase().includes(q))) continue;
    (cats[d.cat] ||= []).push(d);
  }
  const live = S.dump?.v || {};
  $("#library").innerHTML = Object.entries(cats).map(([c, ds]) => `<div class="cat"><span>${esc(c)}</span><span>${ds.length}</span></div>` + ds.map(d => {
    let src = { device: "Display", pc: "braucht PC-Verbindung", wifi: "braucht WLAN" }[d.src] || "";
    let off = false;
    if (d.key && S.dump && !live[d.key] && d.src !== "device") { src += " · gerade keine Daten"; off = true; }
    if (d.dtype === "static" || d.dtype === "container") src = d.dtype === "container" ? "ordnet Widgets an" : "Gestaltung";
    const col = { PC: "pc", Claude: "claude", "Fußball": "fb", MotoGP: "gp", Medien: "live", Shortcuts: "keys", System: "accent" }[d.cat];
    return `<div class="wcard" draggable="true" data-type="${d.type}" title="${esc(d.desc)}">
      <div class="ic" style="color:${col ? colorCss("@" + col) : "var(--text)"}">${ic(d.icon)}</div>
      <div><div class="nm">${esc(d.name)}</div><div class="ds">${esc(d.desc)}</div><div class="src ${off ? "off" : ""}">${esc(src)}</div></div>
      <button class="add" title="Hinzufügen">&#xf067;</button></div>`;
  }).join("")).join("") || `<p class="hint">Nichts gefunden.</p>`;
}

/* ------------------------------------------------------------------ Ebenen */
function renderLayers() {
  if (!S.doc) return;
  const row = (w, child) => `<div class="layer ${child ? "child" : ""} ${S.sel.includes(w.id) ? "sel" : ""}" draggable="true" data-id="${w.id}">
      <span class="ic">${ic(S.defs[w.type]?.icon || "f128")}</span><span class="nm">${esc(defName(w))}</span>
      <button data-a="hide" class="${w.hidden ? "on" : ""}" title="${w.hidden ? "Einblenden" : "Ausblenden"}">${w.hidden ? "&#xf070;" : "&#xf06e;"}</button>
      <button data-a="lock" class="${w.locked ? "on" : ""}" title="${w.locked ? "Entsperren" : "Sperren"}">${w.locked ? "&#xf023;" : "&#xf3c1;"}</button></div>`;
  const top = S.doc.widgets.filter(w => !w.in).sort((a, b) => (b.z || 0) - (a.z || 0));
  $("#layers").innerHTML = top.map(w => row(w) + (isBox(w) ? children(w.id).map(c => row(c, true)).join("") : "")).join("") || `<p class="hint">Noch keine Widgets.</p>`;
}

/* ------------------------------------------------------------------ Seiten */
async function makeThumb(l) {
  const key = l.id + ":" + l.rev;
  if (S.thumbs[l.id]?.key === key) return S.thumbs[l.id].url;
  const full = l.id === S.doc?.id ? S.doc : await api("layout/" + l.id);
  const [p, n] = heapStr(payload(full));
  S.api.load(p, n);
  S.M._free(p);
  S.api.tick(performance.now());
  const ptr = S.api.fb();
  const c = document.createElement("canvas");
  c.width = W; c.height = H;
  c.getContext("2d").putImageData(new ImageData(new Uint8ClampedArray(S.M.HEAPU8.buffer, ptr, W * H * 4).slice(), W, H), 0, 0);
  const url = c.toDataURL("image/png");
  S.thumbs[l.id] = { key, url };
  return url;
}

let thumbBusy = false;
async function renderPages() {
  if (!S.state || !S.doc) return;
  const prof = S.state.profiles.map || {};
  const usedBy = id => Object.entries(prof).filter(([, e]) => e.id === id).map(([k]) => profLabel(k));
  const ls = [...S.state.layouts].sort((a, b) => a.name.localeCompare(b.name, "de"));
  $("#pages").innerHTML = ls.map(l => `<div class="page ${l.id === S.doc.id ? "cur" : ""}" data-id="${l.id}">
      <img data-thumb="${l.id}" alt="" src="${S.thumbs[l.id]?.url || ""}">
      <div class="meta"><div><b>${esc(l.name)}</b><br><small>${l.n} Widgets · ${esc(themeOf(l.theme)?.name || "")}</small></div>
      <div class="pa"><button data-a="rename" title="Umbenennen">&#xf304;</button><button data-a="dup" title="Duplizieren">&#xf0c5;</button><button data-a="export" title="Exportieren">&#xf56e;</button><button data-a="del" title="Löschen">&#xf1f8;</button></div></div>
      <div style="display:flex;gap:4px;flex-wrap:wrap;margin-top:6px">${usedBy(l.id).map(u => `<span class="badge on">${esc(u)}</span>`).join("") || `<span class="badge">in keinem Profil</span>`}</div></div>`).join("");
  if (thumbBusy || $("[data-panel=pages]").hidden) return;
  thumbBusy = true;
  try {
    for (const l of ls) {
      if (S.thumbs[l.id]?.key === l.id + ":" + l.rev) continue;
      const url = await makeThumb(l).catch(() => "");
      const img = $(`[data-thumb="${l.id}"]`);
      if (img) img.src = url;
    }
  } finally { thumbBusy = false; render(); }
}

function profLabel(k) {
  if (PROFILE_INFO[k]) return PROFILE_INFO[k][1];
  if (k.startsWith("pc:")) return k.slice(3);
  return k;
}

/* ------------------------------------------------------------------ Profile */
function profileKeys() {
  const ks = ["standalone", "pc", "os:mac", "os:win", "pc:" + S.state.pc];
  for (const k of Object.keys(S.state.profiles.map || {})) if (!ks.includes(k)) ks.push(k);
  for (const k of Object.keys(S.state.profiles.tabs || {})) if (!ks.includes(k)) ks.push(k);
  return ks;
}

function resolvedTabs(ctxKeys) {
  const t = S.state.profiles.tabs || {};
  for (const k of ctxKeys) if (t[k]?.length) return t[k];
  return ["home", "football", "motogp", "pc", "claude", "keys"];
}

function renderProfiles() {
  const P = S.state.profiles, ls = [...S.state.layouts].sort((a, b) => a.name.localeCompare(b.name, "de"));
  $("#profiles").innerHTML = profileKeys().map(k => {
    const info = PROFILE_INFO[k] || ["f108", k.slice(3), k.slice(3) === S.state.pc ? "Genau dieser PC ist verbunden" : "Dieser PC ist verbunden"];
    const e = P.map?.[k] || {}, tabs = P.tabs?.[k] || [], own = tabs.length > 0;
    const shown = own ? tabs : resolvedTabs(k === "standalone" ? ["standalone"] : [k, "pc", "standalone"]);
    const chips = [...shown, ...S.state.tabs.filter(t => !shown.includes(t))].map(t => `<span class="tabchip ${shown.includes(t) ? "" : "off"}" draggable="${own}" data-tab="${t}" data-k="${esc(k)}"><span class="fa">${ic(TAB_INFO[t][0])}</span>${TAB_INFO[t][1]}</span>`).join("");
    return `<div class="prof" data-k="${esc(k)}"><div class="ph"><b><span class="fa">${ic(info[0])}</span>${esc(info[1])}</b><small>${esc(info[2])}</small></div>
      <select data-a="layout"><option value="">${k === "standalone" ? "– keine Start-Seite –" : "wie allgemeineres Profil"}</option>${ls.map(l => `<option value="${l.id}" ${e.id === l.id ? "selected" : ""}>${esc(l.name)}</option>`).join("")}</select>
      <label class="row" style="grid-template-columns:auto 1fr;margin:8px 0 0"><input type="checkbox" data-a="own" ${own ? "checked" : ""}><span class="hint" style="margin:0">Eigene Tabs &amp; Reihenfolge</span></label>
      <div class="tabchips">${chips}</div>${e.by ? `<p class="note">zuletzt geändert auf ${esc(e.by)}</p>` : ""}</div>`;
  }).join("") + `<p class="note">Das Display wählt automatisch: genau dieser PC → Mac/Windows → jeder PC → ohne PC. Tabs ohne „eigene“ Einstellung übernehmen die des allgemeineren Profils.</p>`;
}

async function saveProfiles(fn) {
  const p = JSON.parse(JSON.stringify(S.state.profiles));
  fn(p);
  try {
    S.state.profiles = await api("profiles", { profiles: p });
    renderProfiles(); renderPages(); updateTabs();
  } catch (e) { toast(e.message, true); }
}

function updateTabs() {
  if (!S.state || !S.api.tabs) return;
  const tabs = resolvedTabs(S.connected ? ["pc:" + S.state.pc, "os:" + S.state.os, "pc", "standalone"] : ["standalone"]);
  S.api.tabs(tabs.join(","));
}

/* ------------------------------------------------------------------ Themes */
function renderThemes() {
  if (!S.state || !S.doc) return;
  const open = renderThemes.open;
  $("#themes").innerHTML = S.state.themes.map(t => `<div class="theme ${t.id === S.doc.theme ? "cur" : ""} ${open === t.id ? "open" : ""}" data-id="${t.id}">
     <div class="th"><b>${esc(t.name)}</b><div class="tb">
       ${t.id === S.doc.theme ? `<span class="badge on">aktiv</span>` : `<button data-a="use" title="Für diese Seite verwenden">&#xf00c;</button>`}
       <button data-a="edit" title="Bearbeiten">&#xf1fc;</button><button data-a="dup" title="Duplizieren">&#xf0c5;</button>
       ${t.id === "T_nacht" ? "" : `<button data-a="del" title="Löschen">&#xf1f8;</button>`}</div></div>
     <div class="sw">${["bg", "panel", "panel2", "text", "accent", "live", "warn", "err"].map(k => `<i style="background:${t.colors[k] || "#000"}"></i>`).join("")}</div>
     <small class="note">${esc(t.font)} · Rundung ${t.radius}${t.reduceMotion ? " · wenig Bewegung" : ""}</small>
     <div class="edit">
       <div class="row"><label>Name</label><input data-t="name" value="${esc(t.name)}" maxlength="30"></div>
       <div class="tokgrid">${TOKENS.map(k => `<div class="tok" data-tok="${k}"><i style="background:${t.colors[k] || "#000"}"></i>${TOKEN_NAMES[k]}</div>`).join("")}</div>
       <div class="row" style="margin-top:10px"><label>Schrift</label><select data-t="font">${["Montserrat", "System", ...Object.keys(S.state.fonts).filter(f => f !== "Montserrat")].map(f => `<option ${f === t.font ? "selected" : ""}>${f}</option>`).join("")}</select></div>
       <div class="row"><label>Rundung</label><div class="slider"><input type="range" min="0" max="40" data-t="radius" value="${t.radius}"><input type="number" min="0" max="60" data-t="radius" value="${t.radius}"></div></div>
       <label class="row" style="grid-template-columns:auto 1fr"><input type="checkbox" data-t="reduceMotion" ${t.reduceMotion ? "checked" : ""}><span>Weniger Bewegung (Animationen aus)</span></label>
     </div></div>`).join("");
}

let themeSaveT = 0;
function editTheme(id, fn) {
  const t = S.state.themes.find(x => x.id === id);
  if (!t) return;
  fn(t);
  render();
  clearTimeout(themeSaveT);
  themeSaveT = setTimeout(async () => {
    try { Object.assign(t, await api("theme", { theme: t })); } catch (e) { toast(e.message, true); }
  }, 600);
}

/* ------------------------------------------------------------------ Farbwaehler */
const hex2rgb = h => { h = h.replace("#", ""); if (h.length === 3) h = [...h].map(c => c + c).join(""); const n = parseInt(h, 16); return [n >> 16 & 255, n >> 8 & 255, n & 255]; };
const rgb2hex = (r, g, b) => "#" + [r, g, b].map(v => clamp(Math.round(v), 0, 255).toString(16).padStart(2, "0")).join("").toUpperCase();
function rgb2hsv(r, g, b) { r /= 255; g /= 255; b /= 255; const mx = Math.max(r, g, b), mn = Math.min(r, g, b), d = mx - mn; let h = 0; if (d) h = mx === r ? ((g - b) / d) % 6 : mx === g ? (b - r) / d + 2 : (r - g) / d + 4; return [(h * 60 + 360) % 360, mx ? d / mx : 0, mx]; }
function hsv2rgb(h, s, v) { const f = n => { const k = (n + h / 60) % 6; return v - v * s * Math.max(0, Math.min(k, 4 - k, 1)); }; return [f(5) * 255, f(3) * 255, f(1) * 255]; }

function colorPicker(anchor, value, onPick, { tokens = true, allowNone = true } = {}) {
  const pop = $("#colorPop");
  const th = themeOf(S.doc?.theme);
  let hex = value && value[0] === "#" ? value : (value ? colorCss(value) : "#3A8DFF");
  if (hex.length === 4) hex = rgb2hex(...hex2rgb(hex));
  let [h, s, v] = rgb2hsv(...hex2rgb(hex));
  const pal = S.state.palettes || [];
  pop.innerHTML = `<div class="cp-sv"><div class="k"></div></div><div class="cp-hue"><div class="k"></div></div>
    <div class="cp-in"><input data-c="hex" maxlength="7"><input data-c="r" type="number" min="0" max="255"><input data-c="g" type="number" min="0" max="255"><input data-c="b" type="number" min="0" max="255"></div>
    <div class="cp-lbl"><span>HEX</span><span>R</span><span>G</span><span>B</span></div>
    ${tokens ? `<div class="cp-head"><span>Theme-Farben</span><span>passen sich dem Theme an</span></div><div class="cp-sw">${TOKENS.map(k => `<button class="tok" data-tok="${k}" title="${TOKEN_NAMES[k]}" style="background:${th.colors[k]}"></button>`).join("")}</div>` : ""}
    <div class="cp-head"><span>Eigene Palette</span></div><div class="cp-sw">${pal.map(c => `<button data-hex="${c}" title="${c} (Rechtsklick: entfernen)" style="background:${c}"></button>`).join("")}<button class="add" data-a="add" title="Aktuelle Farbe merken">&#xf067;</button></div>
    <div class="cp-foot">${allowNone ? `<button class="ghost" data-a="none">Standard</button>` : "<span></span>"}<button class="primary" data-a="ok">Fertig</button></div>`;
  pop.hidden = false;
  const r = anchor.getBoundingClientRect();
  pop.style.left = clamp(r.left - 270, 8, innerWidth - 280) + "px";
  pop.style.top = clamp(r.top - 40, 8, innerHeight - pop.offsetHeight - 8) + "px";
  const sv = $(".cp-sv", pop), hue = $(".cp-hue", pop);
  const upd = (from) => {
    const rgb = hsv2rgb(h, s, v);
    hex = rgb2hex(...rgb);
    sv.style.background = `linear-gradient(to top, #000, transparent), linear-gradient(to right, #fff, hsl(${h} 100% 50%))`;
    Object.assign($(".k", sv).style, { left: s * 100 + "%", top: (1 - v) * 100 + "%", background: hex });
    Object.assign($(".k", hue).style, { left: h / 360 * 100 + "%", background: `hsl(${h} 100% 50%)` });
    if (from !== "hex") $("[data-c=hex]", pop).value = hex;
    if (from !== "rgb") { const [R, G, B] = hex2rgb(hex); $("[data-c=r]", pop).value = R; $("[data-c=g]", pop).value = G; $("[data-c=b]", pop).value = B; }
    if (from) onPick(hex, true);
  };
  const drag = (el, fn) => {
    el.onpointerdown = e => { el.setPointerCapture(e.pointerId); fn(e); el.onpointermove = fn; };
    el.onpointerup = () => { el.onpointermove = null; onPick(hex, false); };
  };
  drag(sv, e => { const b = sv.getBoundingClientRect(); s = clamp((e.clientX - b.left) / b.width, 0, 1); v = 1 - clamp((e.clientY - b.top) / b.height, 0, 1); upd("sv"); });
  drag(hue, e => { const b = hue.getBoundingClientRect(); h = clamp((e.clientX - b.left) / b.width, 0, 1) * 359.9; upd("hue"); });
  $("[data-c=hex]", pop).oninput = e => { const t = e.target.value.trim(); if (/^#?[0-9a-f]{6}$/i.test(t)) { [h, s, v] = rgb2hsv(...hex2rgb(t)); upd("hex"); } };
  $$("[data-c=r],[data-c=g],[data-c=b]", pop).forEach(i => (i.oninput = () => { const c = ["r", "g", "b"].map(k => +$(`[data-c=${k}]`, pop).value || 0); [h, s, v] = rgb2hsv(...c); upd("rgb"); }));
  pop.onclick = async e => {
    const b = e.target.closest("button");
    if (!b) return;
    if (b.dataset.tok) { onPick("@" + b.dataset.tok, false); return closePop(); }
    if (b.dataset.hex) { [h, s, v] = rgb2hsv(...hex2rgb(b.dataset.hex)); upd("pal"); onPick(hex, false); return; }
    if (b.dataset.a === "none") { onPick(null, false); return closePop(); }
    if (b.dataset.a === "ok") { onPick(hex, false); return closePop(); }
    if (b.dataset.a === "add") { S.state.palettes = await api("palettes", { colors: [...pal.filter(c => c !== hex), hex] }); colorPicker(anchor, hex, onPick, { tokens, allowNone }); }
  };
  pop.oncontextmenu = async e => {
    const b = e.target.closest("[data-hex]");
    if (!b) return;
    e.preventDefault();
    S.state.palettes = await api("palettes", { colors: pal.filter(c => c !== b.dataset.hex) });
    colorPicker(anchor, hex, onPick, { tokens, allowNone });
  };
  upd();
}
function closePop() { $("#colorPop").hidden = true; }

/* ------------------------------------------------------------------ Inspektor */
const VIEW_ICONS = { number: "f292", bar: "f7a5", ring: "f1ce", graph: "f201", labeled: "f031", card: "f2bb", compact: "f0c9", dot: "f111", text: "f031", list: "f03a", buttons: "f04b", button: "f0c8", icon: "f005", rect: "f0c8", circle: "f111", line: "f068", row: "f337", col: "f338", hm: "f017", hms: "f017", hm_date: "f073", long: "f073", short: "f073", weekday: "f073", cover: "f03e", title_artist: "f001", title: "f001", countdown: "f2f2" };

function get(o, path) { return path.split(".").reduce((a, k) => (a == null ? undefined : a[k]), o); }
function setPath(o, path, v) {
  const ks = path.split("."), last = ks.pop();
  let cur = o;
  for (const k of ks) cur = cur[k] ||= {};
  if (v === null || v === undefined || v === "") delete cur[last]; else cur[last] = v;
  if (ks.length && !Object.keys(cur).length) delete o[ks[0]];
}

const num = (path, label, val, min, max, step = 1) => `<div class="num"><span data-scrub="${path}">${label}</span><input type="number" data-p="${path}" value="${val ?? ""}" min="${min}" max="${max}" step="${step}"></div>`;
const slider = (path, val, min, max, def, unit = "") => `<div class="slider"><input type="range" data-p="${path}" min="${min}" max="${max}" value="${val ?? def}"><input type="number" data-p="${path}" min="${min}" max="${max}" value="${val ?? ""}" placeholder="${def === 0 && unit === "auto" ? "Auto" : def}"></div>`;
const seg = (path, val, opts, fa = false) => `<div class="seg">${opts.map(([v, l, t]) => `<button class="${fa ? "fa" : ""} ${String(val ?? opts[0][0]) === String(v) ? "on" : ""}" data-p="${path}" data-v="${v}" title="${esc(t || l)}">${fa ? ic(l) : esc(l)}</button>`).join("")}</div>`;
const colorBtn = (path, val, label) => `<button class="colorbtn" data-color="${path}"><i><b style="background:${colorCss(val)}"></b></i><span>${val ? (val[0] === "@" ? TOKEN_NAMES[val.slice(1)] || val : val.toUpperCase()) : esc(label || "Standard")}</span><em>&#xf107;</em></button>`;
const sec = (id, title, body, closed) => `<div class="sec ${(prefs.closed || {})[id] ?? closed ? "closed" : ""}" data-sec="${id}"><h4>${title}</h4>${body}</div>`;

function fontSection(w, which) {
  const st = w.style || {}, two = which === 2;
  const fk = "style.font", wk = two ? "style.weight2" : "style.weight", sk = two ? "style.size2" : "style.size";
  const fam = st.font || "", fams = Object.keys(S.state.fonts);
  const thFont = themeOf(S.doc.theme).font;
  const weights = fam === "System" ? [] : (S.state.fonts[fam || thFont] || ["Medium", "Bold"]);
  const wt = st[two ? "weight2" : "weight"] || (two ? "Medium" : "Bold");
  cssFont(fam || thFont, wt);
  let h = "";
  if (!two) h += `<div class="row"><label>Schrift</label><select data-p="${fk}"><option value="">Theme (${esc(thFont)})</option><option ${fam === "System" ? "selected" : ""}>System</option>${fams.map(f => `<option ${f === fam ? "selected" : ""}>${f}</option>`).join("")}</select></div>`;
  if (weights.length) h += `<div class="row"><label>${two ? "Stärke Titel" : "Stärke"}</label>${seg(wk, wt, weights.map(x => [x, { Regular: "Normal", Medium: "Mittel", Bold: "Fett" }[x]]))}</div>`;
  h += `<div class="row"><label>${two ? "Größe Titel" : "Größe"}</label>${slider(sk, st[two ? "size2" : "size"], 0, two ? 60 : 140, 0, "auto")}</div>`;
  if (!two) {
    const f = fam === "System" ? "system-ui" : `"SD ${fam || thFont}"`;
    h += `<div class="fontprev" style="font-family:${f};font-weight:${{ Regular: 400, Medium: 500, Bold: 700 }[wt] || 700}">Bayern 2 : 1 · 12:45</div>`;
  }
  return h;
}

function renderInspector() {
  const body = $("#inspBody"), empty = $("#inspEmpty");
  if (!S.doc) return;
  const ws = sels();
  if (!ws.length) { body.hidden = true; empty.hidden = false; renderPageProps(); return; }
  empty.hidden = true; body.hidden = false;
  const focus = document.activeElement?.dataset?.p;
  if (ws.length > 1) {
    body.innerHTML = `<div class="insp-title"><div class="ic">&#xf0c5;</div><b>${ws.length} Widgets</b></div>` +
      sec("align", "Ausrichten", alignTools(true)) +
      sec("box", "Fläche", boxSection(ws[0])) + sec("anim", "Animation", animSection(ws[0])) +
      `<div class="insp-actions"><button class="ghost" data-cmd="group"><span class="fa">&#xf337;</span> Gruppieren</button><button class="ghost" data-cmd="dup"><span class="fa">&#xf0c5;</span> Duplizieren</button><button class="ghost danger" data-cmd="del"><span class="fa">&#xf1f8;</span> Löschen</button></div>`;
    return;
  }
  const w = ws[0], d = S.defs[w.type];
  if (!d) { body.innerHTML = `<p class="hint" style="padding:14px">Unbekannter Widget-Typ ${esc(w.type)} – wird am Display übersprungen.</p>`; return; }
  const o = d.optSet, st = w.style || {}, op = w.opt || {};
  let h = `<div class="insp-title"><div class="ic">${ic(d.icon)}</div><input data-p="name" value="${esc(w.name || "")}" placeholder="${esc(d.name)}" maxlength="40"></div>`;
  // Daten
  if (d.key || d.src === "device") {
    const v = S.dump?.v?.[d.key + (w.type === "pc.disk" ? (op.index || 0) : "")] || S.dump?.v?.[d.key];
    // Typen wie lay_data.h: 1 Zahl, 2 Prozent, 3 Text, 4 Ja/Nein, 5 Verlauf, 6 Bild
    const val = !v ? null : v[0] === 2 ? Math.round(v[1]) + " %" : v[0] === 1 ? v[1].toLocaleString("de-DE", { maximumFractionDigits: 1 }) + (v[3] ? " " + v[3] : "")
      : v[0] === 4 ? (v[1] ? "ja" : "nein") + (v[3] ? ` (${v[3]})` : "") : v[0] === 5 ? `${(v[6] || []).length} Messpunkte` : v[0] === 6 ? "Bild" : (v[3] || "") + (v[4] ? " · " + v[4] : "");
    h += sec("data", "Daten", `<p class="note">${esc(d.desc)}</p><div class="row"><label>Quelle</label><span>${{ device: "Display selbst", pc: "PC über USB", wifi: "Internet (WLAN)" }[d.src]}</span></div>
      ${d.key ? `<div class="row"><label>Jetzt</label><span>${val != null ? esc(String(val)) : `<span class="note warn">keine Daten – zeigt „–“</span>`}</span></div>` : ""}`);
  }
  // Darstellung
  if (d.viewList.length > 1) h += sec("view", "Darstellung", `<div class="views">${d.viewList.map(([id, l]) => `<button class="${(w.view || d.viewList[0][0]) === id ? "on" : ""}" data-p="view" data-v="${id}"><span class="fa" style="font-size:16px;display:block;margin-bottom:4px">${ic(VIEW_ICONS[id] || "f0c8")}</span>${esc(l)}</button>`).join("")}</div>`);
  // Position
  const conts = S.doc.widgets.filter(x => isBox(x) && x.id !== w.id);
  h += sec("pos", "Position & Größe", (w.in ? `<p class="note">Liegt im Container „${esc(defName(byId(w.in)))}“ – Position ergibt sich aus der Anordnung.</p>
      <label class="row" style="grid-template-columns:auto 1fr"><input type="checkbox" data-p="opt.grow" ${op.grow ? "checked" : ""}><span>Restlichen Platz füllen</span></label>` :
    `<div class="pair">${num("x", "X", w.x, -480, 960)}${num("y", "Y", w.y, -272, 544)}</div><div class="pair" style="margin-top:8px">${num("w", "B", w.w, d.minW, 960)}${num("h", "H", w.h, d.minH, 544)}</div>`) +
    `<div class="row" style="margin-top:8px"><label>Container</label><select data-p="in"><option value="">– frei platziert –</option>${conts.map(c => `<option value="${c.id}" ${w.in === c.id ? "selected" : ""}>${esc(defName(c))}</option>`).join("")}</select></div>` +
    (w.in ? "" : alignTools(false)) +
    `<div class="row"><label>Ebene</label><div class="seg"><button class="fa" data-cmd="back" title="Ganz nach hinten">&#xf338;</button><button class="fa" data-cmd="down" title="Nach hinten">&#xf107;</button><button class="fa" data-cmd="up" title="Nach vorne">&#xf106;</button><button class="fa" data-cmd="front" title="Ganz nach vorne">&#xf337;</button></div></div>` +
    `<div class="row"><label>Status</label><div class="seg"><button class="${w.hidden ? "on" : ""}" data-p="hidden" data-v="${w.hidden ? "" : "1"}">${w.hidden ? "Ausgeblendet" : "Sichtbar"}</button><button class="${w.locked ? "on" : ""}" data-p="locked" data-v="${w.locked ? "" : "1"}">${w.locked ? "Gesperrt" : "Frei"}</button></div></div>`);
  // Inhalt
  let c = "";
  if (o.has("caption")) c += `<div class="row"><label>Titel</label><input data-p="opt.caption" value="${esc(op.caption || "")}" maxlength="40" placeholder="(ohne)"></div>`;
  if (o.has("text")) c += `<div class="row full"><textarea data-p="opt.text" rows="2" maxlength="200">${esc(op.text || "")}</textarea></div>`;
  if (o.has("index")) c += `<div class="row"><label>Laufwerk</label>${seg("opt.index", op.index || 0, [[0, "1"], [1, "2"], [2, "3"], [3, "4"]])}</div>`;
  if (o.has("count")) c += `<div class="row"><label>Einträge</label>${slider("opt.count", op.count, 1, 8, 3)}</div>`;
  if (o.has("shortcut")) c += `<div class="row"><label>Shortcut</label><select data-p="opt.shortcut"><option value="">– wählen –</option>${S.state.shortcuts.map(s => `<option value="${esc(s.id)}" ${op.shortcut === s.id ? "selected" : ""}>${esc(s.name)}</option>`).join("")}</select></div>${S.state.shortcuts.length ? "" : `<p class="note warn">Noch keine Shortcuts angelegt (SportDesk Shortcuts-App).</p>`}`;
  if (o.has("icon")) c += `<div class="row full"><div class="icongrid">${S.state.icons.map(x => `<button class="${op.icon === x ? "on" : ""}" data-p="opt.icon" data-v="${x}">${ic(x)}</button>`).join("")}</div></div>`;
  if (o.has("flex")) c += `<div class="row"><label>Verteilung</label>${seg("opt.justify", op.justify || "start", [["start", "f036", "Anfang"], ["center", "f037", "Mitte"], ["end", "f038", "Ende"], ["between", "f035", "Verteilt"], ["evenly", "f034", "Gleichmäßig"]], true)}</div>
      <div class="row"><label>Quer</label>${seg("opt.cross", op.cross || "center", [["start", "Anfang"], ["center", "Mitte"], ["end", "Ende"]])}</div>
      <div class="row"><label>Abstand</label>${slider("opt.gap", op.gap, 0, 40, 8)}</div>
      <div class="insp-actions" style="padding:0"><button class="ghost" data-cmd="ungroup"><span class="fa">&#xf127;</span> Auflösen</button></div>`;
  if (c) h += sec("content", "Inhalt", c);
  // Schrift
  if (o.has("font")) {
    let t = fontSection(w, 1);
    if (o.has("font2")) t += `<div style="height:8px"></div>` + fontSection(w, 2);
    if (o.has("align")) t += `<div class="row"><label>Ausrichtung</label>${seg("style.align", st.align || "center", [["left", "f036", "Links"], ["center", "f037", "Mitte"], ["right", "f038", "Rechts"]], true)}</div>`;
    t += `<div class="row"><label>Zeichenabst.</label>${slider("style.ls", st.ls, -5, 30, 0)}</div>
      <div class="row"><label>Zeilenabst.</label>${slider("style.lh", st.lh, -10, 40, 0)}</div>
      <div class="row"><label>Schreibung</label>${seg("style.case", st.case || "none", [["none", "Aa"], ["upper", "AA"], ["lower", "aa"]])}</div>
      <div class="row"><label>Textschatten</label><div class="pair"><div class="seg"><button class="${st.tshadow ? "" : "on"}" data-p="style.tshadow" data-v="">Aus</button><button class="${st.tshadow ? "on" : ""}" data-p="style.tshadow" data-v="1">An</button></div>${st.tshadow ? colorBtn("style.tsColor", st.tsColor, "Schwarz") : ""}</div></div>`;
    h += sec("font", "Schrift", t);
  }
  // Farben
  let col = "";
  if (o.has("color")) col += `<div class="row"><label>Text</label>${colorBtn("style.color", st.color, "Theme-Text")}</div>`;
  if (o.has("color2")) col += `<div class="row"><label>Titel</label>${colorBtn("style.color2", st.color2, "Theme gedämpft")}</div>`;
  if (o.has("accent")) col += `<div class="row"><label>Akzent</label>${colorBtn("style.accent", st.accent, "Theme-Akzent")}</div>`;
  if (o.has("track")) col += `<div class="row"><label>Spur</label>${colorBtn("style.track", st.track, "Theme-Fläche 2")}</div>`;
  if (col) h += sec("colors", "Farben", col + (["claude.h5", "claude.d7"].includes(w.type) ? `<p class="note">Limits färben sich ab 70 % gelb und ab 90 % rot – unabhängig vom Akzent.</p>` : ""));
  if (o.has("box")) h += sec("box", "Fläche", boxSection(w));
  if (o.has("anim")) h += sec("anim", "Animation", animSection(w), true);
  h += `<div class="insp-actions"><button class="ghost" data-cmd="dup"><span class="fa">&#xf0c5;</span> Duplizieren</button><button class="ghost danger" data-cmd="del"><span class="fa">&#xf1f8;</span> Löschen</button></div>`;
  body.innerHTML = h;
  if (focus) { const el = $(`[data-p="${focus}"]`, body); if (el && el.tagName !== "BUTTON") el.focus(); }
}

function alignTools(multi) {
  return `<div class="row"><label>${multi ? "Ausrichten" : "Am Bildschirm"}</label><div class="seg">${[["l", "f036", "Links"], ["c", "f037", "Mitte"], ["r", "f038", "Rechts"], ["t", "f106", "Oben"], ["m", "f2d2", "Mitte vertikal"], ["b", "f107", "Unten"]].map(([v, i, t]) => `<button class="fa" data-align="${v}" title="${t}">${ic(i)}</button>`).join("")}</div></div>` +
    (multi ? `<div class="row"><label>Verteilen</label><div class="seg"><button data-align="dh">Waagerecht</button><button data-align="dv">Senkrecht</button></div></div>` : "");
}

function boxSection(w) {
  const st = w.style || {};
  return `<div class="row"><label>Hintergrund</label>${colorBtn("style.bg", st.bg, "keiner")}</div>
    <div class="row"><label>Verlauf zu</label><div class="pair">${colorBtn("style.bg2", st.bg2, "kein")}${st.bg2 ? seg("style.grad", st.grad || "ver", [["ver", "f063", "Senkrecht"], ["hor", "f061", "Waagerecht"]], true) : ""}</div></div>
    <div class="row"><label>Deckkraft</label>${slider("style.bgOpa", st.bgOpa, 0, 100, st.bg ? 100 : 0)}</div>
    <div class="row"><label>Rundung</label>${slider("style.radius", st.radius, 0, 80, themeOf(S.doc.theme).radius)}</div>
    <div class="row"><label>Innenabst.</label>${slider("style.pad", st.pad, 0, 40, 0)}</div>
    <div class="row"><label>Rahmen</label><div class="pair">${slider("style.bw", st.bw, 0, 12, 0)}</div></div>
    ${st.bw ? `<div class="row"><label>Rahmenfarbe</label>${colorBtn("style.bc", st.bc, "Fläche 3")}</div><div class="row"><label>Rahmen-Deckk.</label>${slider("style.bcOpa", st.bcOpa, 0, 100, 100)}</div>` : ""}
    <div class="row"><label>Schatten</label>${slider("style.shadow", st.shadow, 0, 30, 0)}</div>
    ${st.shadow ? `<div class="row"><label>Schattenfarbe</label>${colorBtn("style.sc", st.sc, "Schwarz")}</div><div class="row"><label>Versatz</label><div class="pair">${num("style.sox", "X", st.sox ?? 0, -20, 20)}${num("style.soy", "Y", st.soy ?? 4, -20, 20)}</div></div><div class="row"><label>Schatten-Deckk.</label>${slider("style.sOpa", st.sOpa, 0, 100, 50)}</div>` : ""}
    <div class="row"><label>Deckkraft gesamt</label>${slider("style.opa", st.opa, 0, 100, 100)}</div>
    <p class="note">Schatten kosten am Display Rechenzeit – sparsam verwenden.</p>`;
}

const EASE = { linear: t => t, in: t => t * t * t, out: t => 1 - (1 - t) ** 3, inout: t => t < .5 ? 4 * t * t * t : 1 - (-2 * t + 2) ** 3 / 2, overshoot: t => 1 + 2.70158 * (t - 1) ** 3 + 1.70158 * (t - 1) ** 2, bounce: t => { const n = 7.5625, d = 2.75; if (t < 1 / d) return n * t * t; if (t < 2 / d) return n * (t -= 1.5 / d) * t + .75; if (t < 2.5 / d) return n * (t -= 2.25 / d) * t + .9375; return n * (t -= 2.625 / d) * t + .984375; } };
function curveSvg(e) {
  const f = EASE[e] || EASE.out, pts = [];
  for (let i = 0; i <= 40; i++) { const t = i / 40; pts.push(`${(t * 200).toFixed(1)},${(40 - f(t) * 30).toFixed(1)}`); }
  return `<svg class="curve" viewBox="0 -6 200 50" preserveAspectRatio="none"><polyline points="${pts.join(" ")}" fill="none" stroke="var(--accent)" stroke-width="2"/></svg>`;
}
function animSection(w) {
  const a = w.anim || {}, d = S.defs[w.type], numbers = d?.optSet.has("number");
  const chips = (path, list, val) => `<div class="chips">${list.map(([v, l]) => `<button class="chip ${(val || "none") === v ? "on" : ""}" data-p="${path}" data-v="${v === "none" ? "" : v}">${l}</button>`).join("")}</div>`;
  return `<div class="row full"><label>Erscheinen</label>${chips("anim.enter", [["none", "Keine"], ["fade", "Einblenden"], ["slide_up", "Von unten"], ["slide_down", "Von oben"], ["slide_left", "Von rechts"], ["slide_right", "Von links"], ["scale", "Wachsen"], ["bounce", "Hüpfen"], ["flip", "Aufklappen"]], a.enter)}</div>
    ${a.enter ? `<div class="row"><label>Dauer</label>${slider("anim.ms", a.ms, 0, 3000, 400)}</div><div class="row"><label>Verzögerung</label>${slider("anim.delay", a.delay, 0, 3000, 0)}</div>
    <div class="row full"><label>Verlauf</label>${seg("anim.ease", a.ease || "out", [["linear", "Linear"], ["in", "Rein"], ["out", "Raus"], ["inout", "Beides"], ["overshoot", "Über"], ["bounce", "Feder"]])}${curveSvg(a.ease || "out")}</div>` : ""}
    <div class="row full"><label>Verschwinden (beim Seitenwechsel)</label>${chips("anim.exit", [["none", "Keine"], ["fade", "Ausblenden"], ["slide_down", "Nach unten"], ["scale", "Schrumpfen"]], a.exit)}</div>
    <div class="row full"><label>Dauerhaft</label>${chips("anim.loop", [["none", "Keine"], ["pulse", "Pulsieren"], ["blink", "Blinken"], ["float", "Schweben"]], a.loop)}</div>
    ${a.loop ? `<div class="row"><label>Takt (ms)</label>${slider("anim.loopMs", a.loopMs, 200, 6000, 1600)}</div><div class="row"><label>Stärke</label>${slider("anim.intensity", a.intensity, 10, 200, 100)}</div>` : ""}
    ${numbers ? `<div class="row full"><label>Zahlen</label>${chips("anim.number", [["none", "Springen"], ["smooth", "Hochzählen"]], a.number)}</div>${a.number === "smooth" ? `<div class="row"><label>Zähldauer</label>${slider("anim.numMs", a.numMs, 0, 3000, 600)}</div>` : ""}` : ""}
    <div class="row full"><label>Bei Änderung</label>${chips("anim.change", [["none", "Nichts"], ["flash", "Aufblitzen"], ["pulse", "Pulsieren"]], a.change)}</div>
    <button class="ghost" data-cmd="play" style="width:100%;justify-content:center"><span class="fa">&#xf04b;</span> Abspielen</button>
    ${themeOf(S.doc.theme).reduceMotion ? `<p class="note warn">Das Theme hat „Weniger Bewegung“ an – am Display laufen keine Animationen.</p>` : ""}`;
}

function renderPageProps() {
  const d = S.doc, bg = d.bg || {};
  $("#pageProps").innerHTML = sec("page", "Seite", `<div class="row"><label>Name</label><input data-pp="name" value="${esc(d.name)}" maxlength="40"></div>
    <div class="row"><label>Fläche</label>${seg("area", d.area, [["content", "Zwischen den Leisten"], ["full", "Ganzer Bildschirm"]]).replace(/data-p=/g, "data-pp=")}</div>
    <p class="note">${d.area === "full" ? "Die Seite deckt Kopf- und Tab-Leiste ab. Zum Verlassen lange auf das Display drücken." : "Kopf- und Tab-Leiste des Displays bleiben sichtbar (schraffiert)."}</p>
    <div class="row"><label>Theme</label><select data-pp="theme">${S.state.themes.map(t => `<option value="${t.id}" ${t.id === d.theme ? "selected" : ""}>${esc(t.name)}</option>`).join("")}</select></div>
    <div class="row"><label>Hintergrund</label>${colorBtn("bg.color", bg.color, "Theme").replace("data-color", "data-pcolor")}</div>
    <div class="row"><label>Verlauf zu</label><div class="pair">${colorBtn("bg.color2", bg.color2, "kein").replace("data-color", "data-pcolor")}${bg.color2 ? seg("bg.dir", bg.dir || "ver", [["ver", "f063", "Senkrecht"], ["hor", "f061", "Waagerecht"]], true).replace(/data-p=/g, "data-pp=") : ""}</div></div>
    <div class="row"><label>Raster</label>${seg("grid", d.grid || 8, [[4, "4"], [8, "8"], [10, "10"], [16, "16"], [20, "20"]]).replace(/data-p=/g, "data-pp=")}</div>
    <p class="note">Version ${d.rev}${d.by ? ` · zuletzt gesichert auf ${esc(d.by)}` : ""}</p>`);
}

/* ------------------------------------------------------------------ Eingaben im Inspektor */
function coerce(path, raw, el) {
  if (["hidden", "locked", "style.tshadow", "opt.grow"].includes(path)) return el?.type === "checkbox" ? el.checked || null : raw ? true : null;
  if (raw === "" || raw == null) return null;
  if (el && (el.type === "number" || el.type === "range")) return Number(raw);
  if (/^(opt\.(index|count|gap)|x|y|w|h)$/.test(path)) return Number(raw);
  return raw;
}

function applyProp(path, value, group) {
  const ws = sels();
  if (path === "in") {
    const w = ws[0];
    change(() => {
      if (value) { const g = geomOf(w.id); w.in = value; w.z = children(value).length; void g; }
      else { const g = geomOf(w.id); delete w.in; if (g) { w.x = g.x; w.y = g.y - offY(); w.w = g.w; w.h = g.h; } w.z = maxZ() + 1; }
    });
    return;
  }
  change(() => {
    for (const w of ws) {
      if (path === "w" || path === "h") value = Math.max(S.defs[w.type]?.[path === "w" ? "minW" : "minH"] || 1, value || 1);
      setPath(w, path, value);
    }
  }, { group, keepInspector: group });
}

function bindInspector() {
  const root = $("aside.right");
  root.addEventListener("input", e => {
    const el = e.target;
    if (el.dataset.p) {
      const v = coerce(el.dataset.p, el.type === "checkbox" ? el.checked : el.value, el);
      $$(`[data-p="${el.dataset.p}"]`, root).forEach(o => { if (o !== el && (o.type === "range" || o.type === "number")) o.value = v ?? ""; });
      applyProp(el.dataset.p, v, true);
    } else if (el.dataset.pp) {
      pageProp(el.dataset.pp, el.value, true);
    }
  });
  root.addEventListener("change", e => {
    const el = e.target;
    if (el.dataset.p) { commit(); if (el.tagName === "SELECT" || el.type === "checkbox") renderInspector(); }
    if (el.dataset.pp) { commit(); if (el.tagName === "SELECT") pageProp(el.dataset.pp, el.value); }
  });
  root.addEventListener("click", e => {
    const b = e.target.closest("button, h4");
    if (!b) return;
    if (b.tagName === "H4") {
      const s = b.parentElement;
      s.classList.toggle("closed");
      (prefs.closed ||= {})[s.dataset.sec] = s.classList.contains("closed");
      return savePrefs();
    }
    if (b.dataset.p && "v" in b.dataset) { applyProp(b.dataset.p, coerce(b.dataset.p, b.dataset.v)); return; }
    if (b.dataset.pp && "v" in b.dataset) { pageProp(b.dataset.pp, b.dataset.v); return; }
    if (b.dataset.align) return align(b.dataset.align);
    if (b.dataset.color) {
      const path = b.dataset.color, cur = get(sels()[0], path);
      return colorPicker(b, cur, (c, live) => applyProp(path, c, live));
    }
    if (b.dataset.pcolor) {
      const path = b.dataset.pcolor;
      return colorPicker(b, get(S.doc, path), (c, live) => change(doc => setPath(doc, path, c), { group: live, keepInspector: live }));
    }
    const cmd = b.dataset.cmd;
    if (cmd === "del") deleteSel(); else if (cmd === "dup") duplicateSel(); else if (cmd === "group") groupSel(); else if (cmd === "ungroup") ungroupSel();
    else if (cmd === "play") play(); else if (["front", "back", "up", "down"].includes(cmd)) arrange(cmd);
  });
  // Ziehen an der Beschriftung eines Zahlenfelds aendert den Wert
  root.addEventListener("pointerdown", e => {
    const s = e.target.dataset?.scrub;
    if (!s) return;
    const inp = e.target.nextElementSibling, x0 = e.clientX, v0 = Number(inp.value) || 0;
    e.target.setPointerCapture(e.pointerId);
    e.target.onpointermove = ev => { inp.value = Math.round(v0 + (ev.clientX - x0) / 2); inp.dispatchEvent(new Event("input", { bubbles: true })); };
    e.target.onpointerup = () => { e.target.onpointermove = null; commit(); };
  });
}

function pageProp(path, raw, group) {
  let v = raw;
  if (path === "grid") v = Number(raw);
  change(doc => setPath(doc, path, v), { group, keepInspector: group });
  if (path === "name") { $("#docName").textContent = S.doc.name; }
  if (path === "grid" || path === "area") drawGrid();
  if (path === "theme") renderThemes();
}

/* ------------------------------------------------------------------ Abspielen */
function play(on = !S.playing) {
  S.playing = on;
  $("#playBtn").classList.toggle("on", on);
  $("#playBtn").innerHTML = on ? `<span class="fa">&#xf04d;</span> Stopp` : `<span class="fa">&#xf04b;</span> Abspielen`;
  document.body.classList.toggle("playing", on);
  S.api.editing(on ? 0 : 1);
  lastHint = "";
  render();
  drawGrid();
}

/* ------------------------------------------------------------------ Abgleich-Anzeige */
function renderSync(s) {
  const el = $("#sync");
  el.className = "sync";
  let t;
  if (!s.connected) t = "Display nicht verbunden – wird beim Verbinden übertragen";
  else if (s.state === "Fehler") { el.classList.add("err"); t = "Fehler: " + s.detail; }
  else if (s.state === "gleicht ab" || s.pending) { el.classList.add("busy"); t = "Überträgt" + (s.detail ? " " + s.detail : " …") + (s.progress ? ` (${s.progress[0] + 1}/${s.progress[1]})` : ""); }
  else { el.classList.add("ok"); t = "Auf dem Display" + (s.free ? ` · ${Math.round(s.free / 1024)} KB frei` : ""); }
  $(".txt", el).textContent = t;
  el.title = t;
  for (const n of s.notices || []) if (n.at > S.lastNotice) { S.lastNotice = n.at; toast(n.text, false, 8000); }
  const conn = s.connected;
  if (conn !== S.connected) { S.connected = conn; updateTabs(); render(); }
}
async function pollSync() {
  try {
    renderSync(await api("sync"));
    // Wurde die offene Seite woanders geaendert (z.B. vom anderen PC uebers Display)?
    if (++pollSync.n % 3 === 0 && S.doc) {
      const st = await api("state");
      const cur = st.layouts.find(l => l.id === S.doc.id);
      S.state = { ...S.state, layouts: st.layouts, themes: st.themes, profiles: st.profiles, palettes: st.palettes, shortcuts: st.shortcuts };
      if (cur && cur.rev > S.doc.rev && S.changeNo === S.savedNo && !S.saving) { await openLayout(S.doc.id, true); toast(`„${cur.name}“ wurde auf ${cur.by || "einem anderen PC"} geändert – neu geladen`); }
      if (!cur) { toast("Diese Seite wurde gelöscht"); const f = st.layouts[0]; if (f) openLayout(f.id, true); }
      if (!$("[data-panel=pages]").hidden) renderPages();
    }
  } catch { renderSync({ connected: false, state: "Fehler", detail: "pclink antwortet nicht" }); $("#sync").classList.add("err"); }
  setTimeout(pollSync, 2000);
}
pollSync.n = 0;

/* ------------------------------------------------------------------ Screenshot */
async function showShot() {
  $("#shotView").hidden = false;
  $("#shotMeta").textContent = "Hole Bild vom Display … (ca. 5 s)";
  try {
    const buf = await api("shot?home=1");
    $("#shotImg").src = URL.createObjectURL(new Blob([buf], { type: "image/png" }));
    const used = resolvedTabs(["pc:" + S.state.pc, "os:" + S.state.os, "pc", "standalone"]);
    const shown = Object.entries(S.state.profiles.map || {}).some(([, e]) => e.id === S.doc.id);
    $("#shotMeta").textContent = "Aufgenommen " + new Date().toLocaleTimeString("de-DE") + " – so sieht es am Display wirklich aus." +
      (!shown ? " Hinweis: diese Seite ist in keinem Profil – das Display zeigt eine andere." : !used.includes("home") ? " Hinweis: der Start-Tab ist im Profil ausgeblendet." : "");
  } catch (e) { $("#shotMeta").textContent = e.message; }
}

/* ------------------------------------------------------------------ Import / Export */
function download(name, obj) {
  const a = document.createElement("a");
  a.href = URL.createObjectURL(new Blob([JSON.stringify(obj, null, 1)], { type: "application/json" }));
  a.download = name;
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 5000);
}
async function exportLayouts(ids) {
  const b = await api("export" + (ids ? "?ids=" + ids.join(",") : ""));
  const nm = ids && ids.length === 1 ? (S.state.layouts.find(l => l.id === ids[0])?.name || "Seite") : "SportDesk-Seiten";
  download(nm.replace(/[^\wäöüÄÖÜß -]/g, "") + ".sdlayout.json", b);
}
async function importFile(f) {
  try {
    if (f.size > 2 * 1024 * 1024) throw new Error("Datei zu groß");
    const bundle = JSON.parse(await f.text());
    const r = await api("import", { bundle });
    await refreshState();
    toast(`Importiert: ${[...r.layouts, ...r.themes].join(", ") || "nichts Neues"}`);
  } catch (e) { toast("Import fehlgeschlagen: " + (e instanceof SyntaxError ? "keine gültige JSON-Datei" : e.message), true, 6000); }
}

/* ------------------------------------------------------------------ Verdrahtung */
function bind() {
  $("#leftTabs").onclick = e => {
    const b = e.target.closest("button");
    if (!b) return;
    $$("#leftTabs button").forEach(x => x.classList.toggle("on", x === b));
    $$(".panel").forEach(p => (p.hidden = p.dataset.panel !== b.dataset.tab));
    prefs.tab = b.dataset.tab; savePrefs();
    if (b.dataset.tab === "pages") renderPages();
  };
  $("#libSearch").oninput = renderLibrary;
  const lib = $("#library");
  lib.addEventListener("click", e => { const b = e.target.closest(".add"); if (b) addWidget(b.closest(".wcard").dataset.type); });
  lib.addEventListener("dblclick", e => { const c = e.target.closest(".wcard"); if (c) addWidget(c.dataset.type); });
  lib.addEventListener("dragstart", e => { const c = e.target.closest(".wcard"); if (c) { e.dataTransfer.setData("text/sd-widget", c.dataset.type); e.dataTransfer.effectAllowed = "copy"; } });
  const stage = $("#stage");
  stage.addEventListener("dragover", e => {
    if (!e.dataTransfer.types.includes("text/sd-widget")) return;
    e.preventDefault();
    const p = screenPt(e);
    const c = S.geom.find(g => isBox(byId(g.id)) && p.x >= g.x && p.y >= g.y && p.x < g.x + g.w && p.y < g.y + g.h);
    if ((c?.id || null) !== S.dropTarget) { S.dropTarget = c?.id || null; drawOverlay(); }
  });
  stage.addEventListener("dragleave", () => { if (S.dropTarget) { S.dropTarget = null; drawOverlay(); } });
  stage.addEventListener("drop", e => {
    const t = e.dataTransfer.getData("text/sd-widget");
    if (!t) return;
    e.preventDefault();
    const p = screenPt(e), into = S.dropTarget;
    S.dropTarget = null;
    addWidget(t, p, into);
  });
  const ov = $("#overlay");
  ov.addEventListener("pointerdown", onPointerDown);
  ov.addEventListener("pointermove", onPointerMove);
  ov.addEventListener("pointerup", onPointerUp);
  ov.addEventListener("pointerleave", () => { if (!S.drag && S.hover) { S.hover = null; drawOverlay(); } });
  ov.addEventListener("dblclick", e => {
    const w = hitTest(...Object.values(screenPt(e)));
    if (w && (w.type === "deco.text" || S.defs[w.type]?.optSet.has("caption"))) {
      const el = $(w.type === "deco.text" ? '[data-p="opt.text"]' : '[data-p="opt.caption"]');
      if (el) { el.closest(".sec")?.classList.remove("closed"); el.focus(); el.select(); }
    }
  });
  $("#layers").addEventListener("click", e => {
    const row = e.target.closest(".layer");
    if (!row) return;
    const w = byId(row.dataset.id), a = e.target.closest("button")?.dataset.a;
    if (a === "hide") return change(() => (w.hidden ? delete w.hidden : (w.hidden = true)));
    if (a === "lock") return change(() => (w.locked ? delete w.locked : (w.locked = true)));
    if (e.shiftKey || e.metaKey || e.ctrlKey) S.sel = S.sel.includes(w.id) ? S.sel.filter(i => i !== w.id) : [...S.sel, w.id];
    else S.sel = [w.id];
    renderLayers(); renderInspector(); drawOverlay();
  });
  $("#layers").addEventListener("mouseover", e => { const r = e.target.closest(".layer"); const id = r ? r.dataset.id : null; if (id !== S.hover) { S.hover = id; drawOverlay(); } });
  let dragLayer = null;
  $("#layers").addEventListener("dragstart", e => { dragLayer = e.target.closest(".layer")?.dataset.id; });
  $("#layers").addEventListener("dragover", e => { const r = e.target.closest(".layer"); if (!r || !dragLayer) return; e.preventDefault(); $$(".layer").forEach(x => x.classList.toggle("drop-before", x === r)); });
  $("#layers").addEventListener("drop", e => {
    const r = e.target.closest(".layer");
    $$(".layer").forEach(x => x.classList.remove("drop-before"));
    if (!r || !dragLayer || r.dataset.id === dragLayer) return;
    const a = byId(dragLayer), b = byId(r.dataset.id);
    if ((a.in || "") !== (b.in || "")) return toast("Nur innerhalb derselben Ebene verschieben – Container im Inspektor wechseln");
    change(() => {
      const list = (a.in ? children(a.in) : S.doc.widgets.filter(w => !w.in).sort((x, y) => (x.z || 0) - (y.z || 0))).filter(w => w !== a);
      const i = list.indexOf(b);
      list.splice(a.in ? i : i + 1, 0, a);   // Liste oben = vorne
      list.forEach((w, k) => (w.z = k));
    });
  });
  $("#pages").addEventListener("click", async e => {
    const p = e.target.closest(".page");
    if (!p) return;
    const id = p.dataset.id, a = e.target.closest("button")?.dataset.a, l = S.state.layouts.find(x => x.id === id);
    try {
      if (a === "rename") {
        const n = await prompt2("Seite umbenennen", l.name);
        if (!n) return;
        if (id === S.doc.id) { pageProp("name", n); await save(); }
        else { const full = await api("layout/" + id); full.name = n; await api("layout", { layout: full, expectRev: full.rev }); }
        await refreshState();
      } else if (a === "dup") {
        const r = await api(`layout/${id}/duplicate`, {});
        await refreshState(); await openLayout(r.id);
      } else if (a === "export") {
        await exportLayouts([id]);
      } else if (a === "del") {
        const used = Object.entries(S.state.profiles.map || {}).filter(([, e]) => e.id === id).map(([k]) => profLabel(k));
        if (!await ask("Seite löschen?", `„${esc(l.name)}“ wird gelöscht${used.length ? ` und aus den Profilen ${esc(used.join(", "))} entfernt` : ""}. Eine Sicherung bleibt im Ordner <i>~/.sportdesk/editor/backup</i>.`, "Löschen", true)) return;
        await api(`layout/${id}/delete`, {});
        await refreshState();
        if (id === S.doc.id) { const f = S.state.layouts[0]; if (f) await openLayout(f.id, true); else await newPage(); }
      } else if (id !== S.doc.id) await openLayout(id);
    } catch (err) { toast(err.message, true); }
  });
  $("#newBlank").onclick = () => newPage();
  $("#newTemplate").onchange = e => { if (e.target.value) newPage(e.target.value); e.target.value = ""; };
  $("#importBtn").onclick = () => $("#fileInput").click();
  $("#fileInput").onchange = e => { const f = e.target.files[0]; if (f) importFile(f); e.target.value = ""; };
  $("#exportAllBtn").onclick = () => exportLayouts(null);
  $("#profiles").addEventListener("change", e => {
    const k = e.target.closest(".prof").dataset.k, a = e.target.dataset.a;
    if (a === "layout") saveProfiles(p => { p.map[k] = { id: e.target.value }; });
    if (a === "own") saveProfiles(p => { p.tabs[k] = e.target.checked ? resolvedTabs([k, "pc", "standalone"]).slice() : []; });
  });
  $("#profiles").addEventListener("click", e => {
    const c = e.target.closest(".tabchip");
    if (!c || c.getAttribute("draggable") !== "true") return;
    const k = c.dataset.k, t = c.dataset.tab;
    saveProfiles(p => {
      const l = p.tabs[k] || [];
      p.tabs[k] = l.includes(t) ? l.filter(x => x !== t) : [...l, t];
      if (!p.tabs[k].length) { toast("Mindestens ein Tab muss sichtbar bleiben"); p.tabs[k] = l; }
    });
  });
  let dragTab = null;
  $("#profiles").addEventListener("dragstart", e => { const c = e.target.closest(".tabchip"); if (c) dragTab = c; });
  $("#profiles").addEventListener("dragover", e => { const c = e.target.closest(".tabchip"); if (c && dragTab && c.dataset.k === dragTab.dataset.k) e.preventDefault(); });
  $("#profiles").addEventListener("drop", e => {
    const c = e.target.closest(".tabchip");
    if (!c || !dragTab || c === dragTab) return;
    const k = c.dataset.k, a = dragTab.dataset.tab, b = c.dataset.tab;
    saveProfiles(p => {
      const l = (p.tabs[k] || []).filter(x => x !== a);
      const i = l.indexOf(b);
      l.splice(i < 0 ? l.length : i, 0, a);
      p.tabs[k] = l;
    });
  });
  $("#themes").addEventListener("click", async e => {
    const card = e.target.closest(".theme");
    if (!card) return;
    const id = card.dataset.id, a = e.target.closest("button")?.dataset.a, tok = e.target.closest(".tok")?.dataset.tok;
    try {
      if (a === "use") { pageProp("theme", id); renderThemes(); }
      else if (a === "edit") { renderThemes.open = renderThemes.open === id ? null : id; renderThemes(); }
      else if (a === "dup") { const t = await api(`theme/${id}/duplicate`, {}); S.state.themes.push(t); renderThemes.open = t.id; renderThemes(); }
      else if (a === "del") {
        if (!await ask("Theme löschen?", `„${esc(S.state.themes.find(t => t.id === id).name)}“ wird gelöscht.`, "Löschen", true)) return;
        await api(`theme/${id}/delete`, {});
        S.state.themes = S.state.themes.filter(t => t.id !== id);
        renderThemes();
      } else if (tok) {
        const t = S.state.themes.find(x => x.id === id);
        colorPicker(e.target.closest(".tok"), t.colors[tok], (c, live) => { if (!c || c[0] !== "#") return; editTheme(id, th => (th.colors[tok] = c)); if (!live) renderThemes(); else $(`.theme[data-id="${id}"] [data-tok="${tok}"] i`).style.background = c; }, { tokens: false, allowNone: false });
      }
    } catch (err) { toast(err.message, true); }
  });
  $("#themes").addEventListener("input", e => {
    const k = e.target.dataset.t, id = e.target.closest(".theme")?.dataset.id;
    if (!k || !id) return;
    const v = e.target.type === "checkbox" ? e.target.checked : (k === "radius" ? Number(e.target.value) : e.target.value);
    editTheme(id, t => (t[k] = v));
    if (k === "radius") $$(`.theme[data-id="${id}"] [data-t=radius]`).forEach(x => x !== e.target && (x.value = v));
  });
  $("#newTheme").onclick = async () => {
    const base = themeOf(S.doc.theme);
    const t = await api("theme", { theme: { ...base, id: "", name: "Mein Theme", rev: 0 } });
    S.state.themes.push(t);
    renderThemes.open = t.id;
    pageProp("theme", t.id);
    renderThemes();
  };
  $("#undo").onclick = undo; $("#redo").onclick = redo;
  $("#zoomIn").onclick = () => setZoom(S.zoom + .25);
  $("#zoomOut").onclick = () => setZoom(S.zoom - .25);
  $("#zoomVal").onclick = fitZoom;
  $("#gridBtn").onclick = () => { S.grid = !S.grid; prefs.grid = S.grid; savePrefs(); $("#gridBtn").classList.toggle("on", S.grid); drawGrid(); };
  $("#snapBtn").onclick = () => { S.snap = !S.snap; $("#snapBtn").classList.toggle("on", S.snap); change(doc => (doc.snap = S.snap)); };
  $("#playBtn").onclick = () => play();
  $("#shotBtn").onclick = showShot;
  $("#shotClose").onclick = () => ($("#shotView").hidden = true);
  $("#saveBtn").onclick = () => { S.changeNo === S.savedNo ? api("sync", {}).then(renderSync) : save(); };
  $("#docName").onclick = () => $('#leftTabs [data-tab="pages"]').click();
  document.addEventListener("pointerdown", e => { if (!$("#colorPop").hidden && !e.target.closest("#colorPop") && !e.target.closest("[data-color],[data-pcolor],.tok")) closePop(); });
  addEventListener("resize", () => { if (prefs.autoFit !== false) fitZoom(); });
  addEventListener("beforeunload", e => { if (S.changeNo !== S.savedNo) { save(); e.preventDefault(); e.returnValue = ""; } });
  document.addEventListener("keydown", onKey);
  bindInspector();
  // Hell/Dunkel
  const tb = document.createElement("button");
  tb.className = "ib fa"; tb.title = "Hell/Dunkel"; tb.innerHTML = "&#xf042;";
  tb.onclick = () => { prefs.light = !document.documentElement.classList.contains("light"); savePrefs(); document.documentElement.classList.toggle("light", prefs.light); };
  $(".topbar .right").prepend(tb);
}

function onKey(e) {
  const typing = /INPUT|TEXTAREA|SELECT/.test(document.activeElement?.tagName) && document.activeElement.type !== "range";
  const mod = e.metaKey || e.ctrlKey, k = e.key.toLowerCase();
  if (mod && k === "s") { e.preventDefault(); return save(); }
  if (typing) { if (e.key === "Escape") document.activeElement.blur(); return; }
  if (!$("#modal").hidden) return;
  if (mod && k === "z") { e.preventDefault(); return e.shiftKey ? redo() : undo(); }
  if (mod && k === "y") { e.preventDefault(); return redo(); }
  if (mod && k === "c") { e.preventDefault(); return copySel(); }
  if (mod && k === "x") { e.preventDefault(); return copySel(true); }
  if (mod && k === "v") { e.preventDefault(); return paste(); }
  if (mod && k === "d") { e.preventDefault(); return duplicateSel(); }
  if (mod && k === "a") { e.preventDefault(); S.sel = S.doc.widgets.filter(w => !w.in).map(w => w.id); renderInspector(); renderLayers(); return drawOverlay(); }
  if (mod && k === "g") { e.preventDefault(); return e.shiftKey ? ungroupSel() : groupSel(); }
  if (mod && e.key === "]") { e.preventDefault(); return arrange(e.shiftKey ? "front" : "up"); }
  if (mod && e.key === "[") { e.preventDefault(); return arrange(e.shiftKey ? "back" : "down"); }
  if (e.key === "Delete" || e.key === "Backspace") { e.preventDefault(); return deleteSel(); }
  if (e.key === "Escape") { if (S.playing) return play(false); S.sel = []; closePop(); renderInspector(); renderLayers(); return drawOverlay(); }
  const step = e.shiftKey ? 10 : 1;
  if (e.key === "ArrowLeft") { e.preventDefault(); return nudge(-step, 0); }
  if (e.key === "ArrowRight") { e.preventDefault(); return nudge(step, 0); }
  if (e.key === "ArrowUp") { e.preventDefault(); return nudge(0, -step); }
  if (e.key === "ArrowDown") { e.preventDefault(); return nudge(0, step); }
  if (e.key === " ") { e.preventDefault(); return play(); }
  if (k === "g" && !mod) return $("#gridBtn").click();
  if (e.key === "+" || e.key === "=") return setZoom(S.zoom + .25);
  if (e.key === "-") return setZoom(S.zoom - .25);
  if (e.key === "0") return fitZoom();
}

async function newPage(template) {
  try {
    const name = await prompt2(template ? `Neue Seite aus „${template}“` : "Neue Seite", template || "Neue Seite");
    if (!name) return;
    const r = await api("layout/new", { name, template: template || undefined, theme: S.doc?.theme });
    await refreshState();
    await openLayout(r.id);
  } catch (e) { toast(e.message, true); }
}

/* ------------------------------------------------------------------ Start */
async function main() {
  if (prefs.light) document.documentElement.classList.add("light");
  try {
    $("#splashTxt").textContent = "Verbinde mit SportDesk Link …";
    S.state = await api("state");
    $("#splashTxt").textContent = "Lade Vorschau (Display-Engine) …";
    await initPreview();
    $("#splashTxt").textContent = "Lade Schriften …";
    await loadFonts();
  } catch (e) {
    $("#splashTxt").innerHTML = `<b>Editor kann nicht starten</b><br>${esc(e.message)}`;
    $(".spin").remove();
    return;
  }
  $("#newTemplate").innerHTML = `<option value="">Aus Vorlage …</option>` + S.state.templates.map(t => `<option>${esc(t.name)}</option>`).join("");
  bind();
  renderLibrary(); renderProfiles(); renderSync(S.state.sync); updateTabs();
  const first = S.state.layouts.find(l => l.id === prefs.last) || S.state.layouts[0];
  if (first) await openLayout(first.id);
  else await api("layout/new", { name: "Meine Seite" }).then(r => refreshState().then(() => openLayout(r.id)));
  if (prefs.tab) $(`#leftTabs [data-tab="${prefs.tab}"]`)?.click();
  fitZoom();
  document.body.classList.remove("loading");
  requestAnimationFrame(frame);
  pollData(); pollSync();
}
main();
