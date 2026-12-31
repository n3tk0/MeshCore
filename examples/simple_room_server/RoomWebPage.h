#pragma once

// The two pages of the web room server, kept in flash. Everything that came from the mesh or from
// a person is put on the page with textContent only, never as HTML.

static const char ROOM_STYLE[] = R"CSS(
:root{--bg:#f4f5f7;--card:#fff;--fg:#1b1f24;--mut:#667085;--line:#dde1e7;--acc:#0b6bcb;--on:#fff;--own:#e4f0fc;--bad:#b42318}
@media(prefers-color-scheme:dark){:root{--bg:#111418;--card:#1a1f26;--fg:#e8ebef;--mut:#98a2b3;--line:#2c343f;--acc:#4ea1f3;--on:#06121f;--own:#17314a;--bad:#ff8a80}}
*{box-sizing:border-box}[hidden]{display:none!important}
body{margin:0;font:16px/1.45 system-ui,sans-serif;background:var(--bg);color:var(--fg)}
main{max-width:720px;margin:0 auto;padding:12px}
h1{font-size:1.15rem;margin:4px 0 10px}h2{font-size:1rem;margin:0 0 8px}
input,select,button,textarea{font:inherit;color:var(--fg);background:var(--card);border:1px solid var(--line);border-radius:8px;padding:9px 11px;max-width:100%}
input,textarea{width:100%}textarea{resize:vertical;min-height:44px}
button{cursor:pointer}button.p{background:var(--acc);border-color:var(--acc);color:var(--on);font-weight:600}
button.d{color:var(--bad)}button.s{padding:4px 10px;font-size:.9rem}
.card{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:12px;margin-bottom:12px}
label{display:block;margin:8px 0 3px;color:var(--mut);font-size:.9rem}
.row{display:flex;gap:8px;align-items:center;flex-wrap:wrap}.row>.g{flex:1;min-width:0}
.mut{color:var(--mut);font-size:.85rem}.bad{color:var(--bad)}
)CSS";

static const char ROOM_PAGE[] = R"HTML(<!doctype html><html lang="bg"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>MeshCore стая</title><link rel="stylesheet" href="/s.css"><style>
nav{display:flex;gap:4px;margin-bottom:12px}nav button{flex:1;padding:8px 2px}nav button.on{background:var(--acc);border-color:var(--acc);color:var(--on)}
#log{height:calc(100vh - 360px);height:calc(100dvh - 360px);min-height:220px;overflow-y:auto;display:flex;flex-direction:column;gap:6px;padding:2px}
.m{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:6px 10px;max-width:88%;align-self:flex-start;white-space:pre-wrap;overflow-wrap:anywhere}
.m.own{background:var(--own);align-self:flex-end}.m b{font-size:.85rem;color:var(--acc);margin-right:6px}
.item{display:flex;gap:8px;align-items:center;flex-wrap:wrap;padding:8px 0;border-top:1px solid var(--line)}.item:first-child{border-top:0}
.item .g{flex:1;min-width:150px;overflow-wrap:anywhere}
dl{display:grid;grid-template-columns:auto 1fr;gap:4px 14px;margin:0}dt{color:var(--mut)}dd{margin:0;overflow-wrap:anywhere}
#note{position:fixed;left:50%;bottom:14px;transform:translateX(-50%);background:var(--fg);color:var(--bg);padding:8px 14px;border-radius:8px;max-width:92%}
</style></head><body><main>
<h1 id="title">MeshCore стая</h1>
<form id="login" class="card" hidden><label for="pw">Парола</label><input id="pw" type="password" autocomplete="current-password" required>
<div class="row" style="margin-top:10px"><button class="p">Вход</button></div></form>
<div id="app" hidden>
<div id="warn" class="card bad" hidden>Паролата за страницата още е тази по подразбиране (или записаната е повредена). Задайте нова в „Админ“.</div>
<nav><button data-t="chat" class="on">Чат</button><button data-t="members">Членове</button><button data-t="status">Статус</button><button data-t="admin">Админ</button></nav>
<section id="chat">
<div class="row" style="justify-content:center"><button id="older" class="s" hidden>По-стари</button></div>
<div id="log" role="log" aria-label="Съобщения"></div><p id="off" class="bad" hidden>Няма връзка със стаята.</p>
<div class="card" style="margin-top:8px"><div class="row"><input id="who" class="g" placeholder="Вашето име (по желание)" aria-label="Вашето име" maxlength="24"><span id="left" class="mut"></span></div>
<form id="send" class="row" style="margin-top:8px"><textarea id="text" class="g" rows="1" placeholder="Съобщение" aria-label="Съобщение"></textarea><button class="p">Изпрати</button></form></div>
</section>
<section id="members" hidden>
<div class="card"><h2>Членове <span id="mcount" class="mut"></span></h2><div id="mlist"></div></div>
<div class="card"><h2>Добавяне по ключ</h2><form id="addkey"><label for="akey">Публичен ключ (64 hex знака)</label><input id="akey" pattern="[0-9a-fA-F]{64}" required autocomplete="off">
<label for="aname">Име (по желание)</label><input id="aname" maxlength="31"><div class="row" style="margin-top:10px"><button class="p">Добави</button></div></form></div>
<div class="card"><h2>Наскоро чути</h2><p class="mut">Ако някого го няма, нека изпрати „advert“ от приложението.</p><div id="hlist"></div></div>
</section>
<section id="status" hidden><div class="card"><dl id="stat"></dl></div></section>
<section id="admin" hidden>
<form id="fname" class="card"><h2>Име на стаята</h2><div class="row"><input id="rname" class="g" maxlength="31" required><button class="p">Запази</button></div></form>
<form id="fradio" class="card"><h2>Радио</h2><p class="mut">Трябва да съвпада с вашата мрежа. Честота, BW, SF и CR важат след рестарт.</p>
<label for="freq">Честота (MHz)</label><input id="freq" inputmode="decimal" required>
<label for="bw">Bandwidth (kHz)</label><input id="bw" inputmode="decimal" required>
<label for="sf">Spreading factor (5–12)</label><input id="sf" inputmode="numeric" required>
<label for="cr">Coding rate (5–8)</label><input id="cr" inputmode="numeric" required>
<label for="tx">Мощност (dBm)</label><input id="tx" inputmode="numeric" required>
<div class="row" style="margin-top:10px"><button class="p">Запази</button></div></form>
<div class="card"><h2>Достъп</h2><label class="row" style="color:inherit"><input id="invite" type="checkbox" style="width:auto">Само с покана (членове и администратор)</label></div>
<form id="fpw" class="card"><h2>Парола за уеб страницата</h2><input id="newpw" type="password" minlength="6" maxlength="64" autocomplete="new-password" placeholder="Нова парола" required>
<div class="row" style="margin-top:10px"><button class="p">Смени</button></div></form>
<div class="card row"><button data-do="advert">Advert (flood)</button><button data-do="advert0">Advert (наблизо)</button><button data-do="reboot" class="d">Рестарт</button><button id="logout">Изход</button></div>
</section>
</div>
<div id="note" hidden></div>
</main><script>
'use strict';
const $=id=>document.getElementById(id), enc=new TextEncoder();
// the room counts UTF-8 bytes (a Cyrillic letter is two), `maxlength` counts characters: a counter and
// the form's own error message by bytes
function limit(id,max,raw){const i=$(id),c=el('span','','mut');i.after(c);
  const check=()=>{const n=enc.encode(raw?i.value:i.value.trim()).length,bad=n>max;
    i.setCustomValidity(bad?'Твърде дълго: '+n+' от '+max+' байта':'');
    c.textContent=n?n+'/'+max+' байта':'';c.className=bad?'bad':'mut'};
  i.addEventListener('input',check);return check}
let tab='chat', first=0, last=0, max=151, busy=false, noteT=0, shown=false;
function el(tag,text,cls){const e=document.createElement(tag);if(text!==undefined)e.textContent=text;if(cls)e.className=cls;return e}
function note(t){const n=$('note');n.textContent=t;n.hidden=false;clearTimeout(noteT);noteT=setTimeout(()=>n.hidden=true,4000)}
async function api(path,data){
  const o={headers:{'X-Room':'1'}};
  if(data){o.method='POST';o.body=new URLSearchParams(data)}
  const r=await fetch('/api/'+path,o), j=await r.json().catch(()=>({}));
  if(r.status===401&&path!=='login')showLogin();
  if(!r.ok)throw Object.assign(new Error(j.error||('HTTP '+r.status)),{status:r.status});
  return j;
}
async function act(path,data,ok){try{const j=await api(path,data);if(ok)note(ok);return j}catch(e){note(e.message);return null}}
function showLogin(){shown=false;$('app').hidden=true;$('login').hidden=false}
function ago(s){return s<0?'не е чуван':s<60?'преди '+s+' с':s<3600?'преди '+Math.floor(s/60)+' мин':s<86400?'преди '+Math.floor(s/3600)+' ч':'преди '+Math.floor(s/86400)+' дни'}
function when(t){const d=new Date(t*1000),h=d.toLocaleTimeString('bg',{hour:'2-digit',minute:'2-digit'});
  return d.toDateString()===new Date().toDateString()?h:d.toLocaleDateString('bg',{day:'numeric',month:'short'})+' '+h}
function msg(p){const m=el('div',undefined,'m'+(p.w?' own':''));
  if(!p.w)m.append(el('b',p.n||p.k));m.append(el('span',p.x),el('div',p.u?'без точен час':when(p.t),'mut'));return m}
async function chat(older){
  if(busy)return;busy=true;
  try{
    const q=older?'?before='+first:last?'?since='+last:'', j=await api('posts'+q), log=$('log');
    max=j.max;$('title').textContent=j.room;count();
    const atEnd=log.scrollHeight-log.scrollTop-log.clientHeight<40, frag=document.createDocumentFragment();
    j.posts.forEach(p=>frag.append(msg(p)));
    if(j.posts.length){
      const a=j.posts[0].t, b=j.posts[j.posts.length-1].t;
      if(older){const h=log.scrollHeight;log.prepend(frag);log.scrollTop+=log.scrollHeight-h;first=a}
      else{log.append(frag);if(!first)first=a;if(atEnd||!last)log.scrollTop=log.scrollHeight;last=b}
    }
    if(older||!q)$('older').hidden=!j.more;
    else if(j.more)setTimeout(()=>chat(),100);
    $('off').hidden=true;
  }catch(e){if(shown&&e.status!==503)$('off').hidden=false}finally{busy=false}
}
function count(){const w=$('who').value.trim(),n=enc.encode((w?w+': ':'')+$('text').value).length;
  const nw=enc.encode(w).length;
  $('left').textContent=nw>24?'Името: '+nw+'/24 байта':n+'/'+max+' байта';$('left').className=n>max||nw>24?'bad':'mut'}
function item(title,sub,buttons){const d=el('div',undefined,'item'),g=el('div',undefined,'g');g.append(el('div',title),el('div',sub,'mut'));d.append(g);
  buttons.forEach(([t,fn,c])=>{const b=el('button',t,'s '+(c||''));b.onclick=fn;d.append(b)});return d}
async function change(action,key,name){if(await act('member',{action,key,name:name||''}))members()}
async function members(){
  const j=await act('members');if(!j)return;
  $('mcount').textContent=j.members.length+'/'+j.max+(j.invite?'':' (поканата е изключена)');
  const m=$('mlist');m.replaceChildren();
  j.members.forEach(x=>m.append(item((x.n||'(без име)')+(x.a?' · админ':'')+(x.b?' · блокиран':'')+(x.ro?' · само чете':''),
    x.k.slice(0,12)+' · '+ago(x.seen)+' · непрочетени: '+x.un,
    [[x.b?'Отблокирай':'Блокирай',()=>change(x.b?'unblock':'block',x.k)],
     ['Махни',()=>{if(confirm('Да махна '+(x.n||x.k.slice(0,12))+'?'))change('remove',x.k)},'d']])));
  if(!j.members.length)m.append(el('div','Още няма членове.','mut'));
  const h=$('hlist'),types=['','чат','репитър','стая','сензор'];h.replaceChildren();
  j.heard.sort((a,b)=>(b.tried-a.tried)||((a.type>1)-(b.type>1))||(a.age-b.age));
  j.heard.forEach(x=>h.append(item(x.n||'(без име)',x.k.slice(0,12)+' · '+(types[x.type]?types[x.type]+' · ':'')+ago(x.age)+(x.tried?' · опита да влезе':''),
    [['Добави',()=>change('add',x.k,x.n),'p']])));
  if(!j.heard.length)h.append(el('div','Нищо чуто след рестарта.','mut'));
}
function kb(n){return (n/1024).toFixed(0)+' KB'}
async function status(fill,s){
  s=s||await act('status');if(!s)return;
  $('warn').hidden=!s.default_pw;$('title').textContent=s.room;
  const u=s.uptime, rows=[['Работи',Math.floor(u/86400)+' д '+Math.floor(u/3600)%24+' ч '+Math.floor(u/60)%60+' мин'],
   ['Часовник',s.clock_ok?new Date(s.clock*1000).toLocaleString('bg'):'не е сверен'],
   ['Ефир за постове',s.air+'% от най-много '+s.air_max+'% (последен час)'],
   ['Батерия',s.batt>2500?(s.batt/1000).toFixed(2)+' V':'—'],
   ['Радио',s.freq+' MHz, BW '+s.bw+', SF'+s.sf+', CR'+s.cr+', '+s.tx+' dBm'],
   ['Шумов праг',s.noise+' dBm'],['Пакети','приети '+s.rx+', изпратени '+s.sent],
   ['Постове',s.posts+'/'+s.posts_max],['Флаш',kb(s.fs_used)+' от '+kb(s.fs_total)],['Свободна RAM',kb(s.heap)],
   ['Wi-Fi',s.ssid+' ('+s.rssi+' dBm), '+s.ip],['Фърмуер',s.ver],['Ключ на стаята',s.key]];
  const d=$('stat');d.replaceChildren();rows.forEach(([a,b])=>d.append(el('dt',a),el('dd',String(b))));
  if(fill){$('rname').value=s.room;['freq','bw','sf','cr','tx'].forEach(k=>$(k).value=s[k]);$('invite').checked=s.invite}
}
function refresh(){if(tab==='members')members();else if(tab==='status')status()}
async function start(){
  let s;try{s=await api('status')}catch(e){
    if(e.status!==401){note('Няма връзка със стаята, опитвам пак…');setTimeout(start,4000)}return}
  shown=true;$('login').hidden=true;$('app').hidden=false;status(false,s);chat();
}
document.querySelectorAll('nav button').forEach(b=>b.onclick=()=>{
  tab=b.dataset.t;document.querySelectorAll('nav button').forEach(x=>x.classList.toggle('on',x===b));
  ['chat','members','status','admin'].forEach(t=>$(t).hidden=t!==tab);
  if(tab==='admin')status(true);else refresh();
});
$('login').onsubmit=async e=>{e.preventDefault();if(await act('login',{password:$('pw').value})){$('pw').value='';start()}};
$('send').onsubmit=async e=>{e.preventDefault();const text=$('text').value.trim();if(!text)return;
  const who=$('who').value.trim();
  if(enc.encode(who).length>24){note('Името е твърде дълго (най-много 24 байта)');return}
  if(enc.encode((who?who+': ':'')+text).length>max){note('Съобщението е твърде дълго (най-много '+max+' байта)');return}
  if(await act('post',{name:$('who').value.trim(),text})){$('text').value='';localStorage.setItem('who',$('who').value);count();chat()}};
$('text').onkeydown=e=>{if(e.key==='Enter'&&!e.shiftKey){e.preventDefault();$('send').requestSubmit()}};
$('text').oninput=$('who').oninput=count;$('who').value=localStorage.getItem('who')||'';
$('older').onclick=()=>chat(true);
const checkName=limit('aname',31);limit('rname',31);limit('newpw',64,true);   // a password is sent as typed
$('akey').oninput=()=>{$('akey').value=$('akey').value.replace(/\s+/g,'')};
$('addkey').onsubmit=async e=>{e.preventDefault();if(await act('member',{action:'add',key:$('akey').value.trim(),name:$('aname').value.trim()},'Добавен')){$('akey').value=$('aname').value='';checkName();members()}};
$('fname').onsubmit=async e=>{e.preventDefault();await act('settings',{name:$('rname').value.trim()},'Записано')};
$('fradio').onsubmit=async e=>{e.preventDefault();const d={};['freq','bw','sf','cr','tx'].forEach(k=>d[k]=$(k).value.trim().replace(',','.'));
  const j=await act('settings',d,'Записано');if(j&&j.reboot)note('Записано. Рестартирайте, за да заработи.')};
$('invite').onchange=()=>act('settings',{invite:$('invite').checked?'on':'off'},'Записано');
$('fpw').onsubmit=async e=>{e.preventDefault();if(await act('settings',{webpw:$('newpw').value},'Паролата е сменена'))$('newpw').value=''};
document.querySelectorAll('[data-do]').forEach(b=>b.onclick=()=>{if(b.dataset.do!=='reboot'||confirm('Рестарт на стаята?'))act('action',{do:b.dataset.do},'Готово')});
$('logout').onclick=async()=>{await act('logout',{x:1});showLogin()};
setInterval(()=>{if(shown&&!document.hidden&&tab==='chat')chat()},3000);
setInterval(()=>{if(shown&&!document.hidden)refresh()},10000);
start();
</script></body></html>)HTML";

static const char ROOM_SETUP_PAGE[] = R"HTML(<!doctype html><html lang="bg"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Настройка на стаята</title><link rel="stylesheet" href="/s.css"><style>
#nets button{display:block;width:100%;text-align:left;margin-bottom:6px;overflow-wrap:anywhere}
</style></head><body><main>
<h1>MeshCore стая: свързване към Wi-Fi</h1>
<div class="card"><div class="row"><h2 class="g">Мрежи</h2><button id="again" class="s">Търси пак</button></div><div id="nets" class="mut">Търсене…</div></div>
<form id="f" class="card">
<div id="oldbox" hidden><label for="auth">Текуща парола на стаята</label><input id="auth" type="password" autocomplete="current-password"></div>
<label for="ssid">Име на мрежата</label><input id="ssid" maxlength="32" required>
<label for="pass">Wi-Fi парола</label><input id="pass" type="password" maxlength="64">
<label for="webpw" id="webl">Нова парола за уеб страницата (по желание)</label><input id="webpw" type="password" minlength="6" maxlength="64" autocomplete="new-password">
<div class="row" style="margin-top:12px"><button class="p">Запази и свържи</button></div>
<p id="out" class="bad"></p></form>
</main><script>
'use strict';
const $=id=>document.getElementById(id), enc=new TextEncoder();
// the room counts UTF-8 bytes, `maxlength` counts characters
[['ssid',32],['pass',64],['webpw',64]].forEach(([id,max])=>{const i=$(id),c=document.createElement('span');i.after(c);
  i.addEventListener('input',()=>{const n=enc.encode(i.value).length,bad=n>max;
    i.setCustomValidity(bad?'Твърде дълго: '+n+' от '+max+' байта':'');
    c.textContent=bad?n+'/'+max+' байта':'';c.className='bad'})});
async function api(path,data){
  const o={headers:{'X-Room':'1'}};
  if(data){o.method='POST';o.body=new URLSearchParams(data)}
  const r=await fetch('/api/'+path,o), j=await r.json().catch(()=>({}));
  if(!r.ok)throw new Error(j.error||('HTTP '+r.status));
  return j;
}
async function scan(again){
  const box=$('nets');
  try{
    const j=await api('scan'+(again?'?again=1':''));
    if(!j.nets){box.textContent='Търсене…';setTimeout(()=>scan(),2000);return}
    box.replaceChildren();
    j.nets.forEach(n=>{const b=document.createElement('button');b.type='button';b.textContent=n.s+'  ('+n.r+' dBm'+(n.o?', отворена':'')+')';
      b.onclick=()=>{$('ssid').value=n.s;$('ssid').dispatchEvent(new Event('input'));$('pass').focus()};box.append(b)});
    if(!j.nets.length)box.textContent='Няма намерени мрежи.';
  }catch(e){box.textContent=e.message;setTimeout(()=>scan(),3000)}
}
$('again').onclick=()=>scan(true);
$('f').onsubmit=async e=>{e.preventDefault();$('out').textContent='';
  try{await api('setup',{ssid:$('ssid').value,pass:$('pass').value,webpw:$('webpw').value,auth:$('auth').value});
    $('f').replaceChildren(Object.assign(document.createElement('p'),{textContent:'Записано. Стаята се рестартира. Върнете се в домашната мрежа и отворете http://room.local'}))}
  catch(x){$('out').textContent=x.message}};
api('setup').then(j=>{$('oldbox').hidden=!j.auth;$('auth').required=j.auth;
  if(j.needpw){$('webl').textContent='Парола за уеб страницата';$('webpw').required=true}});
scan();
</script></body></html>)HTML";
