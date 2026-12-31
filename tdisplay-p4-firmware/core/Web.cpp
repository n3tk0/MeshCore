// SPDX-License-Identifier: GPL-3.0-only
#include "Web.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <algorithm>

namespace l2 {

static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static std::string plain(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '%' && i + 2 < s.size() && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0) { o += (char)(hex(s[i + 1]) << 4 | hex(s[i + 2])); i += 2; }
    else o += s[i];
  }
  return o;
}
static uint32_t number(const std::string& s) {
  uint64_t v = 0;
  for (char c : s) { if (c < '0' || c > '9' || v > 0xFFFFFFFF) return 0; v = v * 10 + c - '0'; }
  return v > 0xFFFFFFFF ? 0 : v;
}

bool webAsk(const char* h, size_t n, WebAsk& out) {
  out = WebAsk();
  std::string s(h, n); size_t e = s.find("\r\n");
  if (e == std::string::npos) return false;
  std::string line = s.substr(0, e); size_t a = line.find(' '), b = line.rfind(' ');
  if (a == std::string::npos || b <= a + 1 || line.compare(b, 6, " HTTP/")) return false;
  out.method = line.substr(0, a); std::string url = line.substr(a + 1, b - a - 1);
  if (url[0] != '/') return false;
  size_t q = url.find('?'); out.path = url.substr(0, q);
  while (q != std::string::npos) {
    size_t next = url.find('&', q + 1); std::string p = url.substr(q + 1, next == std::string::npos ? next : next - q - 1); size_t eq = p.find('=');
    if (eq != std::string::npos) {
      std::string k = p.substr(0, eq), v = plain(p.substr(eq + 1));
      if (k == "name") out.name = v; else if (k == "dir") out.dir = v; else if (k == "t") out.ticket = v; else if (k == "at") out.at = number(v); else if (k == "size") out.size = number(v); else if (k == "stamp") out.stamp = number(v);
    }
    q = next;
  }
  for (size_t i = e + 2; i < s.size(); ) {
    e = s.find("\r\n", i); if (e == std::string::npos || e == i) break;
    size_t c = s.find(':', i);
    if (c < e) {
      std::string k = s.substr(i, c - i), v = s.substr(c + 1, e - c - 1); size_t g = v.find_first_not_of(' '); v = g == std::string::npos ? "" : v.substr(g);
      while (!v.empty() && v.back() == ' ') v.pop_back();
      if (!strcasecmp(k.c_str(), "X-Code")) out.code = v; else if (!strcasecmp(k.c_str(), "Content-Length")) out.length = number(v);
      else if (!strcasecmp(k.c_str(), "Range") && !v.compare(0, 6, "bytes=") && v.find(',') == std::string::npos) {
        size_t d = v.find('-', 6); std::string a = v.substr(6, d == std::string::npos ? d : d - 6), z = d == std::string::npos ? "" : v.substr(d + 1);
        if (d != std::string::npos && !a.empty()) { out.ranged = true; out.from = number(a); out.to = z.empty() ? 0xFFFFFFFF : number(z); }     // "the last n bytes" is not for us: it gets all of it
      }
    }
    i = e + 2;
  }
  return true;
}

