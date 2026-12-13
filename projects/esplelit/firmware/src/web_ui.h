#pragma once
// Single-page UI served from flash. Plain JS, no build step.
static const char INDEX_HTML[] PROGMEM = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>espLELIT</title>
<style>
:root{--bg:#16120f;--card:#221c17;--fg:#f3ece4;--mut:#a3968a;--acc:#d9893b;--ok:#6fbf73;--bad:#e5534b}
*{box-sizing:border-box}body{margin:0;font:16px system-ui,sans-serif;background:var(--bg);color:var(--fg)}
main{max-width:520px;margin:auto;padding:16px;display:grid;gap:12px}
.card{background:var(--card);border-radius:14px;padding:16px}
.row{display:flex;justify-content:space-between;align-items:center;gap:8px}
.big{font-size:56px;font-weight:600;font-variant-numeric:tabular-nums}
.mut{color:var(--mut);font-size:14px}
.pill{padding:4px 10px;border-radius:99px;background:#332a22;font-size:13px;letter-spacing:.05em}
.READY{background:var(--ok);color:#111}.FAULT{background:var(--bad)}.BREWING,.STEAM{background:var(--acc);color:#111}
button{background:var(--acc);color:#111;border:0;border-radius:10px;padding:10px 14px;font-weight:600;font-size:15px}
button.sec{background:#3a3029;color:var(--fg)}
input{background:#15110e;color:var(--fg);border:1px solid #3a3029;border-radius:8px;padding:8px;width:100%}
label{display:grid;gap:4px;font-size:13px;color:var(--mut)}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:10px}
.bean{display:flex;justify-content:space-between;align-items:center;padding:8px 0;border-top:1px solid #332a22}
.bean.on b{color:var(--acc)}
canvas{width:100%;height:120px}
#fault{display:none}
</style></head><body><main>
<div class="card">
 <div class="row"><span id="state" class="pill">…</span><span class="mut" id="conn">connecting</span></div>
 <div class="row"><div><div class="big" id="temp">--.-</div><div class="mut">target <span id="sp">--</span> °C · heat <span id="heat">0</span>%</div></div>
 <div style="text-align:right"><div class="big" id="shot">0.0</div><div class="mut">shot s · <span id="pres">0.0</span> bar</div><div class="mut">brew water <span id="bt">--</span> °C</div></div></div>
 <canvas id="chart" width="480" height="120"></canvas>
 <div class="row"><button id="power">Power</button><span class="mut" id="bean"></span></div>
</div>
<div class="card" id="fault"><div class="row"><b>Fault: <span id="fname"></span></b><button onclick="cmd('reset_fault')">Reset</button></div>
 <p class="mut">The stock thermostats are running the heater, so the machine works as original. Check the thermocouple, then reset to go back to PID.</p></div>
<div class="card"><div class="row"><b>Brew temperature</b><span class="mut">°C</span></div>
 <div class="row" style="margin-top:8px"><button class="sec" onclick="nudge(-0.5)">−</button>
 <div class="big" style="font-size:40px" id="brewsp">--</div><button class="sec" onclick="nudge(0.5)">+</button></div></div>
<div class="card" id="offcard" style="display:none"><div class="row"><b>Brew offset</b><span class="mut">now <span id="offnow"></span> °C</span></div>
 <p class="mut">Learned from <span id="offn"></span> shot(s): boiler reads <b id="offsug"></b> °C above the brew water.</p>
 <button onclick="cmd('apply_offset')">Use learned offset</button></div>
<div class="card"><div class="row"><b>Beans</b><button class="sec" onclick="addBean()">Add</button></div><div id="beans"></div></div>
<div class="card"><details><summary><b>Settings</b></summary><div class="grid" id="settings" style="margin-top:10px"></div>
 <div class="row" style="margin-top:10px"><button onclick="saveSettings()">Save</button><button class="sec" onclick="if(confirm('Run PID autotune? Takes ~15 min.'))cmd('autotune',{start:true})">Autotune</button></div></details></div>
</main><script>
const $=id=>document.getElementById(id);let ws,st={},beans=[],settings={},hist=[],cid=0;
const pin=localStorage.pin||'';
function connect(){ws=new WebSocket(`ws://${location.host}/ws`);
 ws.onopen=()=>$('conn').textContent='live';ws.onclose=()=>{$('conn').textContent='offline';setTimeout(connect,2000)};
 ws.onmessage=m=>{const e=JSON.parse(m.data);if(e.type=='state')render(e.data);
  if(e.type=='event'&&e.data.event=='grinder_goto')toast(e.data.http==200?'Grinder moving to '+e.data.position:'Grinder: HTTP '+e.data.http);
  if(e.type=='event'&&e.data.event=='grinder_unreachable')toast('Grinder not found on network');
  if(e.type=='event'&&e.data.event=='autotune_done')loadSettings();}}
function cmd(c,args={}){ws&&ws.readyState==1&&ws.send(JSON.stringify({v:1,type:'cmd',id:++cid,pin,data:{cmd:c,args}}))}
function toast(t){$('bean').textContent=t;setTimeout(()=>$('bean').textContent=st.bean||'',4000)}
function render(d){st=d;$('state').textContent=d.autotuning?'AUTOTUNE':(d.heater=='stock'&&d.state!='FAULT'?'STOCK':d.state);$('state').className='pill '+d.state;
 $('temp').textContent=d.temp_ok?(+d.temp).toFixed(1):'ERR';$('sp').textContent=(+d.setpoint).toFixed(1);
 $('heat').textContent=Math.round(d.heat*100);$('pres').textContent=(+d.pressure).toFixed(1);
 $('shot').textContent=(d.shot_ms/1000).toFixed(1);$('bt').textContent=d.brew_temp==null?'--':(+d.brew_temp).toFixed(1);
 $('offcard').style.display=d.offset_suggested==null?'none':'block';$('offn').textContent=d.offset_shots;$('offsug').textContent=d.offset_suggested;$('offnow').textContent=d.offset;$('fault').style.display=d.fault?'block':'none';$('fname').textContent=d.fault;
 $('power').textContent=d.state=='STANDBY'?'Turn on':'Standby';if(!$('bean').dataset.t)$('bean').textContent=d.bean;
 hist.push([+d.temp,+d.setpoint]);if(hist.length>240)hist.shift();draw();renderBeans()}
function draw(){const c=$('chart'),x=c.getContext('2d'),w=c.width,h=c.height;x.clearRect(0,0,w,h);if(hist.length<2)return;
 const v=hist.flat(),lo=Math.min(...v)-1,hi=Math.max(...v)+1,y=t=>h-(t-lo)/(hi-lo)*h;
 [[1,'#6b5c4f'],[0,'#d9893b']].forEach(([k,col])=>{x.strokeStyle=col;x.lineWidth=2;x.beginPath();
 hist.forEach((p,i)=>{const px=i/(hist.length-1)*w;i?x.lineTo(px,y(p[k])):x.moveTo(px,y(p[k]))});x.stroke()})}
$('power').onclick=()=>cmd('power',{on:st.state=='STANDBY'});
function nudge(d){settings.brewSetpoint=Math.round((settings.brewSetpoint+d)*2)/2;$('brewsp').textContent=settings.brewSetpoint.toFixed(1);cmd('setpoint',{brew:settings.brewSetpoint})}
const H={'Content-Type':'application/json','X-Pin':pin};
async function loadSettings(){settings=await (await fetch('/api/settings')).json();$('brewsp').textContent=settings.brewSetpoint.toFixed(1);
 $('settings').innerHTML=Object.keys(settings).map(k=>`<label>${k}<input id="s_${k}" value="${settings[k]}"></label>`).join('')}
async function saveSettings(){const o={};for(const k in settings)o[k]=+$('s_'+k).value;
 await fetch('/api/settings',{method:'POST',headers:H,body:JSON.stringify(o)});loadSettings()}
async function loadBeans(){beans=await (await fetch('/api/beans')).json();renderBeans()}
function renderBeans(){$('beans').innerHTML=beans.map((b,i)=>`<div class="bean ${b.name==st.bean?'on':''}"><div><b>${b.name}</b>
 <div class="mut">${b.brew_temp} °C · ${b.dose_g}→${b.yield_g} g${b.grind.position!=null?' · grind '+b.grind.position:''}</div></div>
 <div><button class="sec" onclick="editBean(${i})">Edit</button> <button onclick="cmd('select_bean',{name:beans[${i}].name})">Use</button></div></div>`).join('')}
async function saveBeans(){await fetch('/api/beans',{method:'PUT',headers:H,body:JSON.stringify(beans)});loadBeans()}
function editBean(i){const b=beans[i];const n=prompt('Name (empty to delete)',b.name);if(n===null)return;
 if(!n){beans.splice(i,1);return saveBeans()}b.name=n;b.brew_temp=+prompt('Brew temp °C',b.brew_temp);
 b.dose_g=+prompt('Dose g',b.dose_g);b.dose_s=+prompt('Grind time s (0 = grind by weight)',b.dose_s||0);b.yield_g=+prompt('Yield g',b.yield_g);
 const g=prompt('Grind position (knob turns, empty = none)',b.grind.position??'');b.grind.position=g===''?null:+g;saveBeans()}
function addBean(){beans.push({name:'New bean',brew_temp:93,dose_g:18,yield_g:36,preinfuse_s:0,dose_s:0,grind:{position:null,preset:null}});editBean(beans.length-1)}
connect();loadSettings();loadBeans();
</script></body></html>)HTML";

static const char WIFI_SETUP_HTML[] PROGMEM = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>espLELIT setup</title>
<style>body{font:16px system-ui;max-width:420px;margin:40px auto;padding:0 16px}input,button{width:100%;padding:10px;margin:6px 0}</style></head>
<body><h2>espLELIT Wi-Fi setup</h2><form method="post" action="/api/wifi">
<input name="ssid" placeholder="Wi-Fi name" required><input name="pass" type="password" placeholder="Password">
<input name="pin" placeholder="Optional API PIN"><button>Save and reboot</button></form>
<p>After reboot open <b>http://esplelit.local</b>.</p></body></html>)HTML";
