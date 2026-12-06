  // RiverGuard boat: the ESP32's own Wi-Fi dashboard (http://<boat-ip>/ or http://192.168.4.1 on its hotspot).
  // Rewritten 2026-11-30 (original not available). Talks to /status (JSON) and /cmd?c=... of the firmware.
  // The team web dashboard (4G / MQTT) is separate; this page is for bench tests and close range.
  #ifndef RIVERGUARD_DASHBOARD_PAGE_H
  #define RIVERGUARD_DASHBOARD_PAGE_H

  const char PAGE[] PROGMEM = R"HTML(<!doctype html>
  <html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
  <title>RiverGuard boat</title>
  <style>
  :root{--bg:#0f1720;--card:#18222e;--line:#2a3746;--txt:#e6edf3;--dim:#8b9bb0;--ok:#3fb950;--warn:#d29922;--bad:#f85149;--acc:#58a6ff}
  *{box-sizing:border-box}body{margin:0;font:15px system-ui,sans-serif;background:var(--bg);color:var(--txt)}
  header{display:flex;align-items:center;gap:10px;padding:10px 14px;border-bottom:1px solid var(--line)}
  header h1{font-size:17px;margin:0;flex:1}.pill{padding:3px 10px;border-radius:99px;background:var(--line);font-weight:600}
  main{display:grid;gap:12px;padding:12px;grid-template-columns:repeat(auto-fit,minmax(300px,1fr))}
  .card{background:var(--card);border:1px solid var(--line);border-radius:10px;padding:12px}
  .card h2{font-size:13px;margin:0 0 8px;color:var(--dim);text-transform:uppercase;letter-spacing:.05em}
  .kv{display:grid;grid-template-columns:auto 1fr;gap:3px 12px}.kv span:nth-child(odd){color:var(--dim)}
  button{font:inherit;padding:10px 12px;border-radius:8px;border:1px solid var(--line);background:#223042;color:var(--txt);cursor:pointer}
  button:active{transform:scale(.97)}.row{display:flex;flex-wrap:wrap;gap:8px;margin-top:8px}
  #stop{width:100%;padding:16px;font-size:20px;font-weight:700;background:var(--bad);border:0}
  #pick{background:#1f6f3a}.sticks{display:flex;justify-content:space-around;gap:10px;margin:12px 0 4px}
  .stick{position:relative;border-radius:16px;background:#0b1118;border:2px solid var(--line);touch-action:none;user-select:none}
  #sy{width:110px;height:210px}#sx{width:210px;height:110px;align-self:center}
  .stick:before{content:"";position:absolute;background:var(--line)}#sy:before{top:50%;left:10%;right:10%;height:1px}#sx:before{left:50%;top:10%;bottom:10%;width:1px}
  .knob{position:absolute;left:50%;top:50%;width:70px;height:70px;margin:-35px 0 0 -35px;border-radius:50%;background:var(--acc);opacity:.85;pointer-events:none}
  .stick small{position:absolute;left:0;right:0;bottom:-20px;text-align:center}
  #jv{text-align:center;color:var(--dim);font-size:13px}input{font:inherit;width:100%;padding:8px;border-radius:8px;border:1px solid var(--line);background:#0b1118;color:var(--txt)}
  .grid2{display:grid;grid-template-columns:1fr 1fr;gap:8px}#msg{margin-top:8px;color:var(--warn);min-height:1.2em}
  .ok{color:var(--ok)}.bad{color:var(--bad)}.warn{color:var(--warn)}small{color:var(--dim)}
  </style></head><body>
  <header><h1>RiverGuard boat</h1><span id="mode" class="pill">...</span><span id="conn" class="pill">offline</span></header>
  <main>
  <section class="card"><h2>Control</h2>
  <button id="stop" onclick="cmd('stop')">STOP (Esc)</button>
  <div class="sticks"><div class="stick" id="sy"><div class="knob"></div><small>forward / back</small></div>
  <div class="stick" id="sx"><div class="knob"></div><small>left / right</small></div></div>
  <div id="jv" style="margin-top:22px">use both thumbs: left stick = speed, right stick = turn. Let go = stop</div>
  <label><small>Joystick max power <b id="pv">40</b>% (of MAX_PCT, soft start on). Keys: W A S D / arrows</small>
  <input id="pw" type="range" min="10" max="100" value="40" oninput="pv.textContent=this.value"></label>
  <div class="row"><button id="pick" onclick="cmd('pick')">PICK: follow trash (Pi)</button></div>
  <div class="grid2" style="margin-top:8px"><label><small>PICK speed %</small><input id="pps" type="number" min="5" max="50" value="20"></label>
  <label><small>Speed follows camera fps</small><select id="pfo"><option value="on">on</option><option value="off">off</option></select></label></div>
  <div class="row"><button onclick="q('pickspeed','p',pps.value)">Set PICK speed</button><button onclick="q('fpsspeed','on',pfo.value)">Set fps mode</button></div>
  <div id="msg"></div>
  </section>

  <section class="card"><h2>Trip A &rarr; B &rarr; A</h2>
  <div class="row"><button onclick="cmd('home')">Set home A here</button><button onclick="cmd('go')">Go to B</button><button onclick="cmd('rth')">Return home</button></div>
  <div class="grid2" style="margin-top:8px"><input id="lat" placeholder="B latitude"><input id="lon" placeholder="B longitude"></div>
  <div class="row"><button onclick="setB()">Set target B</button></div>
  <div class="grid2" style="margin-top:8px">
  <label><small>Auto speed %</small><input id="spd" type="number" min="10" max="50" value="30"></label>
  <label><small>Wait at B (min)</small><input id="wt" type="number" min="0" max="30" value="5"></label></div>
  <div class="row"><button onclick="q('speed','p',spd.value)">Set speed</button><button onclick="q('wait','m',wt.value)">Set wait</button>
  <button onclick="cmd('calh')">Compass cal (by hand)</button><button onclick="cmd('cals')">Compass cal (spin)</button></div>
  </section>

  <section class="card"><h2>Raspberry Pi detector</h2><div class="kv" id="pi"></div></section>
  <section class="card"><h2>Boat</h2><div class="kv" id="boat"></div></section>
  </main>
  <script>
  const $=id=>document.getElementById(id);
  function show(t){$('msg').textContent=t||''}
  async function cmd(c,extra){
    try{const r=await fetch('/cmd?c='+encodeURIComponent(c)+(extra||''));show(await r.text())}
    catch(e){show('No connection to the boat')}
  }
  function q(c,k,v){cmd(c,'&'+k+'='+encodeURIComponent(v))}
  function setB(){cmd('target','&lat='+encodeURIComponent($('lat').value)+'&lon='+encodeURIComponent($('lon').value))}

  // manual drive. held = [left, right] in -1..1. Sent every 100 ms while active (firmware stops 1 s after the last),
  // only one request on the way at a time (no queue = no lag), always the newest value.
  let held=null,timer=null,busy=false,lastSent='';
  function driveTick(force){if(!held||busy)return;const p=+$('pw').value;
    const q='/cmd?c=drive&l='+Math.round(held[0]*p)+'&r='+Math.round(held[1]*p);
    if(q===lastSent&&!force&&Date.now()-driveTick.t<300)return;
    busy=true;lastSent=q;driveTick.t=Date.now();
    fetch(q).catch(()=>{}).finally(()=>{busy=false})}
  driveTick.t=0;
  function startDrive(l,r){held=[l,r];driveTick(true);if(!timer)timer=setInterval(driveTick,100)}
  function endDrive(){if(!held)return;held=null;clearInterval(timer);timer=null;lastSent='';
    const go=()=>fetch('/cmd?c=drive&l=0&r=0').catch(()=>{});busy?setTimeout(go,150):go()}
  // 2 sticks (RC style): left stick = forward/back only, right stick = left/right only. Mixed to the motors.
  const st={y:0,x:0};
  function mix(){let y=st.y,x=st.x;if(Math.abs(y)<0.08)y=0;if(Math.abs(x)<0.08)x=0;   // small dead zone
    let l=y+x,rr=y-x;const k=Math.max(1,Math.abs(l),Math.abs(rr));l/=k;rr/=k;
    if(!l&&!rr&&!stk.y.id&&!stk.x.id){$('jv').textContent='stopped';endDrive();return}
    $('jv').textContent='L '+Math.round(l*$('pw').value)+'%  R '+Math.round(rr*$('pw').value)+'%';
    if(!held)startDrive(l,rr);else held=[l,rr]}
  const stk={y:{el:$('sy'),id:null},x:{el:$('sx'),id:null}};
  for(const ax of ['y','x']){const s=stk[ax],el=s.el,kn=el.querySelector('.knob');
    const mv=e=>{const r=el.getBoundingClientRect();let v=ax==='y'?-(e.clientY-r.top-r.height/2)/(r.height/2-35):(e.clientX-r.left-r.width/2)/(r.width/2-35);
      v=Math.max(-1,Math.min(1,v));st[ax]=v;const px=v*(ax==='y'?r.height/2-35:r.width/2-35);
      kn.style.transform=ax==='y'?'translateY('+(-px)+'px)':'translateX('+px+'px)';mix()};
    const end=e=>{if(e.pointerId!==s.id)return;s.id=null;st[ax]=0;kn.style.transform='';mix()};
    el.addEventListener('pointerdown',e=>{e.preventDefault();s.id=e.pointerId;el.setPointerCapture(s.id);mv(e)});
    el.addEventListener('pointermove',e=>{if(e.pointerId===s.id)mv(e)});
    ['pointerup','pointercancel','lostpointercapture'].forEach(ev=>el.addEventListener(ev,end));}
  const keys={w:[1,1],arrowup:[1,1],s:[-1,-1],arrowdown:[-1,-1],a:[-1,1],arrowleft:[-1,1],d:[1,-1],arrowright:[1,-1]};
  addEventListener('keydown',e=>{const k=e.key.toLowerCase();
    if(k==='escape'){endDrive();cmd('stop');return}
    if(keys[k]&&!e.repeat&&e.target.tagName!=='INPUT'){e.preventDefault();startDrive(...keys[k])}});
  addEventListener('keyup',e=>{if(keys[e.key.toLowerCase()])endDrive()});
  addEventListener('blur',endDrive);
  document.addEventListener('visibilitychange',()=>{if(document.hidden)endDrive()});

  function kv(el,rows){el.innerHTML=rows.map(([k,v,c])=>'<span>'+k+'</span><span class="'+(c||'')+'">'+v+'</span>').join('')}
  async function poll(){
    try{
      const s=await (await fetch('/status',{cache:'no-store'})).json();
      $('conn').textContent='online';$('conn').className='pill ok';
      $('mode').textContent=s.mode+(s.act?' - '+s.act:'');
      if(s.msg&&!$('msg').dataset.lock)show(s.msg);
      const piC=s.pi==='ok'?'ok':s.pi==='lost'?'bad':'warn';
      kv($('pi'),[
        ['Link',s.pi,piC],['Status',s.pst,s.pst==='ok'?'ok':(s.pst==='blocked'||s.pst==='cam'||s.pst==='stop')?'bad':''],
        ['Bearing',s.pst==='ok'?s.pbrg.toFixed(1)+'° (+ = right)':'-'],['Frame age',s.page>=0?s.page+' ms':'-'],
        ['Steer error',s.mode==='PICK'?s.perr+'°':'-'],
        ['Camera fps',s.pfps>0?s.pfps.toFixed(1):'not sent'],['PICK speed',s.pnow+'% (set '+s.ppct+'%, fps rule '+(s.fpsOn?'on':'off')+')']]);
      kv($('boat'),[
        ['GPS',s.fix?'fix, '+s.sats+' sats':'no fix ('+s.sats+' sats)',s.fix?'ok':'bad'],
        ['Position',s.lat.toFixed(6)+', '+s.lon.toFixed(6)],['Speed',s.spd.toFixed(1)+' km/h'],
        ['Heading',s.hdg+'°'+(s.cal?'':' (compass NOT calibrated)'),s.cal?'':'warn'],
        [s.batP>=0?'Battery':'5 V rail',s.ina?s.v.toFixed(2)+' V, '+s.a.toFixed(2)+' A'+(s.batP>=0?' ('+s.batP+'%)':''):'no INA219',s.batP>=0&&s.batP<25?'bad':''],
        ['Motors','L '+s.l+'%  R '+s.r+'%'],['4G',s.lte+(s.csq>=0?' (csq '+s.csq+')':'')],
        ['Home A',s.home?s.hlat.toFixed(6)+', '+s.hlon.toFixed(6):'not set',s.home?'':'warn'],
        ['Target B',s.tgt?s.tlat.toFixed(6)+', '+s.tlon.toFixed(6):'not set'],
        ['To goal',s.dist>=0?s.dist.toFixed(0)+' m':'-'],['Up',s.up+' s']]);
    }catch(e){$('conn').textContent='offline';$('conn').className='pill bad'}
  }
  setInterval(poll,1000);poll();
  </script></body></html>)HTML";

  #endif  // RIVERGUARD_DASHBOARD_PAGE_H
