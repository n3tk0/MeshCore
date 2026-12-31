#include "RoomWeb.h"

#if ROOM_WEB

#include <ESPmDNS.h>
#include <SPIFFS.h>
#include <WiFi.h>
#include <esp_sntp.h>
#include <time.h>

#include "RoomJson.h"
#include "RoomUpdate.h"
#include "RoomWebPage.h"

#define WIFI_FILE             "/wifi.cfg"
#define PASSWORD_FILE         "/web_pass"
#define HOSTNAME              "room"
#define CONNECT_TIMEOUT_MS    60000
#define PORTAL_RETRY_MS       (5 * 60 * 1000)
#define RETRY_LENGTH_MS       30000
#define SESSION_MS            (12UL * 60 * 60 * 1000)
#define MAX_BODY              1536
#define FIRMWARE_TYPE         "application/octet-stream"

RoomWeb room_web;

static volatile bool ntp_synced = false;
static void onNtpSync(struct timeval*) { ntp_synced = true; }

static bool passed(unsigned long at) { return (long)(millis() - at) >= 0; }

// compares all of it, whatever differs first
static bool sameBytes(const void* a, const void* b, size_t n) {
  const uint8_t* x = (const uint8_t*)a;
  const uint8_t* y = (const uint8_t*)b;
  uint8_t d = 0;
  while (n--) d |= *x++ ^ *y++;
  return d == 0;
}

// A power cut must leave the old file or the new one: written to .tmp, checked, then renamed.
static bool writeFileSafe(const char* path, const void* data, size_t len) {
  char tmp[32];
  snprintf(tmp, sizeof(tmp), "%s.tmp", path);
  File f = SPIFFS.open(tmp, "w", true);
  bool ok = f && f.write((const uint8_t*)data, len) == len;
  if (f) f.close();
  if (ok) {
    File check = SPIFFS.open(tmp, "r");
    ok = check && check.size() == len;
  }
  if (!ok) {
    SPIFFS.remove(tmp);
    return false;
  }
  SPIFFS.remove(path);   // SPIFFS does not rename over a file
  return SPIFFS.rename(tmp, path);
}

// the power went between the remove and the rename
static void recoverFile(const char* path, size_t len) {
  char tmp[32];
  snprintf(tmp, sizeof(tmp), "%s.tmp", path);
  if (SPIFFS.exists(path) || !SPIFFS.exists(tmp)) return;
  File f = SPIFFS.open(tmp, "r");
  bool whole = f && f.size() == len;
  if (f) f.close();
  if (whole) SPIFFS.rename(tmp, path);
}

/* -------------------------- the job for loop() -------------------------- */

// The handler waits here, in the async TCP task, for loop() to run `fn`. That task has a watchdog
// (5 s), and everything else the web server does waits behind it: `fn` must be short, a few flash
// writes at most. Slow work is left to loop() (the post store deletes its files there).

bool RoomWeb::runInLoop(std::function<void()> fn) {
  portENTER_CRITICAL(&_job_mux);
  if (_job_state != IDLE) {
    portEXIT_CRITICAL(&_job_mux);
    return false;
  }
  _job = &fn;
  _job_state = PENDING;
  portEXIT_CRITICAL(&_job_mux);

  if (xSemaphoreTake(_job_done, pdMS_TO_TICKS(1500)) == pdTRUE) return true;

  portENTER_CRITICAL(&_job_mux);
  if (_job_state == PENDING) {   // loop() never took it: take it back
    _job_state = IDLE;
    portEXIT_CRITICAL(&_job_mux);
    return false;
  }
  portEXIT_CRITICAL(&_job_mux);
  xSemaphoreTake(_job_done, portMAX_DELAY);   // it is running (or just ran): fn must outlive it
  return true;
}

void RoomWeb::runJob() {
  portENTER_CRITICAL(&_job_mux);
  bool run = _job_state == PENDING;
  if (run) _job_state = RUNNING;
  portEXIT_CRITICAL(&_job_mux);
  if (!run) return;

  (*_job)();

  portENTER_CRITICAL(&_job_mux);
  _job_state = IDLE;
  portEXIT_CRITICAL(&_job_mux);
  xSemaphoreGive(_job_done);
}

