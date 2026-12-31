#include "RoomUpdate.h"

#if ROOM_WEB

#include <esp_http_client.h>
#include <mbedtls/sha256.h>
#include <memory>
#include <new>

#include "RoomJson.h"

#ifndef ROOM_WEB_ENV
  #error "ROOM_WEB_ENV: the PlatformIO env, as in the names of the released files"
#endif
#ifndef ROOM_FW_REPO
  #define ROOM_FW_REPO "n3tk0/MeshCore"
#endif

#define CHECK_EVERY_MS   (12UL * 60 * 60 * 1000)   // when a browser opens the page
#define CHECK_RETRY_MS   (30UL * 60 * 1000)        // the same, after one that failed (no internet)
#define ONLINE_PROOF_MS  60000
#define UPTIME_PROOF_MS  (10UL * 60 * 1000)
#define TLS_HEAP         60000

// Mozilla's root certificates, in the core's mbedtls. Declared here: WiFiClientSecure has a header of the
// same name in front, with its own function (which has no certificates of its own).
extern "C" esp_err_t esp_crt_bundle_attach(void* conf);

RoomUpdate room_update;

// The Arduino core then leaves a new image 'pending verify': a restart before confirm() goes back.
extern "C" bool verifyRollbackLater() { return true; }

// In every image of this firmware: RoomFwImageCheck looks for it. ('\x01' is only at its start.)
static const char IMAGE_MARK[] = "\x01" "MeshCore room web: " ROOM_WEB_ENV;

static const char* const ERR_MEMORY = "Няма достатъчно памет";
static const char* const ERR_WRONG = "Този файл не е firmware за тази стая";

/* --------------------------------- state -------------------------------- */

bool RoomUpdate::claim(State s) {
  portENTER_CRITICAL(&_mux);
  bool ok = !_closed && idle();
  if (ok) {
    _err = NULL;
    _got = _size = 0;
    _state = s;
  }
  portEXIT_CRITICAL(&_mux);
  return ok;
}

void RoomUpdate::end(const char* err) {
  portENTER_CRITICAL(&_mux);
  State was = _state;
  _err = err;
  _state = err ? FAILED : was == CHECKING ? IDLE : DONE;
  if (_state == DONE) _done = true;
  portEXIT_CRITICAL(&_mux);
}

bool RoomUpdate::close() {
  portENTER_CRITICAL(&_mux);
  if (idle()) _closed = true;
  bool ok = _closed;
  portEXIT_CRITICAL(&_mux);
  return ok;
}

bool RoomUpdate::takeDone() {
  if (!_done) return false;
  _done = false;   // the state stays DONE: nothing else may start before the restart
  return true;
}

