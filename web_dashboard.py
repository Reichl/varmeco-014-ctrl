#!/usr/bin/env python3
# Einbinden der Standard-Bibliotheken (entspricht #include in C)
from http.server import HTTPServer, BaseHTTPRequestHandler
import json, os, glob
from datetime import datetime, timedelta

# Komplette Webseite (HTML, CSS und JavaScript) als mehrzeilige String-Konstante im Speicher.
# Das JavaScript im Browser holt sich jede Sekunde die Live-Daten (/api/status) und jede Minute den Verlauf (/api/history).
HTML_PAGE = """<!DOCTYPE html>
<html lang="de"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="color-scheme" content="light dark">
<title>Heizung · Varmeco 014-2</title>
<style>
  :root { --page:#f4f5f7; --card:#fff; --ink:#191919; --sub:#666; --line:#e7e7e7; --ring:rgba(11,11,11,.09);
          --s1:#257de0; --s2:#f47230; --s3:#00b894; --s4:#f2a600; --rot:#ec4647; --gelb:#f2a600; --gruen:#008a17; --blau:#257de0; --good:#0aac23; --warn:#fbb315; --crit:#dc3c3d; }
  @media (prefers-color-scheme: dark) {
    :root { --page:#0b0b0b; --card:#191919; --ink:#efefef; --sub:#9c9c9c; --line:#303030; --ring:rgba(255,255,255,.10);
            --s1:#338ced; --s2:#e76624; --s3:#00a888; --s4:#d28e05; --rot:#eb6263; --gelb:#d28e05; --gruen:#0aac23; --blau:#338ced; --crit:#eb6263; }
  }
  * { box-sizing: border-box; }
  body { margin:0; background:var(--page); color:var(--ink); font:15px/1.45 system-ui,-apple-system,"Segoe UI",sans-serif; }
  main { max-width:1080px; margin:0 auto; padding:20px 16px 40px; }
  header { display:flex; flex-wrap:wrap; align-items:center; justify-content:space-between; gap:10px; margin-bottom:16px; }
  h1 { font-size:1.35rem; margin:0; } h2 { font-size:.95rem; margin:0; }
  .sub { color:var(--sub); font-size:.85rem; }
  .pill { display:inline-flex; align-items:center; gap:6px; padding:3px 10px; border-radius:99px; border:1px solid var(--ring); background:var(--card); font-size:.82rem; white-space:nowrap; }
  .pill i { width:8px; height:8px; border-radius:50%; background:var(--sub); }
  .pill.on i { background:var(--good); } .pill.warn i { background:var(--warn); } .pill.crit i { background:var(--crit); }
  .pill.off { color:var(--sub); }
  .banner { border:1px solid var(--warn); border-left-width:5px; background:var(--card); border-radius:10px; padding:10px 14px; margin-bottom:12px; }
  .banner.crit { border-color:var(--crit); }
  .grid { display:grid; gap:12px; margin-bottom:12px; }
  .tiles { grid-template-columns:repeat(auto-fit,minmax(160px,1fr)); }
  .cards { grid-template-columns:repeat(auto-fit,minmax(300px,1fr)); }
  .charts { grid-template-columns:minmax(0,1fr); }
  .card { background:var(--card); border:1px solid var(--ring); border-radius:14px; padding:14px 16px; min-width:0; }
  .big { font-size:2.5rem; font-weight:650; line-height:1.15; margin:4px 0 2px; }
  .big small { font-size:1.1rem; color:var(--sub); font-weight:500; margin-left:3px; }
  .head { display:flex; justify-content:space-between; align-items:center; gap:8px; margin-bottom:8px; }
  .row { display:flex; justify-content:space-between; align-items:center; gap:10px; padding:6px 0; border-top:1px solid var(--line); }
  .row b { font-variant-numeric:tabular-nums; white-space:nowrap; }
  .bar { height:6px; border-radius:3px; background:var(--line); overflow:hidden; margin:0 0 6px; }
  .bar span { display:block; height:100%; border-radius:3px; background:var(--s1); }
  .nosig { color:var(--crit); }
  .legend { display:flex; flex-wrap:wrap; gap:14px; font-size:.82rem; color:var(--sub); margin:6px 0; }
  .legend i { display:inline-block; width:14px; height:3px; border-radius:2px; vertical-align:middle; margin-right:5px; }
  .plot { position:relative; }
  svg { display:block; width:100%; height:190px; touch-action:pan-y; }
  svg text { fill:var(--sub); font-size:11px; }
  .tip { position:absolute; top:4px; pointer-events:none; background:var(--card); border:1px solid var(--ring); box-shadow:0 4px 14px rgba(0,0,0,.18); border-radius:8px; padding:6px 10px; font-size:.8rem; white-space:nowrap; display:none; }
  details { margin-bottom:12px; } summary { cursor:pointer; font-weight:600; }
  .scroll { overflow-x:auto; }
  table { width:100%; border-collapse:collapse; margin-top:10px; font-size:.88rem; }
  th,td { text-align:left; padding:6px 8px 6px 0; border-top:1px solid var(--line); }
  th { color:var(--sub); font-weight:600; } td:last-child,th:last-child { text-align:right; font-variant-numeric:tabular-nums; }
  a.btn { display:inline-block; padding:9px 16px; border-radius:9px; border:1px solid var(--ring); background:var(--card); color:var(--ink); text-decoration:none; }
</style></head><body><main>
<header>
  <div><h1>Heizung</h1><div class="sub">Varmeco / Sandler SYSTEM 014-2 · <span id="clock">–</span></div></div>
  <span class="pill" id="live"><i></i>Verbinde …</span>
</header>
<div id="alerts"></div>
<div class="grid tiles" id="tiles"></div>
<div class="grid cards" id="cards"></div>
<div class="grid charts" id="charts"></div>
<details class="card"><summary>Alle Temperaturen</summary><div class="scroll"><table><thead><tr><th>Sensor</th><th>Korrektur</th><th>Aktuell</th></tr></thead><tbody id="temps"></tbody></table></div></details>
<details class="card"><summary>Alle Ausgänge</summary><div class="scroll"><table><thead><tr><th>Ausgang</th><th>Modus</th><th>Zustand</th></tr></thead><tbody id="outs"></tbody></table></div></details>
<a class="btn" href="/csv">Tages-CSV herunterladen</a>
</main>
<script>
const $ = id => document.getElementById(id);
const num = v => Number(v).toLocaleString('de-DE', { minimumFractionDigits: 1, maximumFractionDigits: 1 });
const nice = s => s.replace('Ruecklauf', 'Rücklauf').replace('Aussen', 'Außen');
const pill = (on, a = 'EIN', b = 'AUS') => `<span class="pill ${on ? 'on' : 'off'}"><i></i>${on ? a : b}</span>`;
const row = (label, value) => `<div class="row"><span>${label}</span><b>${value}</b></div>`;
const bar = p => `<div class="bar"><span style="width:${Math.max(0, Math.min(100, p))}%"></span></div>`;
const card = (title, state, body) => `<section class="card"><div class="head"><h2>${title}</h2>${state}</div>${body}</section>`;

function render(d) {
  // Fühlerwert nur anzeigen, wenn er gültig ist (Index = SensorId)
  const t = (i, unit = ' °C') => d.temperatures[i]?.valid ? num(d.temperatures[i].value) + unit : '<span class="nosig">Kein Signal</span>';
  const tile = (title, i, note) => `<section class="card"><div class="sub">${title}</div>
    <div class="big">${d.temperatures[i]?.valid ? num(d.temperatures[i].value) + '<small>°C</small>' : '<span class="nosig">––</span>'}</div>
    <div class="sub">${d.temperatures[i]?.valid ? note : 'Kein Signal'}</div></section>`;
  const mixer = m => m > 0 ? 'öffnet' : m < 0 ? 'schließt' : 'steht';

  $('clock').textContent = d.clock?.valid ? `${d.clock.date}, ${d.clock.time}` : 'Uhrzeit nicht verfügbar';

  const bad = d.temperatures.filter(s => !s.valid).map(s => nice(s.name));
  const manual = d.outputs.filter(o => o.mode !== 0).map(o => `${o.name} (${o.mode === 2 ? 'EIN' : 'AUS'})`);
  const rest = d.party?.rest_s ?? 0;
  $('alerts').innerHTML =
    (d.party?.on ? `<div class="banner"><b>🎉 Party-Modus aktiv</b> · noch ${Math.floor(rest / 3600)} h ${Math.floor(rest / 60) % 60} min</div>` : '') +
    (manual.length ? `<div class="banner"><b>Handbetrieb aktiv:</b> ${manual.join(', ')}</div>` : '') +
    (bad.length ? `<div class="banner crit"><b>Fühler ohne Signal:</b> ${bad.join(', ')}</div>` : '');

  $('tiles').innerHTML =
    tile('Warmwasser', 1, `Soll ${num(d.fws.soll)} °C`) +
    tile('Puffer Kuppel', 15, 'Speicher ganz oben') +
    tile('Holzvergaser Vorlauf', 3, d.wq.wq1_on ? 'Ladepumpe aktiv' : 'Ruht') +
    tile('Außen', 11, 'Umgebung');

  const tank = [['Kuppel', 15, d.speicher.ku], ['Kopf', 14, d.speicher.ko], ['R1', 16, d.speicher.r1], ['R2', 17, d.speicher.r2]]
    .map(([n, i, v]) => row(n, t(i)) + bar(d.temperatures[i]?.valid ? v : 0)).join('');
  const circuit = (n, h, vl, rl) => card(`Heizkreis ${n}`, pill(h.on, 'Aktiv', 'Aus'),
    row('Vorlauf Soll', h.on ? num(h.soll) + ' °C' : '–') + row('Vorlauf', t(vl)) + row('Rücklauf', t(rl)) +
    row('Pumpe', h.pwm + ' %') + bar(h.pwm) + row('Mischer', mixer(h.mix)));
  const af = d.wq1_af_settings;

  $('cards').innerHTML =
    card('Frischwasser', pill(d.fws.flow > 0, 'Zapfung', 'Keine Zapfung'),
      row('Puffer Eintritt', t(0)) + row('Durchfluss', num(d.fws.flow) + ' L/min') +
      row('Zirkulation', pill(d.fws.zirk_on)) + row('Zirkulation Temperatur', t(2)) +
      row('Pumpe', d.fws.pwm + ' %') + bar(d.fws.pwm)) +
    card('Pufferspeicher', '', tank) +
    card('Solar', pill(d.solar.kol_pwm > 0, 'Lädt', 'Ruht'),
      row('Kollektor', t(12)) + row('Solar Vorlauf', t(13)) + row('Freigabeventil', pill(d.solar.fg_v, 'Offen', 'Zu')) +
      row('Kollektorpumpe', d.solar.kol_pwm + ' %') + bar(d.solar.kol_pwm) +
      row('Ladepumpe', d.solar.hk_pwm + ' %') + bar(d.solar.hk_pwm)) +
    card('Wärmequellen', pill(d.wq.wq1_on, 'Holzvergaser läuft', 'Holzvergaser aus'),
      row('Vorlauf', t(3)) + row('Rücklauf', t(4)) + row('Ladepumpe', d.wq.wq1_pwm + ' %') + bar(d.wq.wq1_pwm) +
      row('Anforderung (AF)', pill(d.wq.wq1_af)) + row(`Zeitfenster ${af.profile}`, `${af.on}–${af.off}`) +
      row('Mindesttemp. Kuppel / Kopf', `${num(af.t_min_ku)} / ${num(af.t_min_ko)} °C`) +
      row('Wärmepumpe', pill(d.wq.wq2_req)) +
      row('WP Mindesttemp. Kuppel / Kopf', `${num(d.wq2_settings?.t_min_ku)} / ${num(d.wq2_settings?.t_min_ko)} °C`)) +
    circuit(1, d.hg1, 7, 8) + circuit(2, d.hg2, 9, 10);

  $('temps').innerHTML = d.temperatures.map(s => `<tr><td>${nice(s.name)}</td><td>${s.correction > 0 ? '+' : ''}${num(s.correction)} K</td><td>${s.valid ? num(s.value) + ' °C' : '<span class="nosig">Kein Signal</span>'}</td></tr>`).join('');
  $('outs').innerHTML = d.outputs.map(o => `<tr><td>${o.name}</td><td>${['Automatik', 'Hand AUS', 'Hand EIN'][o.mode] ?? '?'}</td><td>${o.kind === 'pump' ? o.value + ' %' : o.value ? 'EIN' : 'AUS'}</td></tr>`).join('');
}

// Diagramme je Anlagenteil, Werte in °C, bis zu 7 Tage
const CHARTS = [
  ['Pufferspeicher', [['sp_ku', 'Kuppel', 'rot'], ['sp_ko', 'Kopf', 'gelb'], ['sp_r1', 'R1', 'gruen'], ['sp_r2', 'R2', 'blau']]],
  ['Frischwasser', [['fwe_aus', 'Austritt', 'gelb'], ['fwe_soll', 'Soll', 'gruen'], ['fwe_ein', 'Eintritt', 'rot'], ['fwe_zirk', 'Zirkulation', 'blau']]],
  ['Heizkreis 1', [['hg1_vl', 'Vorlauf', 'rot'], ['hg1_soll', 'Soll', 'gruen'], ['hg1_rl', 'Rücklauf', 'blau']]],
  ['Heizkreis 2', [['hg2_vl', 'Vorlauf', 'rot'], ['hg2_soll', 'Soll', 'gruen'], ['hg2_rl', 'Rücklauf', 'blau']]],
  ['Holzvergaser (WQ1)', [['wq1_vl', 'Vorlauf', 'rot'], ['wq1_rl', 'Rücklauf', 'blau']]],
  ['Solar', [['koll', 'Kollektor'], ['sol_vl', 'Vorlauf']]],
  ['Außentemperatur', [['aussen', 'Außen']]]
];
const GAP_MS = 15 * 60000;
let history_ = [];
$('charts').innerHTML = CHARTS.map(([title, series], c) => `<section class="card"><div class="head"><h2>${title}</h2><span class="sub" id="r${c}"></span></div>
  <div class="legend">${series.map(([, n, f], i) => `<span><i style="background:var(--${f ?? 's' + (i + 1)})"></i>${n}</span>`).join('')}</div>
  <div class="plot"><svg id="c${c}"></svg><div class="tip" id="p${c}"></div></div></section>`).join('');
const ok = v => v != null && v >= -20 && v <= 104;
const hhmm = ms => new Date(ms).toLocaleTimeString('de-DE', { hour: '2-digit', minute: '2-digit' });
const day = ms => new Date(ms).toLocaleDateString('de-DE', { weekday: 'short', day: '2-digit', month: '2-digit' });

function draw(c, hover) {
  const svg = $('c' + c), series = CHARTS[c][1], rows = history_;
  const W = svg.clientWidth, H = 190, L = 34, R = 6, T = 8, B = 20;
  svg.setAttribute('viewBox', `0 0 ${W} ${H}`);
  const vals = rows.flatMap(r => series.map(([k]) => r[k])).filter(ok);
  if (rows.length < 2 || !vals.length) { svg.innerHTML = `<text x="${L}" y="40">Noch keine Verlaufsdaten</text>`; return; }
  const lo = Math.floor((Math.min(...vals) - 2) / 10) * 10, hi = Math.ceil((Math.max(...vals) + 2) / 10) * 10;
  const t0 = rows[0].ms, t1 = rows.at(-1).ms;
  const x = ms => L + (W - L - R) * (ms - t0) / (t1 - t0), y = v => T + (H - T - B) * (hi - v) / (hi - lo);
  const step = hi - lo > 60 ? 20 : 10;
  let s = '';
  for (let v = lo; v <= hi; v += step) s += `<line x1="${L}" x2="${W - R}" y1="${y(v)}" y2="${y(v)}" stroke="var(--line)"/><text x="0" y="${y(v) + 4}">${v}°</text>`;
  if (t1 - t0 > 36 * 3600000) {
    // Tagesgrenzen um Mitternacht; auf schmalen Anzeigen nur jeden zweiten Tag beschriften
    const d = new Date(t0); d.setHours(24, 0, 0, 0);
    for (let n = 0; d.getTime() < t1; d.setDate(d.getDate() + 1), n++) {
      const px = x(d.getTime());
      s += `<line x1="${px}" x2="${px}" y1="${T}" y2="${H - B}" stroke="var(--line)"/>`;
      if ((W > 420 || n % 2 === 0) && px < W - 30) s += `<text x="${px + 3}" y="${H - 4}">${d.toLocaleDateString('de-DE', { weekday: 'short' })} ${d.getDate()}.</text>`;
    }
  } else s += `<text x="${L}" y="${H - 4}">${hhmm(t0)}</text><text x="${W - R}" y="${H - 4}" text-anchor="end">${hhmm(t1)}</text>`;
  series.forEach(([k, , f], n) => {
    let path = '', prev = null;
    rows.forEach(r => {
      if (!ok(r[k])) { prev = null; return; }
      path += `${prev !== null && r.ms - prev <= GAP_MS ? 'L' : 'M'}${x(r.ms).toFixed(1)} ${y(r[k]).toFixed(1)}`;
      prev = r.ms;
    });
    s += `<path d="${path}" fill="none" stroke="var(--${f ?? 's' + (n + 1)})" stroke-width="1.8" stroke-linejoin="round" stroke-linecap="round"/>`;
  });
  const tip = $('p' + c);
  if (hover != null) {
    const at = t0 + (hover - L) / (W - L - R) * (t1 - t0);
    const r = rows.reduce((a, b) => Math.abs(b.ms - at) < Math.abs(a.ms - at) ? b : a);
    const px = x(r.ms);
    s += `<line x1="${px}" x2="${px}" y1="${T}" y2="${H - B}" stroke="var(--sub)"/>`;
    tip.innerHTML = `<b>${day(r.ms)} ${hhmm(r.ms)}</b>` + series.map(([k, n]) => `<br>${n}: ${ok(r[k]) ? num(r[k]) + ' °C' : '–'}`).join('');
    tip.style.display = 'block';
    tip.style.left = Math.max(0, px > W / 2 ? px - tip.offsetWidth - 10 : px + 10) + 'px';
  } else tip.style.display = 'none';
  svg.innerHTML = s;
}
const hovers = CHARTS.map(() => null);
function drawAll() {
  const span = history_.length > 1 ? (history_.at(-1).ms - history_[0].ms) / 3600000 : 0;
  CHARTS.forEach((_, c) => {
    $('r' + c).textContent = span >= 36 ? `${Math.round(span / 24)} Tage` : span ? `${Math.max(1, Math.round(span))} Std.` : '';
    draw(c, hovers[c]);
  });
}
CHARTS.forEach((_, c) => {
  const svg = $('c' + c);
  svg.onpointermove = svg.onpointerdown = e => { hovers[c] = e.clientX - svg.getBoundingClientRect().left; draw(c, hovers[c]); };
  svg.onpointerleave = () => { hovers[c] = null; draw(c, null); };
});
window.addEventListener('resize', drawAll);

// Verbindungsstatus: "veraltet", wenn sich der Zeitstempel der Steuerung nicht mehr ändert
let lastTs = null, changed = Date.now();
function live(cls, text) { $('live').className = 'pill ' + cls; $('live').innerHTML = '<i></i>' + text; }
async function refresh() {
  try {
    const d = await (await fetch('/api/status', { cache: 'no-store' })).json();
    if (!d.temperatures) return live('crit', 'Keine Daten von der Steuerung');
    if (d.ts !== lastTs) { lastTs = d.ts; changed = Date.now(); }
    render(d);
    Date.now() - changed > 10000 ? live('crit', 'Daten veraltet') : live('on', 'Live');
  } catch (e) { live('crit', 'Keine Verbindung'); }
}
async function refreshChart() {
  try { history_ = (await (await fetch('/api/history', { cache: 'no-store' })).json()).map(r => ({ ...r, ms: Date.parse(r.t) })); drawAll(); } catch (e) {}
}
setInterval(refresh, 1000); refresh();
setInterval(refreshChart, 60000); refreshChart();
</script></body></html>"""

