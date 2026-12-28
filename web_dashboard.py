#!/usr/bin/env python3
# Einbinden der Standard-Bibliotheken (entspricht #include in C)
from http.server import HTTPServer, BaseHTTPRequestHandler
import json, os, glob

# Komplette Webseite (HTML, CSS und JavaScript) als mehrzeilige String-Konstante im Speicher.
# Das JavaScript im Browser holt sich jede Sekunde die Live-Daten (/api/status) und alle 10s den Verlauf (/api/history).
HTML_PAGE = """<!DOCTYPE html>
<html lang="de"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Varmeco 014-2 Monitor</title>
<style>
  body { font-family: system-ui, sans-serif; background: #12161c; color: #e6edf3; margin: 0; padding: 14px; }
  h1 { font-size: 1.25rem; margin: 0 0 12px; color: #58a6ff; }
  .grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(260px, 1fr)); gap: 12px; margin-bottom: 14px; }
  .card { background: #1c2128; border: 1px solid #30363d; border-radius: 10px; padding: 12px; }
  .card h2 { font-size: 0.95rem; margin: 0 0 8px; color: #8b949e; border-bottom: 1px solid #30363d; padding-bottom: 4px; }
  .row { display: flex; justify-content: space-between; margin: 5px 0; font-size: 0.9rem; }
  .val { font-weight: bold; font-variant-numeric: tabular-nums; }
  .on { color: #3fb950; } .off { color: #8b949e; }
  .table-wrap { overflow-x: auto; }
  table { width: 100%; border-collapse: collapse; font-size: 0.9rem; }
  th, td { padding: 7px 8px; border-bottom: 1px solid #30363d; text-align: left; }
  th { color: #8b949e; font-weight: 600; }
  td:last-child, th:last-child { text-align: right; }
  .tables { grid-column: 1 / -1; }
  .legend { display: flex; flex-wrap: wrap; gap: 12px; font-size: 0.85rem; margin-bottom: 8px; }
  .dot { display: inline-block; width: 10px; height: 10px; border-radius: 50%; margin-right: 5px; }
  canvas { width: 100%; height: 260px; background: #0d1117; border-radius: 6px; display: block; }
  a.btn { display: inline-block; margin-top: 12px; padding: 8px 14px; background: #238636; color: #fff; text-decoration: none; border-radius: 6px; font-size: 0.9rem; }
</style></head><body>
<h1>Varmeco / Sandler SYSTEM 014-2</h1>
<div class="grid" id="app">Lade Daten...</div>
<div class="card">
  <h2>Temperaturverlauf (letzte ~60 Min.)</h2>
  <div class="legend" id="leg"></div>
  <canvas id="chart" width="900" height="260"></canvas>
</div>
<a class="btn" href="/csv">Tages-CSV herunterladen</a>
<script>
const SERIES = [
  { key: 'fwe_aus', label: 'WW-Aus',  color: '#ff5555' },
  { key: 'sp_ko',   label: 'SP-Oben', color: '#ff9900' },
  { key: 'sp_r2',   label: 'SP-R2',   color: '#f1e05a' },
  { key: 'koll',    label: 'Koll',    color: '#3fb950' },
  { key: 'wq1_vl',  label: 'HV-VL',   color: '#d2a8ff' },
  { key: 'hg1_vl',  label: 'HG1-VL',  color: '#58a6ff' },
  { key: 'hg2_vl',  label: 'HG2-VL',  color: '#39c5cf' },
  { key: 'aussen',  label: 'Au\u00dfen', color: '#8b949e' }
];
document.getElementById('leg').innerHTML = SERIES.map(s => `<span><i class="dot" style="background:${s.color}"></i>${s.label}</span>`).join('');

function drawChart(rows) {
  const cv = document.getElementById('chart'), ctx = cv.getContext('2d');
  const W = cv.width, H = cv.height, padL = 42, padR = 12, padT = 14, padB = 24;
  ctx.clearRect(0, 0, W, H);
  if (!rows || rows.length < 2) return;

  ctx.strokeStyle = '#21262d'; ctx.fillStyle = '#8b949e'; ctx.font = '12px sans-serif';
  for (let t = -20; t <= 100; t += 20) {
    const y = padT + (H - padT - padB) * (1 - (t + 20) / 120);
    ctx.beginPath(); ctx.moveTo(padL, y); ctx.lineTo(W - padR, y); ctx.stroke();
    ctx.fillText(t + '°', 2, y + 4);
  }
  SERIES.forEach(s => {
    ctx.strokeStyle = s.color; ctx.lineWidth = 2; ctx.beginPath();
    rows.forEach((r, i) => {
      const x = padL + (W - padL - padR) * (i / (rows.length - 1));
      const v = Math.max(-20, Math.min(100, r[s.key] ?? 0));
      const y = padT + (H - padT - padB) * (1 - (v + 20) / 120);
      if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
    });
    ctx.stroke();
  });
  ctx.fillText(rows[0].t, padL, H - 6);
  ctx.fillText(rows[rows.length - 1].t, W - padR - 55, H - 6);
}

async function refresh() {
  try {
    const d = await (await fetch('/api/status')).json();
    const temperatures = d.temperatures ?? [], outputs = d.outputs ?? [];
    const b = v => v ? '<span class="val on">EIN</span>' : '<span class="val off">AUS</span>';
    document.getElementById('app').innerHTML = `
      <div class="card"><h2>Systemzeit</h2>
        <div class="row"><span>Datum:</span><span class="val">${d.clock?.valid ? d.clock.date : 'Nicht verf&uuml;gbar'}</span></div>
        <div class="row"><span>Uhrzeit:</span><span class="val">${d.clock?.valid ? d.clock.time : '--:--:--'}</span></div>
      </div>
      <div class="card"><h2>Frischwasser & Zirkulation</h2>
        <div class="row"><span>WW Ist / Soll:</span><span class="val">${d.fws.aus} / ${d.fws.soll} &deg;C</span></div>
        <div class="row"><span>Puffer Eintritt:</span><span class="val">${d.fws.ein} &deg;C</span></div>
        <div class="row"><span>Flow / PWM:</span><span class="val">${d.fws.flow} L/m (${d.fws.pwm}%)</span></div>
        <div class="row"><span>Zirk (${d.fws.zirk} &deg;C):</span>${b(d.fws.zirk_on)}</div>
      </div>
      <div class="card"><h2>Solar & Speicher</h2>
        <div class="row"><span>Koll / SOL-VL:</span><span class="val">${d.solar.koll} / ${d.solar.vl} &deg;C</span></div>
        <div class="row"><span>SP-KO / SP-R2:</span><span class="val">${d.speicher.ko} / ${d.speicher.r2} &deg;C</span></div>
        <div class="row"><span>Pumpen / Ventil:</span><span class="val">${d.solar.kol_pwm}% / ${d.solar.hk_pwm}%</span></div>
      </div>
      <div class="card"><h2>Heizkreise (${d.aussen} &deg;C)</h2>
        <div class="row"><span>HG1 Ist / Soll:</span><span class="val">${d.hg1.vl} / ${d.hg1.soll} &deg;C (${d.hg1.pwm}%)</span></div>
        <div class="row"><span>HG2 Ist / Soll:</span><span class="val">${d.hg2.vl} / ${d.hg2.soll} &deg;C (${d.hg2.pwm}%)</span></div>
      </div>
      <div class="card"><h2>W&auml;rmequellen</h2>
        <div class="row"><span>Holzvergaser:</span>${b(d.wq.wq1_on)}</div>
        <div class="row"><span>HV-VL / Pumpe:</span><span class="val">${d.wq.wq1_vl} &deg;C (${d.wq.wq1_pwm}%)</span></div>
        <div class="row"><span>WQ1 Anforderung (AF):</span>${b(d.wq.wq1_af)}</div>
        <div class="row"><span>Mindesttemp. KU / R1:</span><span class="val">${d.wq1_af_settings.t_min_ku} / ${d.wq1_af_settings.t_min_r1} &deg;C</span></div>
        <div class="row"><span>Zeitfenster ${d.wq1_af_settings.profile}:</span><span class="val">${d.wq1_af_settings.on}–${d.wq1_af_settings.off}</span></div>
        <div class="row"><span>W&auml;rmepumpe:</span>${b(d.wq.wq2_req)}</div>
      </div>
      <div class="card tables"><h2>Alle Temperaturen</h2>
        <div class="table-wrap"><table>
          <thead><tr><th>Sensor</th><th>Korrektur</th><th>Aktuell</th></tr></thead>
          <tbody>${temperatures.length ? temperatures.map(t => `<tr><td>${t.name}</td><td>${t.correction > 0 ? '+' : ''}${t.correction.toFixed(1)} K</td><td>${t.valid ? `${t.value.toFixed(1)} &deg;C` : '<span class="off">Kein Signal</span>'}</td></tr>`).join('') : '<tr><td colspan="3">Noch keine Live-Sensordaten</td></tr>'}</tbody>
        </table></div>
      </div>
      <div class="card tables"><h2>Alle Ausg&auml;nge</h2>
        <div class="table-wrap"><table>
          <thead><tr><th>Ausgang</th><th>Modus</th><th>Zustand</th></tr></thead>
          <tbody>${outputs.length ? outputs.map(o => {
            const mode = ['Automatik', 'Hand AUS', 'Hand EIN'][o.mode] ?? 'Unbekannt';
            const state = o.kind === 'pump'
              ? `${o.value}% (${o.value > 0 ? 'EIN' : 'AUS'})`
              : (o.value ? 'EIN' : 'AUS');
            return `<tr><td>${o.name}</td><td>${mode}</td><td>${state}</td></tr>`;
          }).join('') : '<tr><td colspan="3">Noch keine Live-Ausgangsdaten</td></tr>'}</tbody>
        </table></div>
      </div>`;
  } catch(e) {}
}

async function refreshChart() {
  try { drawChart(await (await fetch('/api/history')).json()); } catch(e) {}
}
setInterval(refresh, 1000); refresh();
setInterval(refreshChart, 10000); refreshChart();
</script></body></html>"""