void RoomUpdate::confirm() {
  if (_confirmed) return;
  std::lock_guard<std::mutex> lock(_confirming);   // whoever waits here goes on with it written
  if (_confirmed) return;
  esp_ota_img_states_t st;
  const esp_partition_t* running = esp_ota_get_running_partition();
  if (running && esp_ota_get_state_partition(running, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
    if (esp_ota_mark_app_valid_cancel_rollback() != ESP_OK) return;
    Serial.println("Firmware: the new one is kept");
  }
  _confirmed = true;
}

// A minute on the home network, or ten without it (the router may be off): it works well enough to be
// replaced again from the page. One that crashes before that is gone after its first restart.
void RoomUpdate::loop(bool online) {
  if (_confirmed) return;
  unsigned long now = millis();
  if (!online) _online_at = 0;
  else if (!_online_at) _online_at = now ? now : 1;
  if ((_online_at && now - _online_at >= ONLINE_PROOF_MS) || now >= UPTIME_PROOF_MS) {
    if (_confirm_at && now - _confirm_at < 10000) return;   // it failed: not at every turn
    _confirm_at = now;
    confirm();
  }
}

void RoomUpdate::json(String& out) {
  static const char* const NAMES[] = {"idle", "check", "get", "put", "done", "error"};
  portENTER_CRITICAL(&_mux);
  State s = _state;
  const char* err = _err;
  uint32_t got = _got, size = _size;
  portEXIT_CRITICAL(&_mux);

  out = "{\"state\":\"";
  out += NAMES[s];
  out += "\",\"ver\":";
  jsonStr(out, FIRMWARE_VERSION " (" FIRMWARE_BUILD_DATE ")");
  out += ",\"pct\":";
  out += size ? (unsigned)((uint64_t)got * 100 / size) : 0;
  if (err) {
    out += ",\"err\":";
    jsonStr(out, err);
  }
  if (s != CHECKING && _checked) {
    out += ",\"checked\":true";
    if (_have) {
      out += ",\"tag\":";
      jsonStr(out, _tag + strlen(ROOM_FW_TAG_PREFIX));
      out += ",\"newer\":";
      out += _newer ? "true" : "false";
      out += ",\"same\":";
      out += _same ? "true" : "false";
    }
  }
  out += '}';
}

/* ----------------------------- the app slot ----------------------------- */

const char* RoomUpdate::openSlot(uint32_t size) {
  _part = esp_ota_get_next_update_partition(NULL);
  if (!_part) return "Няма място за нов firmware";
  if (size < 1024) return ERR_WRONG;
  if (size > _part->size) return "Файлът е твърде голям (може би е -merged.bin)";
  confirm();   // esp_ota_begin() refuses while the running image is not confirmed
  // erased as the data comes: the whole slot at once would hold everything up for seconds
  if (esp_ota_begin(_part, OTA_WITH_SEQUENTIAL_WRITES, &_handle) != ESP_OK) return "Флаш паметта не може да се запише";
  _open = true;
  delete _image;
  _image = new (std::nothrow) RoomFwImageCheck(IMAGE_MARK);
  if (!_image) return ERR_MEMORY;
  _size = size;
  return NULL;
}

const char* RoomUpdate::writeSlot(const uint8_t* data, size_t len) {
  _image->feed(data, len);
  if (!_image->isApp()) return ERR_WRONG;
  if (_got + len > _size) return "Файлът е по-дълъг от обявеното";
  if (esp_ota_write(_handle, data, len) != ESP_OK) return "Флаш паметта не може да се запише";
  _got = _got + len;
  return NULL;
}

const char* RoomUpdate::closeSlot() {
  if (_got != _size) return "Файлът не пристигна цял";
  if (!_image->ok()) return ERR_WRONG;
  _open = false;
  if (esp_ota_end(_handle) != ESP_OK) return "Файлът е повреден";   // its checksum and SHA-256
  if (esp_ota_set_boot_partition(_part) != ESP_OK) return "Новият firmware не може да бъде избран";
  dropSlot();
  return NULL;
}

void RoomUpdate::dropSlot() {
  if (_open) esp_ota_abort(_handle);
  _open = false;
  delete _image;
  _image = NULL;
}

/* ------------------------- the file from the page ------------------------ */

const char* RoomUpdate::beginUpload(uint32_t size) {
  if (!claim(UPLOADING)) return "Вече се проверява или инсталира firmware";
  const char* err = openSlot(size);
  if (err) abortUpload(err);
  return err;
}

const char* RoomUpdate::writeUpload(const uint8_t* data, size_t len) {
  const char* err = writeSlot(data, len);
  if (err) abortUpload(err);
  return err;
}

const char* RoomUpdate::finishUpload() {
  const char* err = closeSlot();
  if (err) abortUpload(err);
  else end(NULL);
  return err;
}

void RoomUpdate::abortUpload(const char* err) {
  dropSlot();
  end(err);
}

/* --------------------------------- GitHub -------------------------------- */

bool RoomUpdate::start(State s, void (*fn)(void*)) {
  if (!claim(s)) return false;
  if (xTaskCreate(fn, "room_fw", 10240, this, 1, NULL) != pdPASS) end(ERR_MEMORY);
  return true;
}

bool RoomUpdate::check(bool automatic) {
  if (automatic && idle()) {
    if (_failed_at ? millis() - _failed_at < CHECK_RETRY_MS : _checked && millis() - _checked_at < CHECK_EVERY_MS) return true;
  }
  return start(CHECKING, [](void* p) {
    RoomUpdate* u = (RoomUpdate*)p;
    const char* err = u->runCheck();
    u->_failed_at = err ? millis() | 1 : 0;
    u->end(err);
    vTaskDelete(NULL);
  });
}

bool RoomUpdate::install() {
  if (_state == CHECKING || !_have) return false;
  return start(DOWNLOADING, [](void* p) {
    RoomUpdate* u = (RoomUpdate*)p;
    const char* err = u->runInstall();
    if (err) u->dropSlot();
    u->end(err);
    vTaskDelete(NULL);
  });
}

namespace {

// one GET over HTTPS, following redirects (a release's files are on another host)
class Get {
  esp_http_client_handle_t _c = NULL;

public:
  int status = 0;

  ~Get() {
    if (!_c) return;
    esp_http_client_close(_c);
    esp_http_client_cleanup(_c);
  }

  const char* open(const char* url) {
    if (ESP.getFreeHeap() < TLS_HEAP) return ERR_MEMORY;
    esp_http_client_config_t cfg = {};
    cfg.url = url;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.user_agent = "meshcore-room";   // the API wants one
    cfg.timeout_ms = 15000;
    cfg.buffer_size = 2048;
    cfg.buffer_size_tx = 3072;          // the address of a file is long
    _c = esp_http_client_init(&cfg);
    if (!_c) return ERR_MEMORY;
    for (int hop = 0; hop < 5; hop++) {
      if (esp_http_client_open(_c, 0) != ESP_OK || esp_http_client_fetch_headers(_c) < 0) return "Няма връзка с GitHub";
      status = esp_http_client_get_status_code(_c);
      if (status != 301 && status != 302 && status != 303 && status != 307 && status != 308) {
        if (status == 200 || status == 404) return NULL;
        return status == 403 || status == 429 ? "GitHub отказва, опитайте след час" : "GitHub отговори с грешка";
      }
      if (esp_http_client_set_redirection(_c) != ESP_OK) break;
      esp_http_client_close(_c);
    }
    return "GitHub отговори с грешка";
  }

  // 0 = the end, < 0 = the connection broke
  int read(char* buf, size_t max) {
    int n = esp_http_client_read(_c, buf, max);
    return n == 0 && !esp_http_client_is_complete_data_received(_c) ? -1 : n;
  }
};

}  // namespace

const char* RoomUpdate::runCheck() {
  static const char* const BROKEN = "Връзката с GitHub прекъсна";
  _have = _newer = _same = false;
  const size_t MAX = 4096;
  std::unique_ptr<char[]> buf(new (std::nothrow) char[MAX]);
  if (!buf) return ERR_MEMORY;
  RoomFwTags tags;
  {
    Get get;
    const char* err = get.open("https://api.github.com/repos/" ROOM_FW_REPO "/git/matching-refs/tags/" ROOM_FW_TAG_PREFIX);
    if (err) return err;
    int n;
    while ((n = get.read(buf.get(), 1024)) > 0) {
      tags.feed(buf.get(), n);
    }
    if (n < 0) return BROKEN;
  }

  for (int i = 0; i < 2 && !_have; i++) {
    if (!tags.newest[i][0]) break;
    char url[192];
    snprintf(url, sizeof(url), "https://github.com/" ROOM_FW_REPO "/releases/download/%s/ota-manifest.json", tags.newest[i]);
    Get get;
    const char* err = get.open(url);
    if (err) return err;
    if (get.status == 404) continue;   // still being built
    size_t len = 0;
    int n = 0;
    while (len < MAX - 1 && (n = get.read(buf.get() + len, MAX - 1 - len)) > 0) len += n;
    if (n < 0) return BROKEN;
    buf[len] = 0;
    if (!roomFwManifest(buf.get(), ROOM_WEB_ENV, _file)) continue;
    strcpy(_tag, tags.newest[i]);
    _have = true;
  }
  if (_have) {
    _same = strcmp(_file.name, ROOM_WEB_ENV "-" FIRMWARE_VERSION ".bin") == 0;
    // A release is told by its commit at the end ("v1.19.0-r1-abc1234"): only then is there an older and
    // a newer. A test build is offered the release, without calling it newer.
    const char* running = FIRMWARE_VERSION;
    const char* commit = strrchr(running, '-');
    char tag[ROOM_FW_TAG_LEN];
    int n = commit ? snprintf(tag, sizeof(tag), ROOM_FW_TAG_PREFIX "%.*s", (int)(commit - running), running) : 0;
    _newer = !_same && n > 0 && n < (int)sizeof(tag) && strchr(tag + strlen(ROOM_FW_TAG_PREFIX), '-')
             && roomFwCompare(_tag, tag) > 0;
  }
  _checked = true;
  _checked_at = millis();
  return NULL;
}

const char* RoomUpdate::runInstall() {
  char url[256];
  snprintf(url, sizeof(url), "https://github.com/" ROOM_FW_REPO "/releases/download/%s/%s", _tag, _file.name);
  Get get;
  const char* err = get.open(url);
  if (err) return err;
  if (get.status != 200) return "Файлът го няма в GitHub";
  err = openSlot(_file.size);
  if (err) return err;

  const size_t MAX = 2048;
  std::unique_ptr<char[]> buf(new (std::nothrow) char[MAX]);
  if (!buf) return ERR_MEMORY;
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts_ret(&sha, 0);
  int n;
  while (!err && (n = get.read(buf.get(), MAX)) > 0) {
    err = writeSlot((const uint8_t*)buf.get(), n);
    mbedtls_sha256_update_ret(&sha, (const uint8_t*)buf.get(), n);
  }
  uint8_t hash[32];
  mbedtls_sha256_finish_ret(&sha, hash);
  mbedtls_sha256_free(&sha);
  if (err) return err;
  if (n < 0) return "Връзката с GitHub прекъсна";
  if (memcmp(hash, _file.sha256, sizeof(hash)) != 0) return "Файлът не съвпада с издадения";
  return closeSlot();
}

#endif  // ROOM_WEB
