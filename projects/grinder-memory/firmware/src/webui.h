#pragma once
#include <Arduino.h>

static const char SETUP_HTML[] PROGMEM = R"HTML(<!doctype html><html><head>
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Grinder setup</title>
<style>body{font-family:system-ui;max-width:420px;margin:2em auto;padding:0 1em}input,button{font-size:1.1em;width:100%;margin:.3em 0;padding:.5em}</style>
</head><body><h2>Grinder Wi-Fi</h2>
<input id="s" placeholder="Network name"><input id="p" type="password" placeholder="Password">
<button onclick="fetch('/api/wifi',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({ssid:s.value,pass:p.value})}).then(()=>document.body.innerHTML='<p>Saved. Rejoin your home Wi-Fi and open http://grinder.local/</p>')">Save and restart</button>
</body></html>)HTML";

static const char INDEX_HTML[] PROGMEM = R"HTML(<!doctype html><html><head>
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Grinder</title>
<style>
body{font-family:system-ui;max-width:480px;margin:1em auto;padding:0 1em;color:#222}
.big{font-size:3em;font-weight:600;text-align:center;margin:.2em 0}
.sub{text-align:center;color:#666}.err{color:#b00020;text-align:center;font-weight:600}
button{font-size:1em;padding:.6em .8em;margin:.2em;border-radius:8px;border:1px solid #aaa;background:#f4f4f4}
.row{display:flex;flex-wrap:wrap;justify-content:center}
.preset{display:flex;align-items:center;justify-content:space-between;border-bottom:1px solid #eee;padding:.3em 0}
input{font-size:1em;padding:.4em;width:6em}
</style></head><body>
<div class="big" id="pos">--</div>
<div class="sub" id="info"></div><div class="err" id="err"></div>
<div class="row">
<button onclick="jog(-1)">Finer 1</button><button onclick="jog(-0.25)">Finer &frac14;</button>
<button onclick="jog(0.25)">Coarser &frac14;</button><button onclick="jog(1)">Coarser 1</button>
</div>
<div class="row"><input id="go" type="number" step="0.05" placeholder="turns">
<button onclick="post('/api/grind/goto',{position:parseFloat(go.value)})">Go</button>
<button onclick="post('/api/grind/stop')">Stop</button></div>
<h3>Presets</h3><div id="presets"></div>
<div class="row"><input id="pname" placeholder="name" style="width:12em">
<button onclick="save()">Save current</button></div>
<h3>Calibrate</h3>
<p class="sub">Grinder off and empty. Turn finer until the burrs just touch, back off a hair, then:</p>
<div class="row"><button onclick="confirm('Burrs at touch point?')&&post('/api/grind/zero')">Set zero here</button>
<button onclick="post('/api/grind/home')">Re-home (index)</button>
<button onclick="cfgMax()">Set max = here</button></div>
<script>
let st={},ws;
const $=id=>document.getElementById(id);
function post(u,b){return fetch(u,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(b||{})}).then(r=>r.json()).then(j=>{if(!j.ok)$('err').textContent=j.result;})}
function jog(t){post('/api/grind/jog',{turns:t})}
function slug(s){return s.toLowerCase().replace(/[^a-z0-9]+/g,'-').replace(/^-|-$/g,'').slice(0,23)}
function save(){const n=$('pname').value.trim();if(n)post('/api/presets',{id:slug(n),name:n})}
function cfgMax(){post('/api/config',{max_turns:st.position})}
function del(id){if(confirm('Delete '+id+'?'))fetch('/api/presets/'+id,{method:'DELETE'})}
function render(){
 $('pos').textContent=(st.position??0).toFixed(2);
 $('info').textContent=(st.homed?'turns from burr touch':'NOT CALIBRATED: set zero')+(st.busy?' · moving to '+st.target.toFixed(2):'')+(st.running?' · grinding':'');
 $('err').textContent=st.error||'';
 $('presets').innerHTML='';
 (st.presets||[]).forEach(p=>{const d=document.createElement('div');d.className='preset';
  d.innerHTML=`<span><b>${p.name}</b> ${p.position.toFixed(2)}</span><span></span>`;
  const g=document.createElement('button');g.textContent='Go';g.onclick=()=>post('/api/grind/goto',{preset:p.id});
  const u=document.createElement('button');u.textContent='Update';u.onclick=()=>post('/api/presets',{id:p.id,name:p.name});
  const x=document.createElement('button');x.textContent='✕';x.onclick=()=>del(p.id);
  d.lastChild.append(g,u,x);$('presets').append(d);});
}
function connect(){ws=new WebSocket(`ws://${location.host}/ws`);
 ws.onmessage=e=>{const m=JSON.parse(e.data);if(m.type=='state'){st=m.data;render()}
  else if(m.data.event&&m.data.event!='result'&&m.data.event!='arrived'&&m.data.event!='hand_moved')$('err').textContent=m.data.event};
 ws.onclose=()=>setTimeout(connect,1500)}
connect();
</script></body></html>)HTML";
