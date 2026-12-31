#pragma once

// The two pages of the web room server, kept in flash. Everything that came from the mesh or from
// a person is put on the page with textContent only, never as HTML.

static const char ROOM_STYLE[] = R"CSS(
:root{--bg:#f3f6f3;--card:#fff;--fg:#17201a;--mut:#55635a;--line:#d8e0d9;--edge:#7f8d83;--acc:#1f6b3f;--on:#fff;--own:#dcefe1;--soft:#e6efe8;--bad:#b42318;--warn:#8a4b00;--warnbg:#fff1d6}
@media(prefers-color-scheme:dark){:root{--bg:#101512;--card:#19201b;--fg:#e6ece7;--mut:#a0aea4;--line:#2b352e;--edge:#6d7c72;--acc:#86d6a0;--on:#06210f;--own:#1e3d2a;--soft:#223029;--bad:#ff9a8f;--warn:#ffc978;--warnbg:#3a2a10}}
*{box-sizing:border-box}[hidden]{display:none!important}
body{margin:0;font:16px/1.45 system-ui,sans-serif;background:var(--bg);color:var(--fg)}
h1{font-size:1.2rem;margin:0;line-height:1.3;overflow-wrap:anywhere}h2{font-size:1.05rem;margin:0 0 8px}
input,select,button,textarea{font:inherit;color:var(--fg);background:var(--card);border:1px solid var(--edge);border-radius:10px;padding:9px 12px;max-width:100%;min-height:44px}
input,textarea{width:100%}textarea{resize:none;display:block}
input[type=checkbox]{width:22px;height:22px;min-height:0;flex:none;accent-color:var(--acc)}
button{cursor:pointer;border-color:var(--line)}button.p{background:var(--acc);border-color:var(--acc);color:var(--on);font-weight:600}
button.d{color:var(--bad);border-color:currentColor}button.w{width:100%}button.t{border:0;background:none;color:var(--acc);padding:0 8px;font-weight:600}
:focus-visible{outline:3px solid var(--acc);outline-offset:2px}
.card{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:14px;margin-bottom:12px}
label{display:block;margin:10px 0 4px;color:var(--mut);font-size:.9rem}
.row{display:flex;gap:8px;align-items:center;flex-wrap:wrap}.row>.g{flex:1;min-width:0}
.mut{color:var(--mut);font-size:.87rem}.bad{color:var(--bad)}p{margin:0 0 8px}
)CSS";

static const char ROOM_PAGE[] = R"HTML(<!doctype html><html lang="bg"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>MeshCore стая</title><link rel="stylesheet" href="/s.css"><style>
body{height:100vh;height:100dvh;overflow:hidden}
main{height:100%}
#login{max-width:380px;margin:12vh auto 0;width:calc(100% - 24px)}#login h1{margin-bottom:6px}#loginerr{margin:8px 0;min-height:1.45em}
#app{height:100%;display:grid;grid-template:auto auto minmax(0,1fr)/minmax(0,1fr);position:relative}
header{display:flex;align-items:center;gap:8px;padding:6px 6px 6px 16px;min-height:57px;border-bottom:1px solid var(--line);background:var(--card)}
#warn{background:var(--warnbg);color:var(--warn);padding:8px 16px;display:flex;gap:8px;align-items:center}#warn span{flex:1}#warn button{color:inherit;text-decoration:underline}
header .g{flex:1;min-width:0}#where{line-height:1.2}
#menu{border:0;background:none;width:48px;height:44px;padding:0;position:relative;flex:none}#menu svg{display:block;margin:auto}
nav{position:absolute;top:53px;right:8px;z-index:3;min-width:220px;background:var(--card);border:1px solid var(--edge);border-radius:14px;padding:6px;box-shadow:0 8px 28px #0005;display:none}nav.open{display:block}
nav button{width:100%;border:0;background:none;padding:0 14px;display:flex;align-items:center;gap:12px;min-height:48px;text-align:left}
.dot::after{content:"";width:10px;height:10px;border-radius:5px;background:var(--bad);flex:none}#menu.dot::after{position:absolute;top:6px;right:6px}
progress{width:100%;height:12px;accent-color:var(--acc)}
nav svg,#menu svg{width:24px;height:24px;fill:none;stroke:currentColor;stroke-width:2;stroke-linecap:round;stroke-linejoin:round;padding:0}
nav button.on{color:var(--acc);font-weight:700;background:var(--soft)}
#view{min-height:0;grid-row:3}section{height:100%}
section.scroll{overflow-y:auto;padding:12px}.scroll>*{max-width:680px;margin-left:auto;margin-right:auto}
#chat{display:flex;flex-direction:column}
#log{flex:1;min-height:0;overflow-y:auto;display:flex;flex-direction:column;padding:12px}
#log::before{content:"";flex:1 0 0}#older{align-self:center;flex:none;margin-bottom:8px}
.day{align-self:center;color:var(--mut);font-size:.82rem;margin:14px 0 6px;flex:none}
.m{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:7px 12px;max-width:min(85%,560px);align-self:flex-start;white-space:pre-wrap;overflow-wrap:anywhere;margin-top:10px;flex:none}
.m.same{margin-top:3px}.m.own{background:var(--own);border-color:transparent;align-self:flex-end}
.m b{display:block;font-size:.87rem;color:var(--acc)}.m time{float:right;margin:5px 0 0 12px;font-size:.78rem;color:var(--mut)}
#none{flex:1 0 auto;align-self:center;text-align:center;max-width:300px}
#off{text-align:center;margin:4px}
#send{padding:8px 12px;background:var(--card);border-top:1px solid var(--line)}#send .row{flex-wrap:nowrap;align-items:flex-end}
#whoami{justify-content:space-between;min-height:32px}#whoami button{min-height:44px;margin:-6px 0;font-size:.9rem}
#text{max-height:130px}#go{width:52px;padding:0;flex:none}#go svg{width:24px;height:24px;fill:currentColor;display:block;margin:auto}
.item{border-top:1px solid var(--line)}.item:first-child{border-top:0}.item .row{padding:8px 0;min-height:60px}
summary{cursor:pointer;list-style:none}summary::-webkit-details-marker{display:none}
summary::after{content:"";width:9px;height:9px;border:solid var(--mut);border-width:0 2px 2px 0;transform:rotate(45deg);margin:0 6px 4px 4px}[open]>summary::after{transform:rotate(225deg);margin-bottom:-4px}
.item .g{overflow-wrap:anywhere}.acts{display:flex;gap:8px}.item .acts{padding:0 0 12px}.acts button{flex:1}
.tag{display:inline-block;background:var(--soft);border-radius:6px;padding:0 7px;font-size:.8rem;margin-left:6px}.tag.b{color:var(--bad)}.tag.n{background:var(--acc);color:var(--on)}
.hot{border-color:var(--acc);border-width:2px}
dl{display:grid;grid-template-columns:minmax(110px,38%) 1fr;gap:8px 12px;margin:0}dt{color:var(--mut)}dd{margin:0;overflow-wrap:anywhere}
.two{display:grid;grid-template-columns:1fr 1fr;gap:0 12px}
form>button.p{margin-top:12px}.mono{font-family:ui-monospace,monospace;font-size:.85rem;overflow-wrap:anywhere}
.chk{display:flex;gap:12px;align-items:center;color:inherit;font-size:1rem;margin:0;min-height:44px}
#note{position:fixed;left:50%;bottom:84px;transform:translateX(-50%);background:var(--fg);color:var(--bg);padding:10px 16px;border-radius:10px;width:max-content;max-width:92%;z-index:4}
@media(min-width:900px){
#app{grid-template:auto auto minmax(0,1fr)/200px minmax(0,1fr)}header,#warn{grid-column:1/3}
nav{grid-row:3;grid-column:1;position:static;display:block;min-width:0;border:0;border-right:1px solid var(--line);border-radius:0;box-shadow:none;padding:12px 8px}#menu,#where{display:none}
#view{grid-column:2}#log,#send{padding-left:max(16px,calc(50% - 380px));padding-right:max(16px,calc(50% - 380px))}#note{bottom:24px}}
</style></head><body><main>
<form id="login" class="card" hidden><h1>MeshCore стая</h1><p class="mut">Въведете паролата за страницата.</p><label for="pw">Парола</label><input id="pw" type="password" autocomplete="current-password" required>
<p id="loginerr" class="bad" role="alert"></p><button class="p w">Вход</button></form>
<div id="app" hidden>
<header><div class="g"><h1 id="title">MeshCore стая</h1><div id="where" class="mut"></div></div><button id="menu" aria-label="Меню" aria-expanded="false" aria-controls="nav"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 7h16M4 12h16M4 17h16"/></svg></button></header>
<div id="warn" hidden><span>Паролата за страницата е по подразбиране или повредена.</span><button class="t" id="warngo">Смени</button></div>
<nav id="nav" aria-label="Раздели"><button data-t="chat"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 5h16v11H9l-5 4z"/></svg>Чат</button><button data-t="members"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M9 11a3.5 3.5 0 1 0 0-7 3.5 3.5 0 0 0 0 7zM2.5 20c0-4 3-6 6.5-6s6.5 2 6.5 6M16 4.5a3.5 3.5 0 0 1 0 6.5M18.5 14.5c2 .8 3 2.5 3 5.5"/></svg>Членове</button><button data-t="status"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M3 12h4l3-7 4 14 3-7h4"/></svg>Статус</button><button data-t="admin"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 7h9M19 7h1M4 17h1M11 17h9M13 7a3 3 0 1 0 6 0 3 3 0 1 0-6 0M5 17a3 3 0 1 0 6 0 3 3 0 1 0-6 0"/></svg>Админ</button></nav>
<div id="view">
<section id="chat">
<div id="log" role="log" aria-label="Съобщения"><div id="none" class="mut" hidden>Още няма съобщения. Напишете първото или поканете хора от „Членове“.</div><button id="older" hidden>По-стари съобщения</button></div>
<p id="off" class="bad" role="status" hidden>Няма връзка със стаята.</p>
<form id="send"><div id="whoami" class="row"><span class="mut">Пишете като <strong id="as"></strong></span><button type="button" class="t" id="rename">Смени</button></div>
<div id="whobox" hidden><label for="who">Как да ви виждат другите?</label><div class="row" style="margin-bottom:8px"><input id="who" class="g" placeholder="Вашето име" maxlength="24"><button type="button" id="whook">Готово</button></div></div>
<div id="left" class="mut" role="status" hidden></div>
<div class="row"><textarea id="text" class="g" rows="1" placeholder="Съобщение" aria-label="Съобщение"></textarea><button id="go" class="p" aria-label="Изпрати"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M3 20.5v-7l9-1.5-9-1.5v-7L22 12z"/></svg></button></div></form>
</section>
<section id="members" class="scroll" hidden>
<div id="wait" class="card hot" hidden><h2>Искат да влязат</h2><div id="wlist"></div></div>
<div class="card"><h2>Членове <span id="mcount" class="mut"></span></h2><div id="mlist"></div></div>
<div class="card"><h2>Наскоро чути</h2><p class="mut">Ако някого го няма, нека изпрати advert от приложението или да опита да влезе в стаята.</p><div id="hlist"></div></div>
<details class="card"><summary class="row"><h2 class="g" style="margin:0">Добавяне по ключ</h2></summary><form id="addkey"><label for="akey">Публичен ключ (64 hex знака)</label><input id="akey" pattern="[0-9a-fA-F]{64}" title="64 знака: 0–9 и A–F" required autocomplete="off">
<label for="aname">Име (по желание)</label><input id="aname" maxlength="31"><button class="p">Добави</button></form></details>
</section>
<section id="status" class="scroll" hidden><div id="stat"></div></section>
<section id="admin" class="scroll" hidden>
<form id="fname" class="card"><h2>Стая</h2><label for="rname">Име</label><div class="row"><input id="rname" class="g" maxlength="31" required><button class="p">Запази</button></div></form>
<div class="card"><label class="chk"><input id="invite" type="checkbox"><span>Само с покана<br><span class="mut">Изключено: влиза всеки с паролата за гости.</span></span></label></div>
<form id="fradio" class="card"><h2>Радио</h2><p class="mut">Трябва да съвпада с вашата мрежа. Освен мощността важи след рестарт.</p><div class="two">
<div><label for="freq">Честота, MHz</label><input id="freq" inputmode="decimal" required></div>
<div><label for="bw">Ширина (BW), kHz</label><input id="bw" inputmode="decimal" required></div>
<div><label for="sf">SF, 5–12</label><input id="sf" inputmode="numeric" required></div>
<div><label for="cr">CR, 5–8</label><input id="cr" inputmode="numeric" required></div>
<div><label for="tx">Мощност, dBm</label><input id="tx" inputmode="numeric" required></div></div>
<button class="p">Запази</button></form>
<form id="fpw" class="card"><h2>Парола за страницата</h2><label for="newpw">Нова парола (поне 6 знака)</label><div class="row"><input id="newpw" class="g" type="password" minlength="6" maxlength="64" autocomplete="new-password" required><button class="p">Смени</button></div></form>
<div id="fwcard" class="card"><h2>Фърмуер</h2><p>Сега: <span id="fwver"></span></p><p id="fwmsg" class="mut" role="status"></p><progress id="fwbar" max="100" hidden></progress>
<div id="fwacts"><button id="fwget" class="p w" style="margin-bottom:8px" hidden></button><div class="acts"><button id="fwcheck">Провери</button><button id="fwpick">Избери файл</button></div>
<p class="mut" style="margin:8px 0 0">„Провери“ търси издание в GitHub. „Избери файл“ е за ръчна или тестова версия: .bin без „merged“ в името.</p></div><input id="fwfile" type="file" accept=".bin" hidden></div>
<div class="card"><h2>Обяви стаята</h2><p class="mut">За да я видят в приложението си.</p><div class="acts"><button data-do="advert0">Наблизо</button><button data-do="advert">По цялата мрежа</button></div></div>
<div class="card acts"><button id="logout">Изход</button><button data-do="reboot" class="d">Рестарт</button></div>
</section></div>
</div>
<div id="note" role="status" hidden></div>
</main><script>
'use strict';
const $=id=>document.getElementById(id), enc=new TextEncoder();
// the room counts UTF-8 bytes (a Cyrillic letter is two), `maxlength` counts characters: a counter and
// the form's own error message by bytes
const letters=n=>{n=Math.ceil(n/2);return n+(n===1?' буква':' букви')};   // Cyrillic ones
function limit(id,max,raw){const i=$(id),c=el('span','','bad');(i.closest('.row')||i).after(c);
  const check=()=>{const n=enc.encode(raw?i.value:i.value.trim()).length,bad=n>max;
    i.setCustomValidity(bad?'Твърде дълго с '+letters(n-max):'');
    c.textContent=bad?'Твърде дълго с '+letters(n-max):'';c.className='bad'};
  i.addEventListener('input',check);return check}
let tab='', lastMsg=null, first=0, last=0, max=151, busy=false, noteT=0, shown=false;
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
function showLogin(){if($('login').hidden){shown=false;$('app').hidden=true;$('login').hidden=false;$('pw').focus()}}
const plural=(n,a,b)=>n+' '+(n===1?a:b);
function ago(s){return s<0?'още не е чуван':s<60?'току-що':s<3600?'преди '+Math.floor(s/60)+' мин':s<86400?'преди '+Math.floor(s/3600)+' ч':'преди '+plural(Math.floor(s/86400),'ден','дни')}
const dayOf=t=>new Date(t*1000).toDateString(), hour=t=>new Date(t*1000).toLocaleTimeString('bg',{hour:'2-digit',minute:'2-digit'});
function dayName(t){const d=new Date(t*1000),n=new Date(),y=new Date();y.setDate(y.getDate()-1);
  return d.toDateString()===n.toDateString()?'Днес':d.toDateString()===y.toDateString()?'Вчера':d.toLocaleDateString('bg',{weekday:'long',day:'numeric',month:'long'})}
// posts into nodes, with a line for each new day and the name once for posts in a row; `prev`: the post before them
function nodes(posts,prev){const f=document.createDocumentFragment();
  posts.forEach(p=>{
    let name=p.n||p.k, text=p.x;const c=p.w?text.indexOf(': '):-1;
    if(p.w){name=c>0&&c<25?text.slice(0,c):'';if(name)text=text.slice(c+2)}   // the web page puts the name in front
    p.who=(p.w?'w':p.k)+name;
    const day=p.u?'':dayOf(p.t), newDay=day&&(!prev||prev.day!==day);p.day=day||(prev&&prev.day)||'';
    if(newDay)f.append(el('div',dayName(p.t),'day'));
    const same=!newDay&&prev&&prev.who===p.who&&p.t-prev.t<600, m=el('div',undefined,'m'+(p.w?' own':'')+(same?' same':''));
    if(name&&!same)m.append(el('b',name));
    m.append(el('span',text),el('time',p.u?'без час':hour(p.t)));f.append(m);prev=p});
  return f}
async function chat(older){
  if(busy)return;busy=true;
  try{
    const q=older?'?before='+first:last?'?since='+last:'', j=await api('posts'+q), log=$('log');
    max=j.max;$('title').textContent=j.room;count();
    const atEnd=log.scrollHeight-log.scrollTop-log.clientHeight<60;
    if(j.posts.length){
      const a=j.posts[0].t, b=j.posts[j.posts.length-1].t;
      if(older){const h=log.scrollHeight, old=$('older').nextSibling, f=nodes(j.posts,null);
        // the day line that was on top may be there twice now
        if(old&&old.className==='day'&&[...f.querySelectorAll('.day')].some(d=>d.textContent===old.textContent))old.remove();
        $('older').after(f);log.scrollTop+=log.scrollHeight-h;first=a}
      else{log.append(nodes(j.posts,lastMsg));lastMsg=j.posts[j.posts.length-1];if(!first)first=a;if(atEnd||!last)log.scrollTop=log.scrollHeight;last=b}
    }
    $('none').hidden=!!first;
    if(older||!q)$('older').hidden=!j.more;
    else if(j.more)setTimeout(()=>chat(),100);
    $('off').hidden=true;
  }catch(e){if(shown&&e.status!==503)$('off').hidden=false}finally{busy=false}
}
const me=()=>$('who').value.trim(), size=()=>enc.encode((me()?me()+': ':'')+$('text').value.trim()).length;
function count(){const over=size()-max, t=$('text');
  $('left').hidden=over<-40;$('left').textContent=over>0?'Твърде дълго с '+letters(over):'Остават още '+letters(-over);$('left').className=over>0?'bad':'mut';
  t.style.height='auto';t.style.height=t.scrollHeight+2+'px'}
function who(edit){$('as').textContent=me()||'';$('whobox').hidden=!edit;$('whoami').hidden=edit}
function item(title,tags,sub,buttons,open){   // one button: beside the text; more: they open below it
  const more=buttons.length>1, d=el(more?'details':'div',undefined,'item'), r=el(more?'summary':'div',undefined,'row'), g=el('div',undefined,'g'), n=el('div',title);
  tags.forEach(([t,c])=>n.append(el('span',t,'tag '+(c||''))));g.append(n,el('div',sub,'mut'));r.append(g);d.append(r);
  const b=buttons.map(([t,fn,c])=>{const b=el('button',t,c||'');b.onclick=fn;return b});
  if(more){const a=el('div',undefined,'acts');a.append(...b);d.append(a);d.open=open}else r.append(...b);
  return d}
async function change(action,key,name){if(await act('member',{action,key,name:name||''}))members()}
async function members(){
  const j=await act('members');if(!j)return;
  $('mcount').textContent=j.members.length+' от '+j.max;
  const m=$('mlist'), open=[...m.querySelectorAll('[open]')].map(d=>d.dataset.k);m.replaceChildren();
  j.members.forEach(x=>{const tags=[];if(x.un&&!x.b)tags.push([x.un+(x.un===1?' чака':' чакат'),'n']);if(x.a)tags.push(['админ']);if(x.ro)tags.push(['само чете']);if(x.b)tags.push(['блокиран','b']);
    const d=item(x.n||'Без име',tags,ago(x.seen)+' · '+x.k.slice(0,8),
     [[x.b?'Отблокирай':'Блокирай',()=>change(x.b?'unblock':'block',x.k)],
      ['Махни',()=>{if(confirm('Да махна '+(x.n||x.k.slice(0,8))+'?'))change('remove',x.k)},'d']],open.includes(x.k));d.dataset.k=x.k;m.append(d)});
  if(!j.members.length)m.append(el('p','Още няма членове. Добавете някого от списъка по-долу.','mut'));
  j.heard.sort((a,b)=>a.age-b.age);
  const put=(id,list)=>{const h=$(id);h.replaceChildren();list.forEach(x=>h.append(item(x.n||'Без име',[],ago(x.age)+' · '+x.k.slice(0,8),[['Добави',()=>change('add',x.k,x.n),'p']])))};
  const tried=j.heard.filter(x=>x.tried), rest=j.heard.filter(x=>!x.tried);
  put('wlist',tried);$('wait').hidden=!tried.length;put('hlist',rest);
  if(!rest.length)$('hlist').append(el('p','Никой, откакто стаята е пусната.','mut'));
}
const num=(n,d)=>Number(n).toLocaleString('bg',{maximumFractionDigits:d||0}), kb=n=>num(n/1024)+' KB';
async function status(fill,s){
  s=s||await act('status');if(!s)return;
  $('warn').hidden=!s.default_pw;$('title').textContent=s.room;
  const u=s.uptime, sig=s.rssi>=-60?'силен':s.rssi>=-72?'добър':'слаб', groups=[
   ['Стая',[['Работи от',(u>=86400?plural(Math.floor(u/86400),'ден','дни')+' ':'')+Math.floor(u/3600)%24+' ч '+Math.floor(u/60)%60+' мин'],
    ['Часовник',s.clock_ok?new Date(s.clock*1000).toLocaleString('bg',{dateStyle:'medium',timeStyle:'short'}):'не е сверен'],
    ['Съобщения',num(s.posts)+' от '+num(s.posts_max)],['Wi-Fi',s.ssid+', '+sig+' сигнал ('+s.rssi+' dBm)'],['Адрес',s.ip]].concat(s.batt>2500?[['Батерия',num(s.batt/1000,2)+' V']]:[])],
   ['Радио',[['Настройка',num(s.freq,3)+' MHz, BW '+num(s.bw,2)+', SF'+s.sf+', CR'+s.cr],['Мощност',s.tx+' dBm'],['Шум',s.noise+' dBm'],
    ['Ефир за съобщения',num(s.air,1)+'% от позволени '+s.air_max+'% за час'],['Пакети','приети '+num(s.rx)+', изпратени '+num(s.sent)]]],
   ['Устройство',[['Фърмуер',s.ver],['Флаш',kb(s.fs_used)+' от '+kb(s.fs_total)],['Свободна RAM',kb(s.heap)]]]];
  const d=$('stat');d.replaceChildren(...groups.map(([t,rows])=>{const c=el('div',undefined,'card'),l=el('dl');rows.forEach(([a,b])=>l.append(el('dt',a),el('dd',b)));c.append(el('h2',t),l);return c}));
  const k=el('div',undefined,'card');k.append(el('h2','Ключ на стаята'),el('div',s.key,'mono'));d.append(k);
  if(fill){$('rname').value=s.room;['freq','bw','sf','cr','tx'].forEach(k=>$(k).value=s[k]);$('invite').checked=s.invite}
}
// ---- firmware: the room asks GitHub itself, the page only shows how far it is
let fwTimer=0, fwAsked=false;
function fwRestart(){   // wait until the room is back, then load the page of the new firmware
  shown=false;$('fwacts').hidden=true;$('fwbar').hidden=true;$('fwmsg').className='';$('fwmsg').textContent='Готово. Стаята се рестартира, изчакайте около половин минута и влезте пак.';
  const back=()=>fetch('/api/status',{cache:'no-store'}).then(()=>location.reload(),()=>setTimeout(back,2000));setTimeout(back,10000)}
function fwShow(j){
  const busy=['check','get','put'].includes(j.state), dot=!!j.newer;
  $('fwver').textContent=j.ver;$('fwacts').hidden=busy;$('fwbar').hidden=j.state!=='get'&&j.state!=='put';$('fwbar').value=j.pct;
  $('fwget').hidden=!j.tag||j.same;$('fwget').textContent='Инсталирай '+j.tag;$('fwget').dataset.tag=j.tag||'';
  $('fwmsg').className=j.err?'bad':'mut';
  $('fwmsg').textContent=j.err||(j.state==='check'?'Проверявам в GitHub…':j.state==='get'?'Свалям от GitHub: '+j.pct+'%. Не изключвайте стаята.':j.state==='put'?'Качвам файла: '+j.pct+'%. Не изключвайте стаята.':
    !j.checked?'Още не е проверявано за нова версия.':!j.tag?'В GitHub още няма издание за тази стая.':j.same?'Това е най-новото издание.':j.newer?'Има ново издание: '+j.tag:'Последно издание: '+j.tag+'. Тук работи друга версия.');
  $('menu').classList.toggle('dot',dot);$('nav').querySelector('[data-t=admin]').classList.toggle('dot',dot);
  if(dot&&$('admin').firstElementChild!==$('fwcard'))$('admin').prepend($('fwcard'));
  if(j.state==='done')fwRestart()}
async function fw(){
  clearTimeout(fwTimer);let j;
  try{j=await api('fw')}catch(e){if(shown&&e.status!==401)fwTimer=setTimeout(fw,3000);return}
  fwShow(j);if(['check','get','put'].includes(j.state))fwTimer=setTimeout(fw,1500)}
$('fwcheck').onclick=async()=>{if(await act('fwcheck',{auto:0}))fw()};
$('fwget').onclick=async()=>{if(confirm('Да инсталирам '+$('fwget').dataset.tag+'? Съобщенията и настройките остават. Стаята ще се рестартира.')&&await act('fwget',{x:1}))fw()};
$('fwpick').onclick=()=>$('fwfile').click();
$('fwfile').onchange=()=>{const f=$('fwfile').files[0];$('fwfile').value='';if(!f)return;
  if(!f.size){note('Файлът е празен');return}
  if(/merged/i.test(f.name)){note('Това е файлът за първо инсталиране с кабел. Изберете този без „merged“.');return}
  if(!confirm('Да инсталирам '+f.name+'? Съобщенията и настройките остават. Стаята ще се рестартира.'))return;
  clearTimeout(fwTimer);const ver=$('fwver').textContent, x=new XMLHttpRequest(), show=p=>fwShow({state:'put',ver,pct:p});
  // fetch() does not tell how much is sent
  x.open('POST','/api/fwput');x.setRequestHeader('X-Room','1');x.setRequestHeader('Content-Type','application/octet-stream');
  x.upload.onprogress=e=>show(Math.floor(e.loaded*100/e.total));
  x.onload=()=>{if(x.status===200){fwRestart();return}if(x.status===401){showLogin();return}
    let j={};try{j=JSON.parse(x.responseText)}catch(e){}fw().then(()=>{$('fwmsg').className='bad';$('fwmsg').textContent=j.error||'Файлът не е приет'})};
  x.onerror=()=>{$('fwacts').hidden=false;$('fwbar').hidden=true;$('fwmsg').className='bad';$('fwmsg').textContent='Връзката прекъсна. Работи старата версия, опитайте пак.'};
  show(0);x.send(f)};
function refresh(){if(tab==='members')members();else if(tab==='status')status()}
async function start(){
  let s;try{s=await api('status')}catch(e){
    if(e.status!==401){note('Няма връзка със стаята, опитвам пак…');setTimeout(start,4000)}return}
  shown=true;$('login').hidden=true;$('app').hidden=false;who(!me());status(false,s);if(!tab)go('chat');chat();
  if(!fwAsked){fwAsked=true;try{await api('fwcheck',{auto:1})}catch(e){}fw()}
}
const menu=on=>{$('nav').classList.toggle('open',on);$('menu').setAttribute('aria-expanded',on)};
$('menu').onclick=e=>{e.stopPropagation();menu(!$('nav').classList.contains('open'))};
document.addEventListener('click',()=>menu(false));
document.addEventListener('keydown',e=>{if(e.key==='Escape'&&$('nav').classList.contains('open')){menu(false);$('menu').focus()}});
function go(t){tab=t;$('where').textContent={chat:'Чат',members:'Членове',status:'Статус',admin:'Админ'}[t];
  document.querySelectorAll('nav button').forEach(x=>{const on=x.dataset.t===t;x.classList.toggle('on',on);on?x.setAttribute('aria-current','page'):x.removeAttribute('aria-current')});
  ['chat','members','status','admin'].forEach(x=>$(x).hidden=x!==t);
  if(t==='admin'){status(true);fw()}else refresh()}
document.querySelectorAll('nav button').forEach(b=>b.onclick=()=>go(b.dataset.t));
$('warngo').onclick=()=>{go('admin');$('newpw').focus()};
$('login').onsubmit=async e=>{e.preventDefault();$('loginerr').textContent='';
  try{await api('login',{password:$('pw').value});$('pw').value='';start()}catch(x){$('loginerr').textContent=x.message;$('pw').select()}};
$('send').onsubmit=async e=>{e.preventDefault();const text=$('text').value.trim();if(!text)return;
  if(!$('whobox').hidden)saveWho();
  if(enc.encode(me()).length>24||size()>max){count();return}
  $('go').disabled=true;const ok=await act('post',{name:me(),text});$('go').disabled=false;
  if(ok){$('text').value='';count();$('text').focus();$('log').scrollTop=$('log').scrollHeight;chat()}};
// on a phone Enter is a new line, as in other chat apps
$('text').onkeydown=e=>{if(e.key==='Enter'&&!e.shiftKey&&!matchMedia('(pointer:coarse)').matches){e.preventDefault();$('send').requestSubmit()}};
function saveWho(){if(enc.encode(me()).length>24){note('Името е твърде дълго');return}localStorage.setItem('who',me());who(!me());count()}
$('text').oninput=count;$('who').oninput=count;$('who').value=localStorage.getItem('who')||'';
$('whook').onclick=()=>{saveWho();if(me())$('text').focus()};$('who').onkeydown=e=>{if(e.key==='Enter'){e.preventDefault();$('whook').click()}};
$('rename').onclick=()=>{who(true);$('who').focus()};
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
main{max-width:480px;margin:0 auto;padding:16px 12px}h1{margin-bottom:12px}h2{margin:0}
#nets{margin-top:10px}#nets button{display:flex;gap:8px;justify-content:space-between;align-items:center;width:100%;text-align:left;margin-bottom:8px}#nets button span:first-child{overflow-wrap:anywhere}
#nets button.on{border-color:var(--acc);box-shadow:inset 0 0 0 1px var(--acc)}
form .p{margin-top:16px}
</style></head><body><main>
<h1>Свържете стаята с домашния Wi-Fi</h1>
<div class="card"><div class="row"><h2 class="g">1. Изберете мрежа</h2><button id="again">Търси пак</button></div><div id="nets" class="mut">Търсене…</div></div>
<form id="f" class="card"><h2>2. Въведете паролите</h2>
<div id="oldbox" hidden><label for="auth">Текуща парола на стаята</label><input id="auth" type="password" autocomplete="current-password"></div>
<label for="ssid">Име на мрежата</label><input id="ssid" maxlength="32" required>
<label for="pass">Wi-Fi парола</label><input id="pass" type="password" maxlength="64">
<label for="webpw" id="webl">Нова парола за уеб страницата (по желание)</label><input id="webpw" type="password" minlength="6" maxlength="64" autocomplete="new-password">
<label class="row" style="color:inherit;min-height:44px"><input id="show" type="checkbox">Покажи паролите</label>
<p id="out" class="bad" role="alert"></p><button class="p w">Запази и свържи</button></form>
</main><script>
'use strict';
const $=id=>document.getElementById(id), enc=new TextEncoder();
// the room counts UTF-8 bytes, `maxlength` counts characters
[['ssid',32],['pass',64],['webpw',64]].forEach(([id,max])=>{const i=$(id),c=document.createElement('span');i.after(c);
  i.addEventListener('input',()=>{const n=enc.encode(i.value).length,bad=n>max;
    i.setCustomValidity(bad?'Твърде дълго':'');
    c.textContent=bad?'Твърде дълго':'';c.className='bad'})});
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
    j.nets.forEach(n=>{const b=document.createElement('button');b.type='button';const t=document.createElement('span'),q=document.createElement('span');q.className='mut';t.textContent=n.s;
      q.textContent=(n.o?'без парола, ':'')+(n.r>=-60?'силен':n.r>=-72?'добър':'слаб')+' сигнал';b.append(t,q);
      b.onclick=()=>{box.querySelectorAll('button').forEach(x=>x.classList.toggle('on',x===b));$('ssid').value=n.s;$('ssid').dispatchEvent(new Event('input'));$('pass').focus()};box.append(b)});
    if(!j.nets.length)box.textContent='Няма намерени мрежи.';
  }catch(e){box.textContent=e.message;setTimeout(()=>scan(),3000)}
}
$('show').onchange=()=>['pass','webpw','auth'].forEach(i=>$(i).type=$('show').checked?'text':'password');
$('again').onclick=()=>scan(true);
$('f').onsubmit=async e=>{e.preventDefault();$('out').textContent='';
  try{await api('setup',{ssid:$('ssid').value,pass:$('pass').value,webpw:$('webpw').value,auth:$('auth').value});
    $('f').replaceChildren(Object.assign(document.createElement('p'),{textContent:'Записано. Стаята се рестартира. Върнете се в домашната мрежа и отворете http://room.local'}))}
  catch(x){$('out').textContent=x.message}};
api('setup').then(j=>{$('oldbox').hidden=!j.auth;$('auth').required=j.auth;
  if(j.needpw){$('webl').textContent='Парола за уеб страницата';$('webpw').required=true}});
scan();
</script></body></html>)HTML";