static bool odd(char c) { return (uint8_t)c < 32 || c == 127 || strchr(":*?\"<>|\\", c); }
std::string webSafe(const std::string& name) {
  size_t slash = name.find_last_of("/\\"); std::string s = slash == std::string::npos ? name : name.substr(slash + 1), safe;
  for (char c : s) safe += odd(c) ? '_' : c;
  while (!safe.empty() && (safe[0] == '.' || safe[0] == ' ')) safe.erase(0, 1);
  while (!safe.empty() && (safe.back() == '.' || safe.back() == ' ')) safe.pop_back();
  return safe;
}
bool webPath(std::string& p) {
  while (!p.empty() && p[0] == '/') p.erase(0, 1);
  while (!p.empty() && p.back() == '/') p.pop_back();
  if (p.size() > 240) return false;
  for (char c : p) if (odd(c)) return false;
  for (size_t i = 0; i < p.size(); ) { size_t e = std::min(p.find('/', i), p.size()); if (e == i || p[i] == '.') return false; i = e + 1; }     // no "..", no empty step
  return true;
}
static std::string cut(const std::string& s, size_t most) {       // the end of the name stays
  if (s.size() <= most) return s;
  size_t dot = s.rfind('.'); std::string end = dot == std::string::npos || !dot || s.size() - dot > 9 ? "" : s.substr(dot);
  size_t k = most - end.size(); while (k && ((uint8_t)s[k] & 0xC0) == 0x80) k--;
  return s.substr(0, k) + end;
}
WebKind webPlace(const std::string& dir, const std::string& name, std::string& to) {
  WebKind k = webKind(name, to);
  const bool map = k == WK_MAP || k == WK_GARMIN || k == WK_HEIGHTS;
  if (dir.empty() ? map || k == WK_TRACK || (k == WK_FIRMWARE && !strncasecmp(to.c_str(), "tdisplay-p4", 11)) : (map && !strcasecmp(dir.c_str(), "maps")) || (k == WK_TRACK && !strcasecmp(dir.c_str(), "tracks"))) return k;
  to = cut(webSafe(name), 120);
  if (to.empty() || webHides(to)) return WK_NONE;
  if (!dir.empty()) to = dir + "/" + to;
  return WK_FILE;
}
bool webHides(const std::string& n) {
  if (n.empty() || n[0] == '.' || !strcasecmp(n.c_str(), "System Volume Information")) return true;
  return n.size() == 21 && (!n.compare(16, 5, ".part") || !n.compare(16, 5, ".down")) && n.find_first_not_of("0123456789abcdef") == 16;
}
std::string webList(const std::vector<WebFile>& l, bool more) {
  std::string o = more ? "{\"more\":1,\"items\":[" : "{\"items\":["; char b[24];
  for (size_t i = 0; i < l.size(); i++) { snprintf(b, sizeof(b), "\",%u,%d]", (unsigned)l[i].size, l[i].dir); o += (i ? ",[\"" : "[\"") + webText(l[i].name) + b; }
  return o + "]}";
}
std::string webPercent(const std::string& s) {
  std::string o; char b[4];
  for (char c : s) if ((c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || (c && strchr("-_.", c))) o += c; else { snprintf(b, sizeof(b), "%%%02X", (uint8_t)c); o += b; }
  return o;
}

WebKind webKind(const std::string& name, std::string& safe) {
  safe = webSafe(name);
  size_t dot = safe.rfind('.');
  if (dot == std::string::npos || !dot) return WK_NONE;
  std::string end = safe.substr(dot); const char* e = end.c_str();
  if (safe.size() > 60) { size_t k = 60 - end.size(); if (end.size() > 5) return WK_NONE; while (k && ((uint8_t)safe[k] & 0xC0) == 0x80) k--; safe = safe.substr(0, k) + end; }
  return !strcasecmp(e, ".l2m") ? WK_MAP : !strcasecmp(e, ".img") ? WK_GARMIN : !strcasecmp(e, ".gpx") ? WK_TRACK : !strcasecmp(e, ".bin") ? WK_FIRMWARE : !strcasecmp(e, ".l2h") ? WK_HEIGHTS : WK_NONE;
}
std::string webPart(const std::string& name, uint32_t size, uint32_t stamp) {
  uint32_t h = 2166136261u; auto mix = [&](uint8_t b) { h = (h ^ b) * 16777619u; };
  for (char c : name) mix(c);
  for (int i = 0; i < 4; i++) mix(stamp >> 8 * i);
  char b[32]; snprintf(b, sizeof(b), "%08x%08x.part", (unsigned)h, (unsigned)size); return b;
}
std::string webText(const std::string& s) {
  std::string o; for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += (uint8_t)c < 32 ? ' ' : c; } return o;
}

