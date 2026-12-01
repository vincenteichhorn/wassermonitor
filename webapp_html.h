// Single-page configuration app served at "/". Plain JS, no external assets.
#pragma once

#include <pgmspace.h>

const char WEBAPP_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="de"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Wassermonitor</title>
<style>
/* Same look as the monitor (ui.cpp): flat opaque surfaces, neutral blue-greys,
   Material accent/status colours. Dark = *.light tones, light = *.main tones. */
:root{--bg:#0b1a24;--card:#13262f;--track:#22353e;--text:#eef6f7;--muted:#8db2bf;--faint:#5d8291;
--divider:#3e5a66;--primary:#42a5f5;--on-primary:#0b1a24;--ok:#4caf50;--warn:#ff9800;--danger:#ef5350;color-scheme:dark}
:root[data-theme=light]{--bg:#eef2f4;--card:#ffffff;--track:#dce5e9;--text:#10242e;--muted:#4f6b77;--faint:#8ba2ac;
--divider:#b4c4cb;--primary:#1976d2;--on-primary:#ffffff;--ok:#2e7d32;--warn:#ed6c02;--danger:#d32f2f;color-scheme:light}
*{box-sizing:border-box}
body{margin:0;font-family:Montserrat,system-ui,sans-serif;color:var(--text);background:var(--bg);min-height:100vh}
main{max-width:920px;margin:0 auto;padding:32px 16px 64px}
h1{font-size:34px;font-weight:500;letter-spacing:.03em;margin:0}
.sub{display:flex;align-items:center;flex-wrap:wrap;gap:12px;color:var(--muted);font-size:18px;margin:10px 0 28px}
.dot{width:6px;height:6px;border-radius:3px;background:var(--divider);flex:none}
.eyebrow,.badge{color:var(--faint);font-size:13px;font-weight:500;letter-spacing:.14em;text-transform:uppercase;margin:0}
.hint{color:var(--muted);font-size:14px;margin:6px 0 12px}
.panel{background:var(--card);border-radius:14px;padding:18px;margin:0 0 14px}
.row{display:flex;gap:10px;align-items:center;flex-wrap:wrap}.grow{flex:1;min-width:160px}
input,select,textarea{font:inherit;font-size:15px;color:var(--text);background:var(--bg);border:1px solid transparent;
border-radius:10px;padding:9px 11px;outline:none}
input:focus,select:focus,textarea:focus{border-color:var(--primary)}
textarea{width:100%;resize:vertical;font-family:ui-monospace,monospace;font-size:13px}
select option{background:var(--card)}
button{font:inherit;font-size:15px;border:0;border-radius:10px;padding:9px 16px;background:var(--primary);
color:var(--on-primary);font-weight:600;cursor:pointer}
button.ghost{background:var(--track);color:var(--text);font-weight:500}
button.icon{background:transparent;color:var(--muted);padding:6px 9px;font-weight:500}
button.icon:hover{color:var(--text)}
button.danger{background:transparent;color:var(--danger);box-shadow:inset 0 0 0 1px var(--danger)}
button:disabled{opacity:.4;cursor:default}
.slot{border-top:1px solid var(--track);padding:14px 0}
.slot:first-of-type{border-top:0}
.pos{color:var(--faint);font-size:13px;width:92px}
.grid{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:10px;margin:10px 0}
.grid label,.lbl{font-size:12px;color:var(--muted);display:flex;flex-direction:column;gap:5px}
.grid input{width:100%}
.preview{font-size:12px;color:var(--faint);word-break:break-all;margin:6px 0}
.preview a{color:var(--primary)}
.result{font-size:13px;margin-left:8px}.good{color:var(--ok)}.bad{color:var(--danger)}
#msg{margin:12px 0 0}#msg:empty{display:none}
code{background:var(--track);padding:1px 5px;border-radius:5px}
details summary{cursor:pointer;color:var(--faint);font-size:13px;font-weight:500;letter-spacing:.14em;text-transform:uppercase}
details li{margin:8px 0;color:var(--muted)}
table{width:100%;border-collapse:collapse;font-size:13px}
th{text-align:left;color:var(--faint);font-weight:500;padding:6px 8px}
td{padding:7px 8px;border-top:1px solid var(--track);vertical-align:top}
td.url,div.url{color:var(--faint);font-size:11px;word-break:break-all}
@media(max-width:600px){.grid{grid-template-columns:repeat(2,minmax(0,1fr))}.pos{width:auto}}
</style></head>
<body><main>
<h1>Wassermonitor</h1>
<p class="sub"><span>Konfiguration</span><span class="dot"></span><span id="status">…</span></p>

<section class="panel">
  <div class="row">
    <label class="lbl">Abfrageintervall (Minuten)<input id="interval" type="number" min="1" max="1440" style="width:140px"></label>
    <label class="lbl">Darstellung<select id="theme"><option value="dark">Dunkel</option><option value="light">Hell</option></select></label>
    <span class="grow"></span>
    <button class="ghost" id="refresh">Jetzt abfragen</button>
    <button id="save">Speichern</button>
  </div>
  <p id="msg"></p>
</section>

<div id="pages"></div>
<p class="row"><button class="ghost" id="addPage">+ Seite</button><span class="grow"></span>
<button class="danger" id="reset">Auf Standard zurücksetzen</button></p>

<details class="panel"><summary>Platzhalter in URLs</summary>
<ul>
<li><code>{date}</code> heutiges Datum als <code>24.11.2026</code></li>
<li><code>{date-2}</code> / <code>{date+1}</code> Tage verschieben, <code>{date-6h}</code> Stunden, <code>{date-30m}</code> Minuten</li>
<li><code>{date-1:%Y-%m-%d}</code> eigenes Format (strftime), z.&nbsp;B. <code>%H:%M</code>, <code>%Y-%m-%dT%H:%M</code></li>
<li>Die aufgelöste URL steht unter jedem Feld; <b>Testen</b> ruft sie direkt vom Gerät ab.</li>
<li>Erwartet wird CSV mit <code>;</code> getrennt: <code>Zeitstempel;Wert</code>. Der letzte gültige Wert wird angezeigt, Fehlwerte (<code>Fehlwerte: -777</code>) werden übersprungen.</li>
<li>Für die 24-h-Änderung muss der Zeitraum mindestens gut einen Tag umfassen, z.&nbsp;B. <code>sdatum={date-2}</code>.</li>
<li><b>Max. Alter</b>: Ist der neueste Messwert älter, wird er grau angezeigt und nicht bewertet (zählt als „ohne aktuelle Daten“). Das Wasserportal liefert die meisten Werte stündlich (6&nbsp;h), die Sauerstoffsättigung nur einmal am Tag (36&nbsp;h).</li>
<li>Ein roter Wert (absolut oder Änderung) sperrt die Entnahme bis 48&nbsp;h nach dem letzten roten Wert. Die Sensoren zeigen, wann <i>nicht</i> entnommen werden sollte – ob das Wasser trinkbar ist, kann nur eine Laboranalyse zeigen.</li>
</ul></details>

<section class="panel">
  <div class="row"><h2 class="eyebrow grow">Abfrage-Protokoll</h2><button class="ghost" id="reloadLog">Aktualisieren</button></div>
  <p class="hint">Letzte 40 Abfragen, neueste zuerst. RAM = freier interner Speicher / größter Block vor der Anfrage.</p>
  <div style="overflow-x:auto"><table id="log"><thead><tr><th>Zeit</th><th>Quelle</th><th>Ergebnis</th><th>Dauer</th><th>RAM</th></tr></thead><tbody></tbody></table></div>
</section>

<section class="panel">
  <h2 class="eyebrow">WLAN</h2>
  <p class="hint" id="wifi">…</p>
  <button class="danger" id="forget">WLAN vergessen und Setup starten</button>
</section>
</main>
<script>
const $ = s => document.querySelector(s);
const el = (tag, props = {}, ...kids) => { const e = Object.assign(document.createElement(tag), props); e.append(...kids); return e; };
const btn = (text, onclick, cls = 'icon', title = '') => el('button', {textContent: text, onclick, className: cls, title});
const POS = ['oben links', 'oben Mitte', 'oben rechts', 'unten links', 'unten Mitte', 'unten rechts'];
const TYPES = [['metric', 'Messwert'], ['lastFetch', 'Letzte Abfrage'], ['clock', 'Uhrzeit'], ['empty', 'Leer']];
let cfg = null;

const newMetric = () => ({type: 'metric', name: 'Neuer Wert', unit: '', url: 'https://', min: 0, max: 100, decimals: 1,
  critMin: null, critMax: null, deltaMode: 'percent', riseWarn: null, riseCrit: null, fallWarn: null, fallCrit: null, maxAgeHours: 24});
const num = v => parseFloat(String(v).replace(',', '.'));
const opt = v => String(v).trim() === '' ? null : num(v);  // empty = not checked
const shown = v => v === null || v === undefined ? '' : v;
function move(list, i, d) { const j = i + d; if (j < 0 || j >= list.length) return; [list[i], list[j]] = [list[j], list[i]]; render(); }
function msg(text, good) { const m = $('#msg'); m.textContent = text; m.className = good ? 'good' : 'bad'; }

function field(label, value, oninput, attrs = {}) {
  const input = el('input', {value, ...attrs});
  input.oninput = () => oninput(input.value);
  return el('label', {}, label, input);
}

function slotEditor(page, slot, si) {
  const box = el('div', {className: 'slot'});
  const type = el('select');
  TYPES.forEach(([v, t]) => type.append(el('option', {value: v, textContent: t})));
  type.value = slot.type;
  type.onchange = () => { page.slots[si] = type.value === 'metric' ? newMetric() : {type: type.value}; render(); };

  const row = el('div', {className: 'row'}, el('span', {className: 'pos', textContent: POS[si]}), type);
  if (slot.type === 'metric') {
    const name = el('input', {value: slot.name, placeholder: 'Name', maxLength: 32, className: 'grow'});
    name.oninput = () => slot.name = name.value;
    row.append(name);
  } else {
    row.append(el('span', {className: 'grow'}));
  }
  row.append(btn('↑', () => move(page.slots, si, -1), 'icon', 'nach vorne'),
             btn('↓', () => move(page.slots, si, 1), 'icon', 'nach hinten'),
             btn('✕', () => { page.slots.splice(si, 1); render(); }, 'icon', 'entfernen'));
  box.append(row);
  if (slot.type !== 'metric') return box;

  const dec = {inputMode: 'decimal', placeholder: '–'};
  const mode = el('select');
  [['percent', '% vom Vorwert'], ['absolute', 'absolut (Einheit)']].forEach(([v, t]) => mode.append(el('option', {value: v, textContent: t})));
  mode.value = slot.deltaMode || 'absolute';
  mode.onchange = () => slot.deltaMode = mode.value;

  box.append(
    el('div', {className: 'grid'},
      field('Einheit', slot.unit, v => slot.unit = v, {maxLength: 12}),
      field('Nachkommastellen', slot.decimals, v => slot.decimals = parseInt(v, 10), {type: 'number', min: 0, max: 3}),
      field('Normal ab (min)', slot.min, v => slot.min = num(v), {inputMode: 'decimal'}),
      field('Normal bis (max)', slot.max, v => slot.max = num(v), {inputMode: 'decimal'}),
      field('Kritisch unter', shown(slot.critMin), v => slot.critMin = opt(v), dec),
      field('Kritisch über', shown(slot.critMax), v => slot.critMax = opt(v), dec),
      el('label', {}, 'Änderung 24 h in', mode),
      field('Max. Alter (h)', slot.maxAgeHours, v => slot.maxAgeHours = parseInt(v, 10), {type: 'number', min: 1, max: 168,
        title: 'Ältere Messwerte gelten als „ohne aktuelle Daten“ und werden nicht bewertet'})),
    el('p', {className: 'hint'}, 'Änderung gegenüber derselben Uhrzeit gestern. Schwellen als Betrag, leer = nicht prüfen.'),
    el('div', {className: 'grid'},
      field('Anstieg gelb ab', shown(slot.riseWarn), v => slot.riseWarn = opt(v), dec),
      field('Anstieg rot ab', shown(slot.riseCrit), v => slot.riseCrit = opt(v), dec),
      field('Abfall gelb ab', shown(slot.fallWarn), v => slot.fallWarn = opt(v), dec),
      field('Abfall rot ab', shown(slot.fallCrit), v => slot.fallCrit = opt(v), dec)));

  const url = el('textarea', {value: slot.url, rows: 2, maxLength: 512, spellcheck: false});
  const link = el('a', {target: '_blank', rel: 'noopener'});
  const result = el('span', {className: 'result'});
  let timer;
  const preview = () => fetch('/api/resolve?url=' + encodeURIComponent(slot.url)).then(r => r.text())
    .then(t => { link.href = t; link.textContent = t; }).catch(() => {});
  url.oninput = () => { slot.url = url.value.trim(); clearTimeout(timer); timer = setTimeout(preview, 400); };
  preview();

  const test = btn('Testen', async () => {
    test.disabled = true; result.textContent = 'frage ab …'; result.className = 'result';
    try {
      const r = await fetch('/api/test', {method: 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify({url: slot.url})});
      if (!r.ok) throw new Error(await r.text());
      const d = await r.json();
      const fmt = v => v.toFixed(slot.decimals || 0).replace('.', ',') + (slot.unit ? ' ' + slot.unit : '');
      result.textContent = d.ok
        ? `✓ ${fmt(d.value)} · gemessen ${d.sampled}` + (d.prev !== undefined ? ` · vor 24 h ${fmt(d.prev)} (${d.prevSampled})` : ' · kein Wert vor 24 h')
        : `✗ ${d.error}`;
      result.className = 'result ' + (d.ok ? 'good' : 'bad');
    } catch (e) { result.textContent = '✗ ' + e.message; result.className = 'result bad'; }
    test.disabled = false;
    loadLog();
  }, 'ghost');

  box.append(el('label', {className: 'lbl'}, 'API-URL (mit Platzhaltern)', url),
             el('div', {className: 'preview'}, '→ ', link),
             el('div', {className: 'row'}, test, result));
  return box;
}

function render() {
  const root = $('#pages');
  root.replaceChildren();
  cfg.pages.forEach((page, pi) => {
    const title = el('input', {value: page.title, placeholder: 'Seitentitel', maxLength: 40, className: 'grow'});
    title.oninput = () => page.title = title.value;
    const sec = el('section', {className: 'panel'},
      el('div', {className: 'row'}, el('span', {className: 'badge', textContent: 'Seite ' + (pi + 1)}), title,
        btn('↑', () => move(cfg.pages, pi, -1), 'icon', 'Seite nach vorne'),
        btn('↓', () => move(cfg.pages, pi, 1), 'icon', 'Seite nach hinten'),
        btn('✕', () => { if (confirm('Seite „' + page.title + '“ löschen?')) { cfg.pages.splice(pi, 1); render(); } }, 'icon', 'Seite löschen')));
    page.slots.forEach((slot, si) => sec.append(slotEditor(page, slot, si)));
    const add = btn('+ Kachel', () => { page.slots.push(newMetric()); render(); }, 'ghost');
    add.disabled = page.slots.length >= 6;
    sec.append(el('p', {}, add));
    root.append(sec);
  });
  $('#addPage').disabled = cfg.pages.length >= 8;
}

async function load() {
  cfg = await (await fetch('/api/config')).json();
  $('#interval').value = cfg.fetchMinutes;
  $('#theme').value = cfg.theme || 'dark';
  document.documentElement.dataset.theme = $('#theme').value;
  render();
}

async function status() {
  try {
    const s = await (await fetch('/api/status')).json();
    const st = $('#status');
    st.textContent = s.lockUntil ? `Keine Entnahme bis ${s.lockUntil}` : s.running ? 'Abfrage läuft …' :
      (s.lastFetch ? `Letzte Abfrage ${s.lastFetch} · nächste ${s.nextFetch}` : 'Noch keine Abfrage');
    st.className = s.lockUntil ? 'bad' : '';
    $('#wifi').textContent = `Verbunden mit „${s.ssid}“ (${s.rssi} dBm) · ${s.ip}`;
  } catch (e) { $('#status').textContent = 'Gerät nicht erreichbar'; }
}

async function loadLog() {
  try {
    const entries = await (await fetch('/api/log')).json();
    $('#log tbody').replaceChildren(...entries.map(e => {
      const result = el('td', {className: e.ok ? 'good' : 'bad'}, (e.ok ? '✓ ' : '✗ ') + e.detail);
      result.append(el('div', {className: 'url', textContent: e.url}));
      return el('tr', {},
        el('td', {textContent: e.at || '—'}), el('td', {textContent: e.source}), result,
        el('td', {textContent: e.ms + ' ms'}),
        el('td', {textContent: `${Math.round(e.heapFree / 1024)} / ${Math.round(e.heapBlock / 1024)} KB`}));
    }));
  } catch (e) {}
}
$('#reloadLog').onclick = loadLog;
$('#theme').onchange = () => document.documentElement.dataset.theme = $('#theme').value;  // preview

$('#addPage').onclick =() => { cfg.pages.push({title: 'Neue Seite', slots: []}); render(); };
$('#save').onclick = async () => {
  cfg.fetchMinutes = parseInt($('#interval').value, 10);
  cfg.theme = $('#theme').value;
  const r = await fetch('/api/config', {method: 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify(cfg)});
  if (r.ok) { cfg = await r.json(); render(); msg('Gespeichert – der Monitor übernimmt die Änderungen.', true); }
  else msg(await r.text(), false);
};
$('#reset').onclick = async () => {
  if (!confirm('Alle Seiten, Messwerte, Grenzen und das Intervall auf die Standardwerte zurücksetzen? Eigene Änderungen gehen verloren. (Darstellung und WLAN bleiben.)')) return;
  const r = await fetch('/api/config/reset', {method: 'POST'});
  if (r.ok) { cfg = await r.json(); $('#interval').value = cfg.fetchMinutes; render(); msg('Auf Standardwerte zurückgesetzt.', true); }
  else msg(await r.text(), false);
};
$('#refresh').onclick =async () => { await fetch('/api/refresh', {method: 'POST'}); msg('Abfrage gestartet.', true); setTimeout(status, 500); };
$('#forget').onclick = async () => {
  if (!confirm('WLAN-Zugangsdaten löschen? Der Monitor startet danach im Setup-Modus.')) return;
  await fetch('/api/wifi/forget', {method: 'POST'});
  msg('WLAN vergessen. Mit dem WLAN „Wassermonitor-Setup“ verbinden.', true);
};
load(); status(); loadLog(); setInterval(() => { status(); loadLog(); }, 10000);
</script>
</body></html>
)HTML";
