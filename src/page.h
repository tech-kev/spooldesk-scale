#pragma once
#include <Arduino.h>

// Status- und Notfallseite der Waage. Der Alltag läuft über SpoolDesk.
const char kPage[] PROGMEM = R"HTML(<!doctype html>
<html lang="de"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>SpoolDesk-Waage</title><style>
:root{color-scheme:light dark}
body{font:16px/1.5 system-ui,sans-serif;max-width:30rem;margin:2rem auto;padding:0 1rem}
h1{font-size:1.4rem}h2{font-size:1.1rem;margin-top:2rem}
dl{display:grid;grid-template-columns:auto 1fr;gap:.25rem 1rem}dt{opacity:.7}dd{margin:0}
input,button{font:inherit;padding:.6rem .8rem;border-radius:.5rem;border:1px solid #8888;box-sizing:border-box}
form{display:grid;gap:.75rem}button{cursor:pointer}#m{min-height:1.5rem;font-weight:600}
</style></head><body>
<h1>SpoolDesk-Waage</h1><dl id="i"></dl>
<h2>Firmware von Hand einspielen</h2>
<p>Nur nötig, wenn das Update über SpoolDesk nicht klappt.</p>
<form id="f"><button type="button" id="c">Code auf dem Display zeigen</button>
<label>Code vom Display<br><input name="code" inputmode="numeric" maxlength="6" required></label>
<label>Firmware-Datei (.bin)<br><input name="file" type="file" accept=".bin" required></label>
<button>Einspielen</button></form><p id="m" role="status"></p>
<script>
const $=s=>document.querySelector(s),m=t=>$('#m').textContent=t;
async function info(){try{const d=await(await fetch('/info')).json();
const r=[['Firmware',d.fw],['SpoolDesk',d.online?'verbunden':d.paired?'nicht erreichbar':'nicht gekoppelt'],['Adresse',d.server||'–'],
['Gewicht',d.scale?d.g+' g':'Sensor antwortet nicht'],['Kalibriert',d.cal?'ja':'nein'],['NFC-Leser',d.nfc?'ok':'gestört'],
['WLAN',d.rssi+' dBm'],['Läuft seit',Math.round(d.up/60)+' min'],['Letzter Start',d.reset]];
if(d.safe)r.push(['Notbetrieb','ohne NFC-Leser und Waagensensor']);if(d.crash)r.push(['Letzter Absturz',d.crash]);
$('#i').replaceChildren(...r.flatMap(([k,v])=>{const a=document.createElement('dt'),b=document.createElement('dd');a.textContent=k;b.textContent=v;return[a,b]}))}catch(e){}}
info();setInterval(info,3000);
$('#c').onclick=async()=>{await fetch('/code',{method:'POST'});m('Der Code steht jetzt 2 Minuten auf dem Display.')};
$('#f').onsubmit=async e=>{e.preventDefault();const f=e.target,b=new FormData();b.append('file',f.file.files[0]);m('Wird übertragen …');
try{const d=await(await fetch('/update?code='+encodeURIComponent(f.code.value),{method:'POST',body:b})).json();
m(d.ok?'Fertig, die Waage startet neu.':d.err)}catch(e){m('Die Verbindung ist abgerissen.')}};
</script></body></html>)HTML";