// As ota-manifest.json: the objects two levels deep are the maps, their values are texts and numbers.
void readyMaps(const char* j, size_t n, std::vector<ReadyMap>& out) {
  out.clear();
  int deep = 0; std::string key, val; bool have_key = false, sha = false; ReadyMap m;
  auto put = [&](const std::string& v) {
    if (key == "file") m.file = v; else if (key == "bg") m.bg = v; else if (key == "en") m.en = v; else if (key == "size") m.size = number(v); else if (key == "date") m.date = number(v);
    else if (key == "sha256" && v.size() == 64) { sha = true; for (int i = 0; i < 64; i++) { int d = hex(v[i]); if (d < 0) { sha = false; break; } m.sha[i / 2] = i & 1 ? m.sha[i / 2] | d : d << 4; } }
  };
  for (size_t i = 0; i < n; i++) {
    char c = j[i];
    if (c == '"') {
      val.clear();
      for (i++; i < n && j[i] != '"'; i++) { if (j[i] == '\\' && ++i >= n) return; val += j[i]; }
      if (deep != 2) continue;
      if (!have_key) { key = val; have_key = true; } else { put(val); have_key = false; }
    } else if (c == '{') { if (++deep == 2) { m = ReadyMap(); sha = have_key = false; } }
    else if (c == '}') {
      std::string safe;
      if (deep-- == 2 && sha && m.size && (webKind(m.file, safe) == WK_MAP || webKind(m.file, safe) == WK_HEIGHTS) && safe == m.file && m.file.find_first_of("#%& ") == std::string::npos && out.size() < 60) { if (m.bg.empty()) m.bg = m.en.empty() ? m.file : m.en; if (m.en.empty()) m.en = m.bg; out.push_back(m); }
    } else if (deep == 2 && have_key && c >= '0' && c <= '9') { val.clear(); for (; i < n && j[i] >= '0' && j[i] <= '9'; i++) val += j[i]; i--; put(val); have_key = false; }
    else if (c == ',' && deep == 2) have_key = false;
  }
}