/* --------------------------------- Wi-Fi -------------------------------- */

void RoomWeb::begin(MyMesh* mesh) {
  _mesh = mesh;
  _job_done = xSemaphoreCreateBinary();

  recoverFile(WIFI_FILE, sizeof(_cfg));
  recoverFile(PASSWORD_FILE, 40);
  memset(&_cfg, 0, sizeof(_cfg));
  if (SPIFFS.exists(WIFI_FILE)) {
    File f = SPIFFS.open(WIFI_FILE, "r");
    if (f && f.read((uint8_t*)&_cfg, sizeof(_cfg)) == sizeof(_cfg) && memcmp(_cfg.magic, "RWF1", 4) == 0) {
      _configured = true;
      _cfg.ssid[sizeof(_cfg.ssid) - 1] = 0;
      _cfg.pass[sizeof(_cfg.pass) - 1] = 0;
    } else {
      memset(&_cfg, 0, sizeof(_cfg));
    }
  }
  if (SPIFFS.exists(PASSWORD_FILE)) _configured = true;

  WiFi.persistent(false);   // the credentials are in our own file
  WiFi.setHostname(HOSTNAME);
  if (_cfg.ssid[0]) {
    startStation();
  } else {
    startPortal();
  }

  _server = new AsyncWebServer(80);
  routes();
  _server->begin();
}

void RoomWeb::startStation() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(_cfg.ssid, _cfg.pass[0] ? _cfg.pass : NULL);
  _state = CONNECTING;
  _deadline = millis() + CONNECT_TIMEOUT_MS;
  Serial.printf("Wi-Fi: connecting to %s\n", _cfg.ssid);
}

void RoomWeb::startPortal() {
  WiFi.disconnect();
  WiFi.mode(WIFI_AP_STA);   // STA for the network scan
  WiFi.setAutoReconnect(false);
  char ap[24];
  const uint8_t* key = _mesh->self_id.pub_key;
  snprintf(ap, sizeof(ap), "MeshCore-Room-%02X%02X", key[0], key[1]);
  WiFi.softAP(ap, NULL);
  _dns.start(53, "*", WiFi.softAPIP());
  _state = PORTAL;
  _deadline = millis() + PORTAL_RETRY_MS;
  _retry_until = 0;
  Serial.printf("Wi-Fi: setup access point %s, http://%s/\n", ap, WiFi.softAPIP().toString().c_str());
}

void RoomWeb::goOnline() {
  _state = ONLINE;
  if (!_mdns && MDNS.begin(HOSTNAME)) {
    MDNS.addService("http", "tcp", 80);
    _mdns = true;
  }
  sntp_set_time_sync_notification_cb(onNtpSync);
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  Serial.printf("Wi-Fi: http://%s.local/ or http://%s/\n", HOSTNAME, WiFi.localIP().toString().c_str());
}

void RoomWeb::loop() {
  if (_state == OFF) return;
  runJob();

  room_update.loop(_state == ONLINE && WiFi.status() == WL_CONNECTED);
  if (room_update.takeDone()) restartSoon();

  if (_reboot_at && passed(_reboot_at)) {
    _mesh->webFlush();
    board.reboot();
  }

  if (ntp_synced) {   // SNTP has set the system clock: tell the RTC too
    ntp_synced = false;
    _mesh->getRTCClock()->setCurrentTime(time(NULL));
    _mesh->clockSynced();
  }

  if (_state == CONNECTING) {
    if (WiFi.status() == WL_CONNECTED) {
      goOnline();
    } else if (passed(_deadline)) {
      startPortal();
    }
  } else if (_state == ONLINE) {
    // never back to the access point after boot: keep trying
    if (WiFi.status() == WL_CONNECTED) {
      _reconnect_at = millis() + 30000;
    } else if (passed(_reconnect_at)) {
      WiFi.reconnect();
      _reconnect_at = millis() + 30000;
    }
  } else if (_state == PORTAL) {
    _dns.processNextRequest();
    if (!_cfg.ssid[0]) return;
    // the router may only have been slower to start than we are
    if (_retry_until) {
      if (WiFi.status() == WL_CONNECTED) {
        _retry_until = 0;
        _dns.stop();
        WiFi.scanDelete();   // the setup page's network list
        WiFi.softAPdisconnect(true);
        WiFi.mode(WIFI_STA);
        WiFi.setAutoReconnect(true);
        goOnline();
      } else if (passed(_retry_until)) {
        _retry_until = 0;
        WiFi.disconnect();
        _deadline = millis() + PORTAL_RETRY_MS;
      }
    } else if (passed(_deadline)) {
      // not while somebody is setting it up. A phone that only joined by itself (it remembers the open
      // network) does not count: it would keep the room off the home network for good
      if (WiFi.softAPgetStationNum() == 0 || !_setup_used || millis() - _setup_used >= PORTAL_RETRY_MS) {
        _setup_used = 0;
        WiFi.begin(_cfg.ssid, _cfg.pass[0] ? _cfg.pass : NULL);
        _retry_until = millis() + RETRY_LENGTH_MS;
        if (!_retry_until) _retry_until = 1;
      } else {
        _deadline = millis() + PORTAL_RETRY_MS;
      }
    }
  }
}