# Verlauf für die Diagramme: bis zu 7 Tage aus den Tages-CSV-Dateien, gemittelt über 5 Minuten
LOG_PATTERN = '/var/log/varmeco/varmeco_*.csv'
HISTORY_DAYS = 7
BUCKET_MIN = 5
COLUMNS = {'aussen': 1, 'fwe_soll': 2, 'fwe_ein': 3, 'fwe_aus': 4, 'fwe_zirk': 5, 'koll': 8, 'sol_vl': 9,
           'sp_ko': 10, 'sp_ku': 11, 'sp_r1': 12, 'sp_r2': 13, 'hg1_soll': 14, 'hg1_vl': 15,
           'hg2_soll': 16, 'hg2_vl': 17, 'wq1_vl': 18,
           'hg1_rl': 25, 'hg2_rl': 26, 'wq1_rl': 27}
_day_cache = {}  # Pfad -> ((mtime, Größe), Messpunkte), damit alte Tage nur einmal gelesen werden

def read_day(path):
    info = os.stat(path)
    stamp = (info.st_mtime, info.st_size)
    if path in _day_cache and _day_cache[path][0] == stamp:
        return _day_cache[path][1]
    date = os.path.basename(path)[len('varmeco_'):-len('.csv')]
    buckets = {}
    with open(path, 'r', errors='replace') as f:
        for ln in f:
            p = ln.split(';')
            if len(p) < 20: continue
            try:
                minute = int(p[0][3:5]) // BUCKET_MIN * BUCKET_MIN
                t = '%sT%s:%02d:00' % (date, p[0][:2], minute)
                values = {key: float(p[col]) for key, col in COLUMNS.items() if col < len(p)}  # ältere Zeilen haben keine Rückläufe
            except ValueError:
                continue  # Kopfzeile oder unvollständige Zeile
            sums = buckets.setdefault(t, {})
            for key, v in values.items():
                if -20.0 <= v <= 104.0:  # Werte außerhalb des Messbereichs nicht mitteln
                    total, n = sums.get(key, (0.0, 0))
                    sums[key] = (total + v, n + 1)
    rows = [dict({k: round(total / n, 1) for k, (total, n) in sums.items()}, t=t)
            for t, sums in sorted(buckets.items())]
    _day_cache[path] = (stamp, rows)
    return rows