// The code opens the list of the card. A file comes down by a ticket: an address of its own, so that the browser itself saves
// it, with nothing kept in its memory, and the code is never in an address.
// The screen shows the code as two groups: a space typed with it does not count.
// One page for both languages: ~A, ~B... are the texts.
static const char PAGE[] =
"<!DOCTYPE html><html lang=~A><meta charset=utf-8><meta name=viewport content='width=device-width'><title>T-Display P4</title><style>"
"body{font:17px system-ui,sans-serif;background:#f6f6ee;color:#141f1a;max-width:32em;margin:2em auto;padding:0 1em}h1{font-size:24px}"
"input,label.b,#l button{font:inherit;display:block;width:100%;box-sizing:border-box;padding:.7em;border:1px solid #9aa89a;border-radius:8px;background:#fff}"
"#c{font-size:26px;letter-spacing:.3em;text-align:center}label.b{background:#b6370c;border:0;color:#fff;text-align:center;font-weight:600;margin:1em 0;cursor:pointer}"
"label.b input{position:absolute;opacity:0;width:1px}label.b:focus-within{outline:3px solid #141f1a}progress{width:100%;height:14px;accent-color:#b6370c}"
"#l button{display:flex;gap:.7em;border:0;border-bottom:1px solid #c9d2c4;border-radius:0;background:none;color:inherit;text-align:left;cursor:pointer}#l span{flex:1;overflow-wrap:anywhere}#l small{white-space:nowrap}#d{font-weight:600}"
"@media(prefers-color-scheme:dark){body{background:#141a17;color:#eee}input{background:#222;color:#eee}#l button{border-color:#444}label.b:focus-within{outline-color:#eee}}"
"</style><h1>~B</h1><label for=c>~C</label><input id=c inputmode=numeric maxlength=9 autocomplete=off><p id=m role=status></p>"
"<div id=x hidden><p id=d></p><label class=b>~D<input id=f type=file multiple></label><p id=n><small>~E</small></p><div id=o></div><div id=l></div></div><script>"
"let $=i=>document.getElementById(i),run=0,dir='',enc=encodeURIComponent,nap=t=>new Promise(r=>setTimeout(r,t)),was='',K=()=>$('c').value.replace(/\\D/g,''),H=()=>({'X-Code':K()}),mb=x=>(x/1048576).toFixed(1);"
"let sz=x=>x<1024?x+' B':x<1048576?(x/1024).toFixed(0)+' KB':mb(x)+' MB',shut=r=>r.status==403?'~I':r.status==423?'~J':'';$('c').focus();"
"$('c').oninput=()=>{if(K()==was)return;was=K();$('x').hidden=1;$('m').textContent='';if(was.length==6)load('')};"
"async function ask(u){try{let r=await fetch(u,{headers:H()}),w=shut(r);if(w){$('x').hidden=1;$('m').textContent=w;return}let j=await r.json();$('m').textContent=j.no||'';return j}catch(e){$('m').textContent='~O'}}"
"function row(a,b,f){let e=document.createElement('button'),s=document.createElement('span'),t=document.createElement('small');s.textContent=a;t.textContent=b;e.append(s,t);e.onclick=f;$('l').append(e)}"
"async function load(p){let j=await ask('/list?dir='+enc(p));if(!j)return;$('x').hidden=0;$('l').textContent='';if(j.no)return;dir=p;$('d').textContent='microSD'+(p?' / '+p.split('/').join(' / '):'');$('n').hidden=!!p;"
"if(p)row('\\u2190 ~F','',()=>load(p.split('/').slice(0,-1).join('/')));"
"let l=j.items.sort((a,b)=>b[2]-a[2]||a[0].localeCompare(b[0]));for(let[n,s,d]of l){let q=p?p+'/'+n:n;d?row('\\ud83d\\udcc1 '+n,'',()=>load(q)):row(n,sz(s)+' \\u2193',()=>get(q))}"
"if(!l.length)$('m').textContent='~G';if(j.more)$('m').textContent='~H'}"
"async function get(q){let j=await ask('/ticket?name='+enc(q));if(j&&j.t){let a=document.createElement('a');a.href='/get?t='+j.t;a.download='';document.body.append(a);a.click();a.remove()}}"
"$('f').onchange=async()=>{if(run)return;run=1;let l=[...$('f').files],to=dir;$('f').value='';for(let f of l)if(!await send(f,to))break;run=0;if(dir==to)load(to)};"
"async function send(f,to){let d=document.createElement('div'),p=document.createElement('progress'),t=document.createElement('p');d.append(t,p);$('o').prepend(d);p.max=f.size;p.value=0;"
"let q='name='+enc(f.name)+(to?'&dir='+enc(to):'')+'&size='+f.size+'&stamp='+Math.floor(f.lastModified/1000),at=-1,say=s=>t.textContent=f.name+': '+s;"
"for(;;){try{let r=at<0?await fetch('/state?'+q,{headers:H()}):await fetch('/file?'+q+'&at='+at,{method:'PUT',headers:H(),body:f.slice(at,at+524288)});"
"let w=shut(r);if(w){say(w);return 0}let j=await r.json();if(j.no){say(j.no);return 0}at=j.have;p.value=at;"
"if(at>=f.size){say('~L');return 1}say(mb(at)+' ~M '+mb(f.size)+' MB. ~N')}catch(e){say('~K');at=-1;await nap(2000)}}}</script></html>";

std::string webPage(bool english) {
  static const char* const EN[] = {"en", "Files of the T-Display P4", "The code on its screen", "Send files here", "Maps and routes go to their folders by themselves. A new version (tdisplay-p4.bin) waits for a yes on the device.", "Back", "Nothing here yet", "Only the first 500 are shown", "Wrong code", "Too many wrong codes. Start it again on the device.", "It broke off, trying again from there", "Done", "of", "Keep this page open.", "The device does not answer. It may still be sending a file."};
  static const char* const BG[] = {"bg", "Файлове на T-Display P4", "Кодът от екрана му", "Качи файлове тук", "Картите и пътищата сами отиват в папките си. Нова версия (tdisplay-p4.bin) чака потвърждение на устройството.", "Назад", "Тук още няма нищо", "Показани са първите 500", "Грешен код", "Много грешни кодове. Пусни го отново от устройството.", "Прекъсна, опитвам пак оттам", "Готово", "от", "Не затваряй страницата.", "Устройството не отговаря. Може още да праща файл."};
  std::string o; o.reserve(sizeof(PAGE) + 1200);
  for (const char* p = PAGE; *p; p++) if (*p == '~' && p[1] >= 'A' && p[1] <= 'O') o += (english ? EN : BG)[*++p - 'A']; else o += *p;
  return o;
}

}  // namespace l2