void RoomWeb::stop() {
  if (_state == OFF) return;
  if (_state == PORTAL) {
    _dns.stop();
    WiFi.scanDelete();
  }
  _server->end();
  _state = OFF;
  // the update page has no password: leave the home network, so it is only on its own access point
  if (_mdns) {
    MDNS.end();
    _mdns = false;
  }
  WiFi.setAutoReconnect(false);
  WiFi.disconnect();
  WiFi.mode(WIFI_AP);
}

bool RoomWeb::saveConfig() {
  memcpy(_cfg.magic, "RWF1", 4);
  return writeFileSafe(WIFI_FILE, &_cfg, sizeof(_cfg));
}

void RoomWeb::forgetWifi() {
  memset(&_cfg, 0, sizeof(_cfg));
  saveConfig();   // the file stays: this room was set up before
  restartSoon();
}

void RoomWeb::formatStatus(char* out, size_t max) {
  if (_state == ONLINE && WiFi.status() == WL_CONNECTED) {
    snprintf(out, max, "> ssid=%s ip=%s rssi=%d", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
  } else if (_state == PORTAL) {
    snprintf(out, max, "> setup AP %s ip=%s", WiFi.softAPSSID().c_str(), WiFi.softAPIP().toString().c_str());
  } else if (_state == OFF) {
    snprintf(out, max, "> off");
  } else {
    snprintf(out, max, "> not connected (ssid=%s)", _cfg.ssid);
  }
}

/* ------------------------------- password ------------------------------- */

// /web_pass: 8 bytes of salt, then SHA-256(salt, password). No file: the admin password.
static bool readPasswordFile(uint8_t* out) {
  if (!SPIFFS.exists(PASSWORD_FILE)) return false;
  File f = SPIFFS.open(PASSWORD_FILE, "r");
  return f && f.read(out, 40) == 40;
}

bool RoomWeb::checkPassword(const char* password) {
  uint8_t stored[40], hash[32];
  if (readPasswordFile(stored)) {
    mesh::Utils::sha256(hash, sizeof(hash), stored, 8, (const uint8_t*)password, strlen(password));
    return sameBytes(hash, stored + 8, sizeof(hash));
  }
  const char* admin = _mesh->getNodePrefs()->password;
  size_t n = strlen(admin);
  return n > 0 && strlen(password) == n && sameBytes(password, admin, n);
}

const char* RoomWeb::setPassword(const char* password) {
  size_t n = strlen(password);
  if (n < 6 || n > 64) return "Паролата трябва да е от 6 до 64 знака";
  uint8_t data[40];
  esp_fill_random(data, 8);
  mesh::Utils::sha256(data + 8, 32, data, 8, (const uint8_t*)password, n);
  if (!writeFileSafe(PASSWORD_FILE, data, sizeof(data))) return "Паролата не можа да бъде записана";
  _configured = true;   // the setup page asks for it from now on
  return NULL;
}

bool RoomWeb::hasOwnPassword() {
  uint8_t stored[40];
  return readPasswordFile(stored);
}

bool RoomWeb::usingDefaultPassword() {
  if (hasOwnPassword()) return false;
  // a damaged file leaves the admin password in force: warn, and ask for a new one
  return SPIFFS.exists(PASSWORD_FILE) || strcmp(_mesh->getNodePrefs()->password, "password") == 0;
}

/* ------------------------------- sessions ------------------------------- */

bool RoomWeb::loginBlocked() {
  int recent = 0;
  for (int i = 0; i < LOGIN_TRIES; i++) {
    if (_failed[i] && millis() - _failed[i] >= 60000) _failed[i] = 0;   // or millis() comes round to it
    if (_failed[i]) recent++;
  }
  return recent >= LOGIN_TRIES;
}

void RoomWeb::loginFailed() {
  int slot = 0;
  for (int i = 1; i < LOGIN_TRIES; i++) {
    if (!_failed[i] || (_failed[slot] && millis() - _failed[i] > millis() - _failed[slot])) slot = i;
  }
  _failed[slot] = millis() ? millis() : 1;
}

bool RoomWeb::cookieToken(AsyncWebServerRequest* req, char* token) {
  if (!req->hasHeader("Cookie")) return false;
  const String& c = req->getHeader("Cookie")->value();
  int at = 0;
  while ((at = c.indexOf("rs=", at)) >= 0) {
    if (at == 0 || c[at - 1] == ' ' || c[at - 1] == ';') {
      if ((int)c.length() < at + 3 + 32) return false;
      memcpy(token, c.c_str() + at + 3, 32);
      token[32] = 0;
      return true;
    }
    at += 3;
  }
  return false;
}

void RoomWeb::dropSessionsIfAsked() {
  if (!_drop_sessions) return;
  _drop_sessions = false;
  memset(_sessions, 0, sizeof(_sessions));
}

bool RoomWeb::authed(AsyncWebServerRequest* req) {
  dropSessionsIfAsked();
  char token[33];
  if (!cookieToken(req, token)) return false;
  for (int i = 0; i < SESSIONS; i++) {
    Session& s = _sessions[i];
    if (!s.token[0]) continue;
    if (passed(s.expires)) { s.token[0] = 0; continue; }
    if (sameBytes(s.token, token, 32)) return true;
  }
  return false;
}

void RoomWeb::newSession(char* token) {
  dropSessionsIfAsked();   // an older request must not end this one
  int slot = 0;   // an empty one, else the one that ends first
  for (int i = 0; i < SESSIONS; i++) {
    if (!_sessions[i].token[0]) { slot = i; break; }
    if ((long)(_sessions[i].expires - _sessions[slot].expires) < 0) slot = i;
  }
  uint8_t raw[16];
  esp_fill_random(raw, sizeof(raw));
  mesh::Utils::toHex(_sessions[slot].token, raw, sizeof(raw));
  _sessions[slot].expires = millis() + SESSION_MS;
  memcpy(token, _sessions[slot].token, 33);
}

void RoomWeb::endOtherSessions(AsyncWebServerRequest* req) {
  char token[33] = {0};
  cookieToken(req, token);
  for (int i = 0; i < SESSIONS; i++) {
    if (!sameBytes(_sessions[i].token, token, 32)) _sessions[i].token[0] = 0;
  }
}

/* --------------------------------- HTTP --------------------------------- */

static void apiHeaders(AsyncWebServerResponse* res) {
  res->addHeader("Cache-Control", "no-store");
  res->addHeader("X-Content-Type-Options", "nosniff");
}

static void reply(AsyncWebServerRequest* req, int code, const String& json, const char* cookie = NULL) {
  AsyncWebServerResponse* res = req->beginResponse(code, "application/json", json);
  apiHeaders(res);
  if (cookie) res->addHeader("Set-Cookie", cookie);
  req->send(res);
}

static void replyError(AsyncWebServerRequest* req, int code, const char* msg) {
  String json = "{\"error\":";
  jsonStr(json, msg);
  json += '}';
  reply(req, code, json);
}

static void replyBusy(AsyncWebServerRequest* req) { replyError(req, 503, "Заето, опитайте пак"); }

static String param(AsyncWebServerRequest* req, const char* name, bool post = true) {
  const AsyncWebParameter* p = req->getParam(name, post);
  return p ? p->value() : String();
}

static void sendPage(AsyncWebServerRequest* req, const char* page) {
  AsyncWebServerResponse* res = req->beginResponse(200, "text/html; charset=utf-8", (const uint8_t*)page, strlen(page));
  res->addHeader("Cache-Control", "no-store");
  res->addHeader("X-Frame-Options", "DENY");
  res->addHeader("X-Content-Type-Options", "nosniff");
  res->addHeader("Content-Security-Policy", "default-src 'self'; script-src 'unsafe-inline'; style-src 'self' 'unsafe-inline'");
  req->send(res);
}

// Requests with a body we will not take in: the web server would buffer form fields without limit.
class RoomBodyGuard : public AsyncWebHandler {
public:
  bool canHandle(AsyncWebServerRequest* req) const override {
    // a firmware file is written as it comes, and only this type is not taken for form fields
    if (req->url() == "/api/fwput" && req->contentType() == FIRMWARE_TYPE) return false;
    return req->contentLength() > MAX_BODY || req->contentType().startsWith("multipart/");
  }
  void handleRequest(AsyncWebServerRequest* req) override {
    AsyncWebServerResponse* res = req->beginResponse(413, "text/plain", "too large");
    apiHeaders(res);
    req->send(res);
  }
  bool isRequestHandlerTrivial() const override { return true; }   // the body is thrown away
};

// POSTs need a header no other site's page can add without our consent.
bool RoomWeb::allowPost(AsyncWebServerRequest* req) {
  if (req->hasHeader("X-Room")) return true;
  replyError(req, 403, "forbidden");
  return false;
}

void RoomWeb::handleLogin(AsyncWebServerRequest* req) {
  if (!allowPost(req)) return;
  if (_state == PORTAL) return replyError(req, 404, "not found");
  if (loginBlocked()) return replyError(req, 429, "Твърде много опити, изчакайте минута");
  String pw = param(req, "password");
  bool ok = false;
  if (!runInLoop([&]() { ok = checkPassword(pw.c_str()); })) return replyBusy(req);
  if (!ok) {
    loginFailed();
    return replyError(req, 401, "Грешна парола");
  }
  room_update.confirm();   // the page works: a restart must not go back to the old firmware
  char token[33];
  newSession(token);
  String cookie = String("rs=") + token + "; Path=/; Max-Age=43200; HttpOnly; SameSite=Strict";
  reply(req, 200, "{}", cookie.c_str());
}

void RoomWeb::handleScan(AsyncWebServerRequest* req) {
  if (_state != PORTAL) return replyError(req, 404, "not found");
  _setup_used = millis() | 1;
  bool again = req->hasParam("again");
  String out;
  bool ran = runInLoop([&]() {
    if (_retry_until) { out = "{\"scanning\":true}"; return; }   // the radio is busy joining
    int n = WiFi.scanComplete();
    if (n >= 0 && again) { WiFi.scanDelete(); n = WIFI_SCAN_FAILED; }
    if (n == WIFI_SCAN_FAILED) WiFi.scanNetworks(true);
    if (n < 0) { out = "{\"scanning\":true}"; return; }
    out = "{\"nets\":[";
    int listed = 0;
    for (int i = 0; i < n && listed < 20; i++) {   // strongest first
      String ssid = WiFi.SSID(i);
      bool seen = ssid.length() == 0;
      for (int k = 0; k < i && !seen; k++) seen = WiFi.SSID(k) == ssid;
      if (seen) continue;
      if (listed++) out += ',';
      out += "{\"s\":";
      jsonStr(out, ssid.c_str());
      out += ",\"r\":";
      out += WiFi.RSSI(i);
      out += ",\"o\":";
      out += WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "true" : "false";
      out += '}';
    }
    out += "]}";
  });
  if (!ran) return replyBusy(req);
  reply(req, 200, out);
}

void RoomWeb::handleSetup(AsyncWebServerRequest* req) {
  if (!allowPost(req)) return;
  if (_state != PORTAL) return replyError(req, 404, "not found");
  _setup_used = millis() | 1;
  if (_configured && loginBlocked()) return replyError(req, 429, "Твърде много опити, изчакайте минута");
  String ssid = param(req, "ssid"), pass = param(req, "pass"), webpw = param(req, "webpw"), auth = param(req, "auth");
  const char* err = NULL;
  bool bad_auth = false;
  bool ran = runInLoop([&]() {
    if (_configured && !checkPassword(auth.c_str())) { bad_auth = true; return; }
    if (ssid.length() < 1 || ssid.length() > 32) { err = "Изберете мрежа"; return; }
    if (pass.length() != 0 && (pass.length() < 8 || pass.length() > 64)) { err = "Wi-Fi паролата е поне 8 знака"; return; }
    if (webpw.length() == 0 && usingDefaultPassword()) { err = "Задайте парола за уеб страницата"; return; }
    if (webpw.length() != 0) {
      err = setPassword(webpw.c_str());
      if (err) return;
    }
    memset(&_cfg, 0, sizeof(_cfg));
    strncpy(_cfg.ssid, ssid.c_str(), sizeof(_cfg.ssid) - 1);
    strncpy(_cfg.pass, pass.c_str(), sizeof(_cfg.pass) - 1);
    if (!saveConfig()) { err = "Настройките не можаха да бъдат записани"; return; }
    restartSoon();
  });
  if (!ran) return replyBusy(req);
  if (bad_auth) {
    loginFailed();
    return replyError(req, 401, "Грешна парола на стаята");
  }
  if (err) return replyError(req, 400, err);
  reply(req, 200, "{}");
}

// the digits of a number, and nothing that could turn into a second CLI argument
static bool isNumber(const String& s) {
  if (s.length() == 0 || s.length() > 12) return false;
  for (size_t i = 0; i < s.length(); i++) {
    if (!isdigit((unsigned char)s[i]) && s[i] != '.' && s[i] != '-') return false;
  }
  return true;
}

void RoomWeb::handleSettings(AsyncWebServerRequest* req) {
  if (!allowPost(req)) return;
  if (_state == PORTAL) return replyError(req, 404, "not found");
  if (!authed(req)) return replyError(req, 401, "login");

  String freq = param(req, "freq"), bw = param(req, "bw"), sf = param(req, "sf"), cr = param(req, "cr");
  String tx = param(req, "tx"), name = param(req, "name"), webpw = param(req, "webpw"), invite = param(req, "invite");
  String err;
  bool reboot_needed = false, pw_changed = false;
  bool ran = runInLoop([&]() {
    char cmd[96], out[200];
    auto cli = [&]() -> bool {
      out[0] = 0;
      _mesh->handleCommand(0, cmd, out);
      if (strncmp(out, "OK", 2) == 0) return true;
      err = out[0] ? out : "Командата не мина";
      return false;
    };
    const NodePrefs* prefs = _mesh->getNodePrefs();
    bool radio = freq.length() || bw.length() || sf.length() || cr.length();
    if (radio && (!isNumber(freq) || !isNumber(bw) || !isNumber(sf) || !isNumber(cr))) {
      err = "Невалидни радио параметри";
      return;
    }
    // the form sends them all: only a change is written (and asks for a restart)
    if (radio && (fabsf(freq.toFloat() - prefs->freq) > 0.0005f || fabsf(bw.toFloat() - prefs->bw) > 0.005f
                  || sf.toInt() != prefs->sf || cr.toInt() != prefs->cr)) {
      snprintf(cmd, sizeof(cmd), "set radio %s,%s,%s,%s", freq.c_str(), bw.c_str(), sf.c_str(), cr.c_str());
      if (!cli()) return;
      reboot_needed = true;
    }
    if (tx.length() && !isNumber(tx)) { err = "Невалидна мощност"; return; }
    if (tx.length() && tx.toInt() != prefs->tx_power_dbm) {
      snprintf(cmd, sizeof(cmd), "set tx %s", tx.c_str());
      if (!cli()) return;
    }
    if (name.length()) {
      bool clean = name.length() <= 31;
      for (size_t i = 0; i < name.length(); i++) clean = clean && (uint8_t)name[i] >= 0x20;
      if (!clean) { err = "Името е до 31 байта"; return; }
      snprintf(cmd, sizeof(cmd), "set name %s", name.c_str());
      if (!cli()) return;
    }
    if (invite == "on" || invite == "off") _mesh->webSetInvite(invite == "on");
    if (webpw.length()) {
      const char* e = setPassword(webpw.c_str());
      if (e) { err = e; return; }
      pw_changed = true;
    }
  });
  if (!ran) return replyBusy(req);
  if (pw_changed) endOtherSessions(req);
  if (err.length()) return replyError(req, 400, err.c_str());
  reply(req, 200, reboot_needed ? "{\"reboot\":true}" : "{}");
}

/* ------------------------------- firmware ------------------------------- */

// The file comes in pieces, before the handler of the request runs.
void RoomWeb::firmwareBody(AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total) {
  if (index == 0) {
    if (_state != ONLINE || !req->hasHeader("X-Room") || !authed(req)) return;   // the handler says why
    const char* err = room_update.beginUpload(total);
    if (err) {
      req->_tempObject = strdup(err);
      return;
    }
    _upload = req;
    req->onDisconnect([this, req]() {
      if (_upload != req) return;
      _upload = NULL;
      room_update.abortUpload("Качването прекъсна");
    });
  }
  if (_upload != req) return;
  const char* err = room_update.writeUpload(data, len);
  if (err) {
    _upload = NULL;
    req->_tempObject = strdup(err);   // the browser still sends the rest: the state may change until then
  }
}

void RoomWeb::firmwareRoutes() {
  _server->on("/api/fw", HTTP_GET, [this](AsyncWebServerRequest* req) {
    if (_state == PORTAL || !authed(req)) return replyError(req, 401, "login");
    String out;
    room_update.json(out);
    reply(req, 200, out);
  });
  _server->on("/api/fwcheck", HTTP_POST, [this](AsyncWebServerRequest* req) {
    if (!allowPost(req)) return;
    if (_state == PORTAL || !authed(req)) return replyError(req, 401, "login");
    if (!room_update.check(param(req, "auto") == "1")) return replyBusy(req);
    reply(req, 200, "{}");
  });
  _server->on("/api/fwget", HTTP_POST, [this](AsyncWebServerRequest* req) {
    if (!allowPost(req)) return;
    if (_state == PORTAL || !authed(req)) return replyError(req, 401, "login");
    if (!room_update.install()) return replyBusy(req);
    reply(req, 200, "{}");
  });
  _server->on(
    "/api/fwput", HTTP_POST,
    [this](AsyncWebServerRequest* req) {
      if (!allowPost(req)) return;
      if (_state == PORTAL || !authed(req)) return replyError(req, 401, "login");
      if (_upload == req) {   // all of it is here
        _upload = NULL;
        const char* err = room_update.finishUpload();
        if (err) return replyError(req, 400, err);
        return reply(req, 200, "{}");
      }
      if (req->_tempObject) return replyError(req, 400, (const char*)req->_tempObject);
      replyError(req, 400, "Файлът не е приет");   // empty, or no memory for the reason
    },
    NULL,
    [this](AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total) {
      firmwareBody(req, data, len, index, total);
    });
}

void RoomWeb::routes() {
  _server->addHandler(new RoomBodyGuard());

  _server->on("/", HTTP_GET, [this](AsyncWebServerRequest* req) {
    sendPage(req, _state == PORTAL ? ROOM_SETUP_PAGE : ROOM_PAGE);
  });

  _server->on("/s.css", HTTP_GET, [](AsyncWebServerRequest* req) {
    AsyncWebServerResponse* res = req->beginResponse(200, "text/css", (const uint8_t*)ROOM_STYLE, strlen(ROOM_STYLE));
    res->addHeader("Cache-Control", "no-cache");   // a new firmware may bring another one
    req->send(res);
  });

  // ---- setup access point only ----
  _server->on("/api/scan", HTTP_GET, [this](AsyncWebServerRequest* req) { handleScan(req); });
  _server->on("/api/setup", HTTP_POST, [this](AsyncWebServerRequest* req) { handleSetup(req); });
  _server->on("/api/setup", HTTP_GET, [this](AsyncWebServerRequest* req) {
    if (_state != PORTAL) return replyError(req, 404, "not found");
    bool needpw = false;
    if (!runInLoop([&]() { needpw = usingDefaultPassword(); })) return replyBusy(req);
    String out = "{\"auth\":";
    out += _configured ? "true" : "false";
    out += ",\"needpw\":";
    out += needpw ? "true" : "false";
    out += '}';
    reply(req, 200, out);
  });

  _server->on("/api/login", HTTP_POST, [this](AsyncWebServerRequest* req) { handleLogin(req); });

  // ---- everything below needs a session ----
  _server->on("/api/posts", HTTP_GET, [this](AsyncWebServerRequest* req) {
    if (_state == PORTAL || !authed(req)) return replyError(req, 401, "login");
    uint32_t since = strtoul(param(req, "since", false).c_str(), NULL, 10);
    uint32_t before = strtoul(param(req, "before", false).c_str(), NULL, 10);
    String out;
    if (!runInLoop([&]() { _mesh->webPosts(out, since, before); })) return replyBusy(req);
    reply(req, 200, out);
  });
  _server->on("/api/members", HTTP_GET, [this](AsyncWebServerRequest* req) {
    if (_state == PORTAL || !authed(req)) return replyError(req, 401, "login");
    String out;
    if (!runInLoop([&]() { _mesh->webMembers(out); })) return replyBusy(req);
    reply(req, 200, out);
  });
  _server->on("/api/status", HTTP_GET, [this](AsyncWebServerRequest* req) {
    if (_state == PORTAL || !authed(req)) return replyError(req, 401, "login");
    String out;
    if (!runInLoop([&]() { _mesh->webStatus(out); })) return replyBusy(req);
    reply(req, 200, out);
  });

  _server->on("/api/logout", HTTP_POST, [this](AsyncWebServerRequest* req) {
    if (!allowPost(req)) return;
    char token[33];
    if (authed(req) && cookieToken(req, token)) {
      for (int i = 0; i < SESSIONS; i++) {
        if (sameBytes(_sessions[i].token, token, 32)) _sessions[i].token[0] = 0;
      }
    }
    reply(req, 200, "{}", "rs=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict");
  });
  _server->on("/api/post", HTTP_POST, [this](AsyncWebServerRequest* req) {
    if (!allowPost(req)) return;
    if (_state == PORTAL || !authed(req)) return replyError(req, 401, "login");
    String name = param(req, "name"), text = param(req, "text");
    const char* err = NULL;
    if (!runInLoop([&]() { err = _mesh->webPost(name.c_str(), text.c_str()); })) return replyBusy(req);
    if (err) return replyError(req, 400, err);
    reply(req, 200, "{}");
  });
  _server->on("/api/member", HTTP_POST, [this](AsyncWebServerRequest* req) {
    if (!allowPost(req)) return;
    if (_state == PORTAL || !authed(req)) return replyError(req, 401, "login");
    String action = param(req, "action"), key = param(req, "key"), name = param(req, "name");
    const char* err = NULL;
    if (!runInLoop([&]() { err = _mesh->webMember(action.c_str(), key.c_str(), name.c_str()); })) return replyBusy(req);
    if (err) return replyError(req, 400, err);
    reply(req, 200, "{}");
  });
  _server->on("/api/settings", HTTP_POST, [this](AsyncWebServerRequest* req) { handleSettings(req); });
  _server->on("/api/action", HTTP_POST, [this](AsyncWebServerRequest* req) {
    if (!allowPost(req)) return;
    if (_state == PORTAL || !authed(req)) return replyError(req, 401, "login");
    String what = param(req, "do");
    bool known = true;
    if (!runInLoop([&]() {
          if (what == "advert") _mesh->sendSelfAdvertisement(0, true);
          else if (what == "advert0") _mesh->sendSelfAdvertisement(0, false);
          else if (what == "reboot") restartSoon();
          else known = false;
        })) {
      return replyBusy(req);
    }
    if (!known) return replyError(req, 400, "?");
    reply(req, 200, "{}");
  });

  firmwareRoutes();

  _server->onNotFound([this](AsyncWebServerRequest* req) {
    if (_state == PORTAL) {   // captive portal: every address leads to the setup page
      req->redirect(String("http://") + WiFi.softAPIP().toString() + "/");
    } else {
      replyError(req, 404, "not found");
    }
  });
}

#endif  // ROOM_WEB