def get_history_json():
    # 8 Dateien, weil das 7-Tage-Fenster mitten an einem Tag beginnt
    files = sorted(glob.glob(LOG_PATTERN))[-(HISTORY_DAYS + 1):]
    rows = [r for path in files for r in read_day(path)]
    for path in list(_day_cache):
        if path not in files: del _day_cache[path]
    if rows:
        newest = datetime.fromisoformat(rows[-1]['t'])
        cutoff = (newest - timedelta(days=HISTORY_DAYS)).isoformat()
        rows = [r for r in rows if r['t'] >= cutoff]
    return json.dumps(rows, separators=(',', ':')).encode('utf-8')

# HTTP-Request-Handler: Wird vom Webserver bei jeder Browser-Anfrage (GET) aufgerufen
class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        # 1. Live-Daten-Endpunkt: Liefert die vom C-Programm im RAM (/run) erzeugte JSON-Datei aus
        if self.path == '/api/status':
            self.send_response(200); self.send_header('Content-Type', 'application/json'); self.end_headers()
            try:
                with open('/run/varmeco_status.json', 'rb') as f: self.wfile.write(f.read())
            except FileNotFoundError: self.wfile.write(b'{}')
        # 2. Verlaufs-Endpunkt: Liefert die aufbereiteten 7-Tage-Diagrammdaten als JSON
        elif self.path == '/api/history':
            self.send_response(200); self.send_header('Content-Type', 'application/json'); self.end_headers()
            self.wfile.write(get_history_json())
        # 3. Download-Endpunkt: Sendet die komplette heutige CSV-Protokolldatei als Datei-Download
        elif self.path == '/csv':
            files = sorted(glob.glob('/var/log/varmeco/varmeco_*.csv'))
            if files:
                self.send_response(200); self.send_header('Content-Type', 'text/csv')
                self.send_header('Content-Disposition', f'attachment; filename="{os.path.basename(files[-1])}"'); self.end_headers()
                with open(files[-1], 'rb') as f: self.wfile.write(f.read())
            else: self.send_error(404)
        # 4. Standard-Route ('/'): Sendet die oben definierte HTML/JS-Weboberfläche an den Browser
        else:
            self.send_response(200); self.send_header('Content-Type', 'text/html; charset=utf-8'); self.end_headers()
            self.wfile.write(HTML_PAGE.encode('utf-8'))
    # Unterdrückt die standardmäßige Konsolenausgabe bei jedem HTTP-Zugriff (spart CPU & Log-Spam)
    def log_message(self, *args): pass

# Hauptprogramm (entspricht int main() in C): Startet den Webserver auf Port 8080 für alle Netzwerkschnittstellen
if __name__ == '__main__':
    HTTPServer(('0.0.0.0', 8080), Handler).serve_forever()