# Liest die letzten ~60 Minuten (360 Zeilen à 10 Sekunden) aus der neuesten Tages-CSV-Datei
# und wandelt sie für das Diagramm im Browser in ein JSON-Byte-Array um.
def get_history_json():
    # Alle Tages-CSVs suchen und alphabetisch sortieren (files[-1] ist immer das neueste Datum)
    files = sorted(glob.glob('/var/log/varmeco/varmeco_*.csv'))
    if not files: return b'[]'
    # Datei öffnen ('with' schließt das File-Handle automatisch am Blockende, wie fclose() in C)
    with open(files[-1], 'r') as f:
        # Kopfzeile [1:] überspringen und nur die letzten 360 Messpunkte [-360:] behalten
        lines = f.read().splitlines()[1:][-360:]
    out = []
    for ln in lines:
        # Zeile am Semikolon in ein String-Array zerlegen (wie strtok in C)
        p = ln.split(';')
        if len(p) >= 20:
            # Messwerte als Key-Value-Struktur (Dictionary, ähnlich einem C-struct) anhängen
            out.append({'t': p[0], 'aussen': float(p[1]), 'fwe_aus': float(p[4]), 'koll': float(p[8]),
                        'sp_ko': float(p[10]), 'sp_r2': float(p[13]), 'hg1_vl': float(p[15]),
                        'hg2_vl': float(p[17]), 'wq1_vl': float(p[18])})
    # Liste in einen UTF-8-kodierten JSON-String umwandeln (fertig zum Senden über den Socket)
    return json.dumps(out).encode('utf-8')

# HTTP-Request-Handler: Wird vom Webserver bei jeder Browser-Anfrage (GET) aufgerufen
class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        # 1. Live-Daten-Endpunkt: Liefert die vom C-Programm im RAM (/run) erzeugte JSON-Datei aus
        if self.path == '/api/status':
            self.send_response(200); self.send_header('Content-Type', 'application/json'); self.end_headers()
            try:
                with open('/run/varmeco_status.json', 'rb') as f: self.wfile.write(f.read())
            except FileNotFoundError: self.wfile.write(b'{}')
        # 2. Verlaufs-Endpunkt: Liefert die aufbereiteten 60-Minuten-Diagrammdaten als JSON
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
