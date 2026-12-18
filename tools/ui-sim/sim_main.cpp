// Desktop screen simulator for the encoder companion UI (examples/companion_radio/ui-encoder).
// Runs the real UITask against a scripted mesh and a 128x64 framebuffer, and saves every step of
// the scenario as a PNG (4x scale), in Bulgarian and English. See README.md.

#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>
#include <new>
#include "target.h"
#include "UISim.h"
#include "UITask.h"
#include "glcdfont.h"
#include <helpers/ui/CyrillicFont5x8.h>
#include <helpers/ui/TextFont.h>
#include <helpers/ui/Utf8DisplayText.h>
#include <helpers/ui/AdafruitGfxUtf8.h>

// ---------------------------------------------------------------- hardware stand-ins

unsigned long sim_millis = 0;
SimBoard board;
SimRadio radio_driver;
SimClock rtc_clock;
SensorManager sensors;
SimButton user_btn;
SimButton encoder_btn;
SimRotary sim_rotary;
RotaryInput& rotary_input = sim_rotary;
SimMesh the_mesh;

// `diagnose` with fixed readings: a run goes by the sim's clock like on the device, and nothing is sent
struct SimDiagHost : DiagnoseHost {
  std::string saved;
  uint32_t nowMs() override { return millis(); }
  bool idleRssi(float& d) override { d = -108; return true; }
  int noiseFloor() override { return -108; }
  uint32_t rxOk() override { return 40; }
  uint32_t rxErrors() override { return 2; }
  uint32_t dups() override { return 5; }
  uint32_t txCount() override { return 0; }
  bool transmitting() override { return false; }
  uint16_t deviceErrors() override { return 0; }
  uint32_t txRepairs() override { return 0; }
  int txPowerDbm() override { return 20; }
  bool rxGainSupported() override { return false; }
  bool rxGain() override { return false; }
  void setRxGainTemp(bool) override { }
  uint16_t agcSecs() override { return 0; }
  void setAgcTemp(uint16_t) override { }
  int intThresh() override { return 0; }
  uint16_t battMv() override { return 0; }
  bool sendZeroHopAdvert() override { return false; }
  int neighbours(DiagNeighbour*, int, uint32_t) override { return 0; }
  bool sendTrace1(uint8_t, uint32_t&) override { return false; }
  bool airtimeLow() override { return false; }
  const char* resetReason() override { return "cold_boot"; }
  bool clockValid() override { return true; }
  uint32_t unixTime() override { return 1800000000u; }
  int fsFreeKb() override { return 100; }
  uint32_t uptimeS() override { return millis() / 1000; }
  void extraStatus(char* out, int) override { out[0] = 0; }
  bool busyForDiag() override { return false; }
  void saveResult(const char* t) override { saved = t; }
  bool loadResult(char* out, int max) override { if (saved.empty()) return false; snprintf(out, max, "%s", saved.c_str()); return true; }
};

DiagnoseRunner& SimMesh::diagnose() {
  static SimDiagHost host;
  static DiagnoseRunner runner(host);
  return runner;
}

static UITask* ui_task = NULL;

// NodePrefs' radio part: the CLI side is not used by the screens
bool CommonRadioPrefs::handleCommand(const char*, uint32_t, char*) { return false; }
bool CommonRadioPrefs::setByKey(const char*, const char*) { return false; }
bool CommonRadioPrefs::getByKey(const char*, char*, size_t) { return false; }

void StrHelper::strncpy(char* dest, const char* src, size_t buf_sz) {   // as in TxtDataHelpers.cpp
  while (buf_sz > 1 && *src) { *dest++ = *src++; buf_sz--; }
  *dest = 0;
}
void delay(unsigned long ms) { sim_millis += ms; }

ColorVal UIColor::window_bkg = 0, UIColor::title_bkg = 0, UIColor::title_txt = 1, UIColor::primary_txt = 1,
         UIColor::secondary_txt = 1, UIColor::warning_txt = 1, UIColor::popup_bkg = 0, UIColor::popup_txt = 1,
         UIColor::corp_blue = 1;

// ---------------------------------------------------------------- display: SSD1306 + Adafruit GFX text

// The part of Adafruit_GFX / Adafruit_SSD1306 that AdafruitGfxUtf8.h uses, drawing into a 128x64 framebuffer.
// The text decoding itself is the firmware's AdafruitGfxUtf8.h, so the screenshots match the device.
class SimGfx {
public:
  uint8_t fb[64][128];
  int16_t _width = 128, cursor_x = 0, cursor_y = 0;
  uint8_t textsize_x = 1, textsize_y = 1;
  uint16_t textcolor = 1, textbgcolor = 1;   // as setTextColor(c): no background
  bool wrap = true;
  SimGfx() { memset(fb, 0, sizeof(fb)); }
  virtual ~SimGfx() {}
  void setCursor(int16_t x, int16_t y) { cursor_x = x; cursor_y = y; }
  void setTextSize(uint8_t s) { textsize_x = textsize_y = s; }
  void setTextColor(uint16_t c) { textcolor = textbgcolor = c; }
  void drawPixel(int16_t x, int16_t y, uint16_t c) { if (x >= 0 && x < 128 && y >= 0 && y < 64) fb[y][x] = c ? 1 : 0; }
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) {
    for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) drawPixel(i, j, c);
  }
  void drawBitmap(int16_t x, int16_t y, const uint8_t* bits, int16_t w, int16_t h, uint16_t c) {   // MSB first
    int bw = (w + 7) / 8;
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
      if (bits[j * bw + i / 8] & (0x80 >> (i & 7))) drawPixel(x + i, y + j, c);
    }
  }
  void drawBitmap(int16_t x, int16_t y, const uint8_t* bits, int16_t w, int16_t h, uint16_t c, uint16_t bg) {
    int bw = (w + 7) / 8;
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
      drawPixel(x + i, y + j, (bits[j * bw + i / 8] & (0x80 >> (i & 7))) ? c : bg);
    }
  }
  // Adafruit_GFX::write with the classic 5x7 font (CP437)
  virtual size_t write(uint8_t c) {
    if (c == '\n') { cursor_x = 0; cursor_y += textsize_y * 8; return 1; }
    if (c == '\r') return 1;
    if (wrap && cursor_x + textsize_x * 6 > _width) { cursor_x = 0; cursor_y += textsize_y * 8; }
    for (int i = 0; i < 5; i++) {
      uint8_t line = font[c * 5 + i];
      for (int j = 0; j < 8; j++, line >>= 1) {
        if (line & 1) fillRect(cursor_x + i * textsize_x, cursor_y + j * textsize_y, textsize_x, textsize_y, textcolor);
      }
    }
    cursor_x += textsize_x * 6;
    return 1;
  }
};

class SimDisplay : public DisplayDriver {
  AdafruitGfxUtf8<SimGfx> gfx;
  uint8_t _shown[64][128];
  bool _on = false;
  uint8_t _color = 1;
public:
  int contrast = 0xFF;
  SimDisplay() : DisplayDriver(128, 64) { memset(_shown, 0, sizeof(_shown)); }
  bool isOn() override { return _on; }
  void turnOn() override { _on = true; }
  void turnOff() override { _on = false; }
  void setContrast(uint8_t level) override { contrast = level; }
  void clear() override { memset(gfx.fb, 0, sizeof(gfx.fb)); }
  void startFrame(ColorVal) override { clear(); setColor(1); gfx.setTextSize(1); gfx.setTextFont(NULL); }
  void setTextSize(int sz) override { gfx.setTextSize(sz); gfx.setTextFont(NULL); }
  void setTextFont(const TextFont* f) override { gfx.setTextSize(1); gfx.setTextFont(f); }
  void setColor(ColorVal c) override { _color = c ? 1 : 0; gfx.setTextColor(_color); }
  void setCursor(int x, int y) override { gfx.setCursor(x, y); }
  void fillRect(int x, int y, int w, int h) override { gfx.fillRect(x, y, w, h, _color); }
  void drawRect(int x, int y, int w, int h) override {
    for (int i = x; i < x + w; i++) { gfx.drawPixel(i, y, _color); gfx.drawPixel(i, y + h - 1, _color); }
    for (int j = y; j < y + h; j++) { gfx.drawPixel(x, j, _color); gfx.drawPixel(x + w - 1, j, _color); }
  }
  void drawXbm(int x, int y, const uint8_t* bits, int w, int h) override { gfx.drawBitmap(x, y, bits, w, h, _color); }
  void print(const char* s) override {
    for (const uint8_t* p = (const uint8_t*)s; *p; p++) gfx.write(*p);
    gfx.flushUtf8();
  }
  uint16_t getTextWidth(const char* str) override {
    const TextFont* f = gfx.textFont();
    return utf8CharCount(str) * (f ? f->w : 6 * gfx.textsize_x);
  }
  void translateUTF8ToBlocks(char* dest, const char* src, size_t dest_size) override {
    translateUTF8ForDisplay(dest, src, dest_size, true, true);   // as SSD1306Display with DISPLAY_CYRILLIC
  }
  void endFrame() override { memcpy(_shown, gfx.fb, sizeof(_shown)); }
  uint8_t shown(int x, int y) const { return _shown[y][x]; }
};

static SimDisplay display;
void SimBoard::powerOff() { display.turnOff(); }

// ---------------------------------------------------------------- PNG (uncompressed deflate, no libraries)

static uint32_t crc_table[256];
static void crcInit() {
  for (uint32_t n = 0; n < 256; n++) {
    uint32_t c = n;
    for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    crc_table[n] = c;
  }
}
static uint32_t crc(const uint8_t* b, size_t n, uint32_t c = 0xFFFFFFFFu) {
  for (size_t i = 0; i < n; i++) c = crc_table[(c ^ b[i]) & 0xFF] ^ (c >> 8);
  return c;
}
static void put32(std::vector<uint8_t>& v, uint32_t x) { v.push_back(x >> 24); v.push_back(x >> 16); v.push_back(x >> 8); v.push_back(x); }
static void chunk(FILE* f, const char* type, const std::vector<uint8_t>& data) {
  std::vector<uint8_t> v;
  put32(v, data.size());
  std::vector<uint8_t> td(type, type + 4);
  td.insert(td.end(), data.begin(), data.end());
  v.insert(v.end(), td.begin(), td.end());
  put32(v, crc(td.data(), td.size()) ^ 0xFFFFFFFFu);
  fwrite(v.data(), 1, v.size(), f);
}

#define SCALE 4
#define BORDER 8

static void savePng(const char* path) {
  const int W = 128 * SCALE + 2 * BORDER, H = 64 * SCALE + 2 * BORDER;
  std::vector<uint8_t> raw;
  // OLED look: light blue-white pixels, black panel, dark grey bezel; brightness follows contrast
  int lit = 120 + display.contrast * 135 / 255;
  for (int y = 0; y < H; y++) {
    raw.push_back(0);   // filter: none
    for (int x = 0; x < W; x++) {
      int px = (x - BORDER) / SCALE, py = (y - BORDER) / SCALE;
      bool inside = x >= BORDER && y >= BORDER && px < 128 && py < 64;
      uint8_t r = 40, g = 40, b = 44;
      if (inside) {
        bool gap = ((x - BORDER) % SCALE == SCALE - 1) || ((y - BORDER) % SCALE == SCALE - 1);
        if (display.isOn() && display.shown(px, py) && !gap) { r = lit * 200 / 255; g = lit * 235 / 255; b = lit; }
        else { r = 6; g = 8; b = 12; }
      }
      raw.push_back(r); raw.push_back(g); raw.push_back(b);
    }
  }
  std::vector<uint8_t> z = { 0x78, 0x01 };
  size_t pos = 0;
  uint32_t a = 1, bsum = 0;
  for (uint8_t c : raw) { a = (a + c) % 65521; bsum = (bsum + a) % 65521; }
  while (pos < raw.size()) {
    size_t n = raw.size() - pos; if (n > 65535) n = 65535;
    z.push_back(pos + n == raw.size() ? 1 : 0);
    z.push_back(n & 0xFF); z.push_back(n >> 8); z.push_back(~n & 0xFF); z.push_back((~n >> 8) & 0xFF);
    z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + n);
    pos += n;
  }
  put32(z, (bsum << 16) | a);
  FILE* f = fopen(path, "wb");
  if (!f) { perror(path); exit(1); }
  const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
  fwrite(sig, 1, 8, f);
  std::vector<uint8_t> ihdr;
  put32(ihdr, W); put32(ihdr, H);
  ihdr.push_back(8); ihdr.push_back(2); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
  chunk(f, "IHDR", ihdr);
  chunk(f, "IDAT", z);
  chunk(f, "IEND", std::vector<uint8_t>());
  fclose(f);
}

// ---------------------------------------------------------------- the scripted mesh

ContactInfo* SimMesh::addContact(const char* name, uint8_t type, uint8_t key0, uint32_t lastmod, uint8_t path_len) {
  ContactInfo& c = contacts[MAX_ANON_CONTACTS + num_contacts++];
  memset(&c, 0, sizeof(c));
  for (int i = 0; i < PUB_KEY_SIZE; i++) c.id.pub_key[i] = key0 + i;
  StrHelper::strncpy(c.name, name, sizeof(c.name));
  c.type = type;
  c.lastmod = lastmod;
  c.out_path_len = path_len;
  // the path goes through Repeater Lozen (0x80), then repeaters without a contact
  if (path_len != OUT_PATH_UNKNOWN) for (int i = 0; i < (path_len & 63); i++) c.out_path[i] = i == 0 ? 0x80 : 0xC0 + i;
  return &c;
}
void SimMesh::addChannel(int idx, const char* name) {
  StrHelper::strncpy(channels[idx].name, name, 32);
  for (int i = 0; i < 16; i++) channels[idx].channel.secret[i] = 0x31 * (idx + 1) + i;   // a key, so it can be muted
}
void SimMesh::addRecent(const char* name, uint32_t ts) {
  AdvertPath& a = recent[num_recent++];
  memset(&a, 0, sizeof(a));
  StrHelper::strncpy(a.name, name, sizeof(a.name));
  a.recv_timestamp = ts;
}
bool SimMesh::getChannel(int idx, ChannelDetails& dest) {
  if (idx < 0 || idx >= MAX_GROUP_CHANNELS) return false;
  dest = channels[idx];
  return true;
}
ContactInfo* SimMesh::lookupContactByPubKey(const uint8_t* key, int prefix_len) {
  for (int i = 0; i < num_contacts; i++) {
    ContactInfo* c = &contacts[MAX_ANON_CONTACTS + i];
    if (memcmp(c->id.pub_key, key, prefix_len) == 0) return c;
  }
  return NULL;
}
bool SimMesh::getContactByIdx(uint32_t idx, ContactInfo& c) {
  if (idx >= (uint32_t)(MAX_ANON_CONTACTS + num_contacts)) return false;
  c = contacts[idx];
  return true;
}
bool SimMesh::sendGroupMessage(uint32_t, mesh::GroupChannel&, const char*, const char* text, int) {
  snprintf(last_sent, sizeof(last_sent), "%s", text);
  return tx_allowed;
}
int SimMesh::sendMessage(const ContactInfo&, uint32_t, uint8_t, const char* text, uint32_t& ack, uint32_t& timeout) {
  snprintf(last_sent, sizeof(last_sent), "%s", text);
  ack = last_ack = ++next_ack;
  timeout = 8000;
  return MSG_SEND_SENT_FLOOD;
}
int SimMesh::getRecentlyHeard(AdvertPath dest[], int max_num) {
  int n = max_num < num_recent ? max_num : num_recent;
  for (int i = 0; i < n; i++) dest[i] = recent[i];
  return n;
}

// ---------------------------------------------------------------- scenario helpers

static std::string out_dir = "out";
static std::string lang_tag;
static int shot_no = 0;
static FILE* manifest = NULL;

static void run(unsigned long ms) {   // let the UI run for a while, 10 ms per loop
  for (unsigned long t = 0; t < ms; t += 10) { ui_task->loop(); sim_millis += 10; }
  ui_task->loop();
}
static void press()    { encoder_btn.push(BUTTON_EVENT_CLICK); run(50); }
static void hold()     { encoder_btn.push(BUTTON_EVENT_LONG_PRESS); run(50); }
static void back()     { user_btn.push(BUTTON_EVENT_CLICK); run(50); }
static void holdBack() {   // to standby; on standby it locks the keys, so unlock again
  user_btn.push(BUTTON_EVENT_LONG_PRESS); run(50);
  if (ui_task->isLocked()) { user_btn.push(BUTTON_EVENT_LONG_PRESS); run(900); }
}
static void turn(int n) {   // slow turn: one detent at a time (no acceleration)
  for (int i = 0; i < (n < 0 ? -n : n); i++) { sim_rotary.turn(n < 0 ? -1 : 1); run(150); }
}
static void spin(int n) { sim_rotary.turn(n); run(50); }   // fast spin: all detents at once

static void shotFrame(const char* name, const char* caption) {   // the frame as it is now
  char path[256];
  snprintf(path, sizeof(path), "%s/%02d_%s_%s.png", out_dir.c_str(), ++shot_no, name, lang_tag.c_str());
  savePng(path);
  if (manifest) fprintf(manifest, "%s\t%s\t%s\n", lang_tag.c_str(), path + out_dir.size() + 1, caption);
}

static void shot(const char* name, const char* caption) {
  ui_task->loop();
  shotFrame(name, caption);
}

static void receive(UITask& ui, bool channel, int ch_idx, const ContactInfo* from, const char*, const char* text) {
  if (!channel) {   // as the mesh delivers it: with the signal of the packet
    mesh::Packet pkt;
    pkt._snr = 27;   // +6.75 dB
    pkt.path_len = 2;
    ui.onMessageRecv(&pkt, *from, TXT_TYPE_PLAIN, 0, text);
    radio_driver.recv++;
    return;
  }
  mesh::Packet pkt;   // a channel message, also as the mesh delivers it (mute, mentions)
  pkt._snr = 18;
  pkt.path_len = 1;
  ChannelDetails ch;
  the_mesh.getChannel(ch_idx, ch);
  ui.onChannelMessageRecv(&pkt, ch, text);
  radio_driver.recv++;
}

static void scenario(uint8_t lang) {
  static NodePrefs prefs;
  prefs.~NodePrefs(); new (&prefs) NodePrefs();   // defaults, also for the fields added later
  StrHelper::strncpy(prefs.node_name, "Petko-Z7", sizeof(prefs.node_name));
  prefs.freq = 869.525f; prefs.sf = 11; prefs.cr = 5; prefs.bw = 250.0f; prefs.tx_power_dbm = 22;
  prefs.ui_lang = lang; prefs.tz_offset = 2; prefs.ui_dst = 1;
  prefs.ui_off = 3;   // 5 min, so nothing times out during the script

  // millis() keeps running into the second language: the tools keep their state in statics
  shot_no = 0;
  lang_tag = lang == 0 ? "bg" : "en";
  the_mesh = SimMesh();
  the_mesh.prefs = &prefs;
  for (int i = 0; i < PUB_KEY_SIZE; i++) the_mesh.self_id.pub_key[i] = 0xA0 + i;
  rtc_clock.base = 0;
  board.mv = 3920; board.external = false;
  radio_driver.recv = 0;

  static MultiSerialInterface serial;
  UITask* ui = new UITask(&board, &serial);
  ui_task = ui;
  uint32_t now0 = 1791710400UL;   // 2026-10-11 06:40 UTC
  bool bg = lang == 0;
  ContactInfo* ivan  = the_mesh.addContact(bg ? "Иван" : "Ivan", ADV_TYPE_CHAT, 0x10, now0 - 300, 2);
  ContactInfo* maria = the_mesh.addContact(bg ? "Мария" : "Maria", ADV_TYPE_CHAT, 0x20, now0 - 4000, 0);
  the_mesh.addContact(bg ? "Георги Петров" : "George Peterson", ADV_TYPE_CHAT, 0x30, now0 - 90000, OUT_PATH_UNKNOWN);
  the_mesh.addContact("Alice", ADV_TYPE_CHAT, 0x40, now0 - 600, 1);
  the_mesh.addContact("Bob", ADV_TYPE_CHAT, 0x50, now0 - 7200, 3);
  the_mesh.addContact(bg ? "Клуб Витоша" : "Vitosha club", ADV_TYPE_ROOM, 0x60, now0 - 1800, 2);
  the_mesh.addContact(bg ? "Добри" : "Dobri", ADV_TYPE_CHAT, 0x70, now0 - 120, 1);
  the_mesh.addContact("Repeater Lozen", ADV_TYPE_REPEATER, 0x80, now0 - 60, 1);
  the_mesh.addChannel(0, "Public");
  the_mesh.addChannel(1, "#bg-mesh");

  ui->begin(&display, &sensors, &prefs);
  run(200);
  shot("splash", bg ? "Начален екран" : "Splash");
  run(2600);
  shot("antenna", bg ? "Въпрос за антената: нищо не е избрано, първото движение избира" : "Antenna question: nothing preselected, the first move picks");
  press();
  shot("antenna_nudge", bg ? "Enter преди избор: подсказка" : "Enter before a choice: a hint");
  turn(-1);
  shot("antenna_yes", bg ? "Антена: избрано Да (Back = не, само приемане)" : "Antenna: Yes picked (Back = no, receive only)");
  press();
  run(1300);

  // standby before any clock or message
  shot("standby_empty", bg ? "Standby без час и съобщения: BT PIN и последно чут" : "Standby without clock or messages: BT PIN, last heard");
  rtc_clock.setCurrentTime(now0 + 1);
  the_mesh.addRecent("Repeater Lozen", now0 - 30);
  the_mesh.addRecent(bg ? "Добри" : "Dobri", now0 - 90);
  the_mesh.addRecent("Alice", now0 - 600);
  radio_driver.recv = 3;
  run(100);
  turn(1); shot("card_recent", bg ? "Карта: чути наскоро" : "Card: recently heard");
  turn(1); shot("card_radio", bg ? "Карта: радио" : "Card: radio");
  // 24 h of history: charged to 100 % in the evening, then 1 % every 20 minutes
  for (int i = 0; i < TH_DAY_SLOTS; i++) {
    TelemetrySample hs;
    TelemetryHistory::emptySample(hs);
    int pct = i < 40 ? 55 + i : i < 50 ? 95 + (i - 40) / 2 : 100 - (i - 50) / 2;
    if (i >= 70 && i < 76) pct = TH_NONE;   // off for an hour
    hs.v[TH_F_BATT_PCT] = pct;
    the_mesh.history.add(hs, now0 - (TH_DAY_SLOTS - i) * 600);
  }
  turn(1); shot("card_battery", bg ? "Карта: батерия, с оставащо време по спада за последните часове" : "Card: battery, with the time left from the last hours' fall");
  board.external = true; ui->refresh(); run(100);
  shot("card_battery_usb", bg ? "Карта: батерия при USB (мълния в лентата)" : "Card: battery on USB (bolt in the bar)");
  board.external = false; ui->refresh();
  press(); shot("card_batt_graph", bg ? "Карта: батерията за 24 ч (празно = изключен)" : "Card: the battery over 24 h (gap = switched off)");
  ui->onMailboxDelivered(3); run(100);
  shotFrame("mailbox_delivered", bg ? "Пощата на ретранслатора предаде 3 писма след нашия advert" : "The repeater's mailbox handed over 3 messages after our advert");
  run(3000);
  press();
  turn(1);

  // messages arrive
  receive(*ui, false, 0, ivan, NULL, bg ? "Къде си? Чакам те пред входа от 10 минути." : "Where are you? Waiting at the entrance for 10 minutes.");
  run(500);
  shot("standby_new", bg ? "Ново съобщение: инверсна лента за 3 s" : "New message: inverted for 3 s");
  run(3000);
  receive(*ui, true, 1, NULL, "#bg-mesh", bg ? "Добри: Някой чува ли ме от Лозен?" : "Dobri: Can anyone hear me from Lozen?");
  receive(*ui, false, 0, maria, NULL, bg ? "Ок, до после" : "OK, see you later");
  run(3200);
  shot("standby_unread", bg ? "Standby: 3 непрочетени" : "Standby: 3 unread");

  // press on standby opens the conversation of the newest unread
  press();
  shot("thread", bg ? "Натискане от standby: разговорът с най-новото непрочетено, като чат" : "Press on standby: the conversation of the newest unread, as a chat");
  back();
  shot("conversations", bg ? "Разговори: икона, брой непрочетени или възраст" : "Conversations: icon, unread count or age");
  hold();
  shot("conv_actions", bg ? "Задържане: действия за разговор" : "Hold: conversation actions");
  turn(1); press();
  shot("confirm_delete_all", bg ? "Изтрий всички иска потвърждение" : "Delete all asks first");
  back();

  // reply: conversation -> thread, press = what to send
  turn(2); press();
  shot("thread_ivan", bg ? "Разговорът с Иван: съобщението се вижда цялото" : "The conversation with Ivan: the whole message shows");
  hold(); turn(1); press();
  shot("msg_info_in", bg ? "Задържане > Инфо: час, маршрут, сигнал" : "Hold > Details: time, route, signal");
  back();
  press();
  shot("reply_pick", bg ? "Натискане = отговор: Напиши... и готовите" : "Press = reply: Write... and quick replies");
  turn(2); press();
  run(1200);
  shot("send_undo", bg ? "3 s до изпращане, Back отказва" : "3 s before sending, Back cancels");
  run(2000);
  shot("sent_alert", bg ? "Изпратено, обратно в разговора" : "Sent, back to the conversation");
  run(1200);
  shot("thread_pending", bg ? "В разговора: изпратеното чака ACK (часовник)" : "In the thread: the sent one waits for an ACK (clock)");
  uint8_t ackb[4]; memcpy(ackb, &the_mesh.last_ack, 4);
  ui->ackReceived(ackb);
  run(100);
  shot("thread_acked", bg ? "ACK получен: отметка и кратка вибрация" : "ACK received: check mark and a short buzz");

  // a message that is not delivered: hold on Ivan's message > Reply > a quick reply
  hold(); press(); turn(1); press();
  run(3100);
  run(31000);   // three attempts (the last by flood), each waits for its ACK
  shot("thread_failed", bg ? "Без ACK след 3 опита: кръстче, известие и вибрация" : "No ACK after 3 attempts: cross, alert and a buzz");
  run(2000);
  turn(12); hold();
  shot("msg_actions_retry", bg ? "Задържане на недоставено: Изпрати пак" : "Hold on an undelivered one: Send again");
  turn(2); press();
  shot("msg_info_out", bg ? "Инфо за изпратено: опити и състояние" : "Details of a sent one: attempts and state");
  back();
  hold(); turn(3); press();
  shot("confirm_delete_one", bg ? "Изтриване на едно съобщение (потвърждението се изключва от настройките)" : "Deleting one message (confirmation can be turned off)");
  back();
  holdBack();

  // contacts and the keyboard
  ui->markAllRead();     // otherwise a press on standby opens the unread message
  press();               // main menu
  turn(1); press();      // contacts
  shot("contacts", bg ? "Контакти по име, възраст вдясно" : "Contacts by name, age on the right");
  turn(-1);
  shot("contacts_letters", bg ? "Наляво от първия: ред с букви" : "Left from the first: letter row");
  turn(1);
  hold();
  shot("contact_actions", bg ? "Задържане на контакт" : "Hold on a contact");
  turn(5);   // a person: Write, Info, Trace, Favourite, Reset path, Block
  shot("contact_actions_block", bg ? "Последен ред: Блокирай" : "Last row: Block");
  press();
  shot("confirm_block", bg ? "Блокиране иска потвърждение" : "Blocking asks first");
  back();
  hold();
  turn(1); press();
  shot("contact_info", bg ? "Информация за контакт" : "Contact details");
  back();
  hold(); turn(2); press();
  shot("trace_wait", bg ? "Трасиране: чака отговор" : "Trace: waiting for the answer");
  {
    mesh::Packet pkt;
    pkt._snr = 22;
    uint8_t snrs[1] = { (uint8_t)(int8_t)34 };
    uint8_t hashes[1] = { 0x80 };
    run(1400);
    ui->onTraceRecv(&pkt, the_mesh.last_tag, 0, 0, snrs, hashes, 1);
    run(100);
  }
  shot("trace_done", bg ? "Трасиране: SNR на всеки скок и времето" : "Trace: SNR at each hop and the round trip");
  back();
  press();               // contacts: press = write
  press();               // Write...
#ifdef SIM_FOUR
  sim_rotary.setMode(RotaryInputMode::FiveWay);   // four ways: the keys below are what the 5-way or a joystick sends
  // four ways (joystick): the double strip; the keys are sent to the screen as the joystick would
  auto key = [&](char k, int n = 1) { for (int i = 0; i < n; i++) { ui_task->current()->handleInput(k); ui->refresh(); run(50); } };
  shot("kb2_open", bg ? "Двойна лента: получателят за 2 s" : "Double strip: the recipient for 2 s");
  run(2200);
  shot("kb2_start", bg ? "Двойна лента: лента А (а-п, ⇧, интервал) и лента Б (р-я, . , ? !, 123, EN, изпрати)" : "Double strip: A (a-m, shift, space) and B (n-z, . , ? ! ' -, 123, language, send)");
  key(KEY_RIGHT, bg ? 7 : 6);
  shot("kb2_right", bg ? "Надясно по лентата: двата реда се местят заедно" : "Right along the strip: both rows scroll together");
  key(KEY_DOWN);
  shot("kb2_down", bg ? "Долу: клавишът под избрания (по позиция)" : "Down: the key below the selected one (by position)");
  key(KEY_UP);
  key(KEY_ENTER);
  shot("kb2_typed", bg ? "Буква, предложената дума е подчертана" : "A letter; the suggested word is underlined");
  key(KEY_UP);
  shot("kb2_suggest", bg ? "Горе от лента А: курсорът на предложената дума" : "Up from strip A: the cursor on the suggested word");
  key(KEY_ENTER);
  shot("kb2_accepted", bg ? "Натискане: думата е приета" : "Press: the word is taken");
  key(KEY_DOWN); key(KEY_LEFT, 2);
  shot("kb2_lang", bg ? "Лента Б: края е 123, EN, изпрати (кръг)" : "Strip B: its end is 123, language, send (a ring)");
  key(KEY_ENTER);
  shot("kb2_other_lang", bg ? "Езикът сменен: латиница, половината на лента А" : "Language switched: Latin, half on strip A");
  return;
#endif
  shot("keyboard", bg ? "Клавиатура" : "Keyboard");
  turn(7); press();      // "з" / "h"
  shot("keyboard_suggest", bg ? "Предложена дума: курсорът е на нея, натискане я приема" : "Suggested word: the cursor is on it, a press takes it");
  turn(1);
  shot("keyboard_jump", bg ? "Завъртане: обратно на клавишите, на следващата вероятна буква" : "Turn: back on the keys, at the likely next letter");
  press();
  shot("keyboard_suggest2", bg ? "Втора буква: нова подсказка" : "Second letter: a new suggestion");
  press();
  shot("keyboard_accepted", bg ? "Натискане: думата е приета, с интервал" : "Press: the word is taken, with a space");
  hold();
  shot("compose_menu", bg ? "Задържане: меню на клавиатурата" : "Hold: keyboard menu");
  back();
  holdBack();
  the_mesh.sig_known = true; the_mesh.sig_out4 = 34; the_mesh.sig_in4 = 22; run(1100);
  turn(2); shot("card_radio_signal", bg ? "Карта радио: ↑/↓ SNR от trace-а до съседен repeater" : "Radio card: up/down SNR from the trace to a nearby repeater"); turn(-2);
  shot("standby_signal", bg ? "Статус бар: ↑ как ни чува repeater-ът, ↓ как го чуваме (от trace)" : "Status bar: up = how the repeater hears us, down = how we hear it (from a trace)");
  radio_driver.sent++; run(60);
  shotFrame("standby_tx", bg ? "Точка вляво от батерията: пакет изпратен (плътна)" : "Dot left of the battery: a packet sent (filled)");
  run(1000);
  radio_driver.recv++; run(60);
  shotFrame("standby_rx", bg ? "Точка вляво от батерията: пакет приет (кръгче)" : "Dot left of the battery: a packet heard (ring)");
  run(1000);

  // menus
  press();
  shot("main_menu", bg ? "Главно меню" : "Main menu");
  turn(2); press();
  shot("channels", bg ? "Канали: възраст на последното съобщение" : "Channels: age of the last message");
  turn(1); press();
  shot("channel_thread", bg ? "Натискане на канал: неговият разговор" : "Press on a channel: its conversation");
  hold(); turn(5);
  shot("msg_actions_channel", bg ? "Съобщение в канал: Заглуши подател / канал" : "Channel message: Mute sender / channel");
  press();
  shot("confirm_mute_channel", bg ? "Заглушаване на канал иска потвърждение" : "Muting a channel asks first");
  back();
  back();
  hold();
  shot("channel_actions", bg ? "Задържане на канал: пиши, заглуши, изтрий" : "Hold on a channel: write, mute, delete");
  turn(1); press(); run(900);
  shot("channels_muted", bg ? "Заглушен канал: без вибрация и светване" : "Muted channel: no buzz, screen stays off");
  turn(1); press();
  shot("channel_new", bg ? "+ Нов канал: име на #канал с клавиатурата" : "+ New channel: a #channel name on the keyboard");
  back();
  back();

  // network tools
  turn(1); press();
  shot("network_menu", bg ? "Мрежа" : "Network");
  press();
  shot("nearby_wait", bg ? "Наблизо: търси ретранслатори" : "Nearby: looking for repeaters");
  {
    static const struct { uint8_t key0; int8_t in4, out4; } R[] = { { 0x80, 38, 30 }, { 0xC1, -14, -6 }, { 0xD7, 9, 18 } };
    for (auto& r : R) {
      mesh::Packet pkt;
      pkt._snr = r.in4;
      pkt.payload[0] = CTL_TYPE_NODE_DISCOVER_RESP | ADV_TYPE_REPEATER;
      pkt.payload[1] = (uint8_t)r.out4;
      memcpy(&pkt.payload[2], &the_mesh.last_tag, 4);
      for (int i = 0; i < 8; i++) pkt.payload[6 + i] = r.key0 + i;
      pkt.payload_len = 14;
      run(700);
      ui->onControlDataRecv(&pkt);
    }
    run(200);
  }
  shot("nearby", bg ? "Наблизо: по сила на сигнала (SNR)" : "Nearby: by signal strength (SNR)");
  press();
  shot("nearby_node", bg ? "Ретранслатор: как ни чува и как го чуваме" : "A repeater: how it hears us and how we hear it");
  back(); back();
  turn(1); press();
  {   // half a minute of channel: noise around -118, four packets at their own level
    static const int8_t PK[] = { -96, -104, -88, -101 };
    int k = 0;
    for (int i = 0; i < 60; i++) {
      radio_driver.idle = -118 + (i * 7 % 5) - 2;
      if (i % 14 == 6 && k < 4) { radio_driver.rssi = PK[k++]; radio_driver.recv++; }
      run(500);
    }
    radio_driver.idle = -118;
    radio_driver.rssi = -92;
  }
  shot("spectrum", bg ? "Мрежа > Спектър: шумът (точки), пакетите (стълбове), сега и пик" : "Network > Spectrum: noise floor (dots), packets (bars), now and peak");
  back();
  turn(1); press();
  for (int i = 0; i < 36; i++) run(40);
  shot("band_scan", bg ? "Мрежа > Скан лента: ниво по честота около текущия канал" : "Network > Band scan: signal level across frequencies");
  back();
  {
    mesh::Packet p;
    p.header = (4 << 2); p.path_len = 2; p.payload_len = 48;
    ui->onPacketLogged(&p, false, -94, 24);
    p.header = (2 << 2); p.path_len = 0; p.payload_len = 26;
    ui->onPacketLogged(&p, true, 0, 0);
  }
  turn(1); press();
  shot("traffic", bg ? "Мрежа > Трафик: последните пакети в ефира" : "Network > Traffic: recent packets on the air");
  back();
  the_mesh.air_total = 3100;
  turn(1); press();
  shot("airtime", bg ? "Ефирно време: последния час срещу лимита 10%" : "Airtime: the last hour against the 10% limit");
  back();
  turn(1); press();
  shot("range_empty", bg ? "Тест на обхвата" : "Range test");
  press();
  shot("range_pick", bg ? "Цел: ретранслатори, после контакти през тях" : "Target: repeaters, then contacts reached through them");
  press();
  turn(1); press();   // start
  for (int i = 0; i < 4; i++) {   // three answers, one miss
    run(1500);
    if (i != 2) {
      mesh::Packet pkt;
      pkt._snr = 20 - 6 * i;
      uint8_t snrs[1] = { (uint8_t)(int8_t)(28 - 5 * i) };
      uint8_t hashes[1] = { 0x80 };
      ui->onTraceRecv(&pkt, the_mesh.last_tag, 0, 0, snrs, hashes, 1);
    }
    run(28500);
  }
  turn(3);
  shot("range_running", bg ? "Тест на обхвата: SNR натам/обратно, -- = без отговор" : "Range test: SNR there/back, -- = no answer");
  holdBack();
  shot("standby_range", bg ? "Тестът на обхвата върви: икона в лентата" : "The range test runs: an icon in the status row");
  prefs.setRepeatEn(true); ui->refresh(); run(50);
  shot("standby_repeat", bg ? "Препредаване + тест на обхвата: две икони" : "Repeat + range test: two icons");
  prefs.setRepeatEn(false);
  press(); turn(3); press(); turn(2); press();   // Menu > Network > Range test
  turn(1); press();   // stop
  back(); back();

  {   // something in the block list, so the screen has rows (a made-up key, not a contact)
    uint8_t spam[PUB_KEY_SIZE];
    for (int i = 0; i < PUB_KEY_SIZE; i++) spam[i] = 0xE0 + i;
    the_mesh.filter().blockKey(spam);
    the_mesh.muteSender("Spammer");
    the_mesh.hideChannel(1);
  }
  turn(1); press();
  shot("settings", bg ? "Настройки: групи" : "Settings: groups");
  for (int g = 0; g < 6; g++) {
    press();
    char name[24]; snprintf(name, sizeof(name), "settings_%d", g);
    static const char* GB[] = { "Настройки: екран", "Настройки: управление", "Настройки: съобщения", "Настройки: радио", "Настройки: време", "Настройки: система" };
    static const char* GE[] = { "Settings: display", "Settings: controls", "Settings: messages", "Settings: radio", "Settings: time", "Settings: system" };
    shot(name, bg ? GB[g] : GE[g]);
    if (g == 0) {
      press(); turn(2); shot("edit_menu_size", bg ? "Размер на менютата (стойността е в този размер)" : "Menu size (the value is shown in that size)"); back();
      turn(3); press(); turn(1); shot("edit_brightness", bg ? "Редакция на стойност (яркостта се вижда веднага)" : "Value editor (brightness previews live)"); back();
    }
    if (g == 1) {   // Input: Direction, Steps, Vibration, Skip, Lock
      turn(4); press(); shot("edit_lock", bg ? "Заключване: ръчно или при изгасване" : "Key lock: by hand or when the screen goes off"); back();
      sim_rotary.setMode(RotaryInputMode::FiveWay);   // the 5-way on the encoder pins instead
      ui->refresh(); run(50);
      turn(-5);
      shot("hardware_5way", bg ? "Вход с 5 посоки: без „Стъпки“, с настройки за осите" : "Input with the 5-way: no steps row, axis settings first");
      press();
      shot("edit_flip_ud", bg ? "Обърни ↕: включено или изключено" : "Flip ↕: on or off");
      back();
      sim_rotary.setMode(RotaryInputMode::Encoder);
    }
    if (g == 2) {
      turn(1); press(); shot("edit_wake", bg ? "Кога светва екранът за съобщение" : "When a message turns the screen on"); back();
      turn(4); press(); shot("templates", bg ? "Бързи отговори" : "Quick replies"); run(300);
      back();   // out of the templates editor (the shot above shows it)
      turn(1); press(); shot("words", bg ? "Научени думи: изтриване (още няма)" : "Learned words: clear (none yet)"); run(2000);
      turn(1); press();
      shot("blocked_list", bg ? "Блокирани: ключ, подател (@), канал (#)" : "Blocked: key, sender (@), channel (#)");
      press();
      shot("blocked_remove_q", bg ? "Махане от списъка иска потвърждение" : "Removing an entry asks first");
      back(); back();
    }
    if (g == 3) {
      turn(2); press(); turn(-1); press(); shot("antenna_never", bg ? "Антена: никога иска потвърждение" : "Antenna: never asks first"); back(); back();
      turn(2); press(); turn(1); shot("edit_preset", bg ? "Радио пресет" : "Radio preset"); back();   // past Signal
      turn(1); press(); shot("edit_path_hash", bg ? "Хеш път: 1, 2 или 3 байта" : "Path hash: 1, 2 or 3 bytes"); back();
      turn(1); press(); shot("edit_telem", bg ? "Телеметрия: батерия и сензори" : "Telemetry: battery and sensors"); back();
      turn(1); press(); shot("edit_loc", bg ? "Локация: отделно от телеметрията (по подразбиране изкл.)" : "Location: apart from telemetry (off by default)"); back();
      turn(1); press(); turn(1); press();
      shot("repeat_q", bg ? "Репийтър: само при авария" : "Repeat: emergencies only"); back(); back();
    }
    if (g == 4) {   // Time: the time itself, set by hand, sync, zone, summer time
      press(); shot("edit_datetime", bg ? "Ръчно въвеждане на дата и час" : "Setting the date and time by hand");
      press(); press(); turn(1); shot("edit_datetime_year", bg ? "Ръчно въвеждане: годината" : "Set by hand: the year"); back();
      turn(3); press(); shot("edit_tz", bg ? "Часова зона" : "Time zone"); back();
    }
    if (g == 5) {
      turn(2); press(); turn(3); shot("edit_battery", bg ? "Калибрация: въведи волтажа от мултиметъра" : "Calibration: enter the multimeter reading"); back();
      turn(3); press();
      shot("hardware", bg ? "Хардуер: диагностика, тестове и показания" : "Hardware: diagnose, tests, and readings");
      turn(1); press(); turn(3); press(); hold(); turn(-1);
      shot("encoder_test", bg ? "Тест вход: завъртания, натискания, задържания" : "Input test: turns, presses, holds");
      back(); turn(1); press();
      shot("display_test", bg ? "Тест екран: подсказка на първия образ" : "Screen test: a hint on the first pattern");
      back(); back();
      turn(1); press(); shot("about", bg ? "За устройството" : "About"); back();
      turn(2); shot("settings_update", bg ? "Ъпдейт на фърмуера от менюто" : "Firmware update from the menu");
      press(); shot("update_usb_q", bg ? "Рестарт в bootloader-а (USB диск за UF2)" : "Restart into the bootloader (USB drive for a UF2)"); back();
    }
    back();
    turn(1);
  }
  holdBack();

  // key lock: hold Back on standby
  user_btn.push(BUTTON_EVENT_LONG_PRESS); run(50);
  turn(3);    // nothing happens: the screen stays off
  press();
  shot("locked", bg ? "Заключено: натискане показва как се отключва" : "Locked: a press shows how to unlock");
  user_btn.push(BUTTON_EVENT_LONG_PRESS); run(900);

  // quick menu, hibernate
  hold();
  shot("quick_menu", bg ? "Бързо меню: BT с PIN" : "Quick menu: BT with PIN");
  turn(-1); press();
  shot("hibernate_confirm", bg ? "Хибернация?" : "Hibernate?");
  turn(-1);   // the marker starts on no
  encoder_btn.push(BUTTON_EVENT_CLICK);
  ui->loop();   // runs hibernate(): draws, waits, "powers off"
  display.turnOn();
  shotFrame("hibernate", bg ? "Изключване: екранът гасне веднага" : "Power off: the screen goes dark at once");
  ui->drawPowerOffCountdown(1500);
  shotFrame("poweroff_hold", bg ? "Back + енкодер задържани: пусни за отказ" : "Back + push held: let go to cancel");

  // low battery
  holdBack();
  uint8_t off = prefs.ui_off;
  prefs.ui_off = 3;   // 5 min: the screen stays on until the warning
  run(1000);   // the "unlocked" alert of holdBack() goes away
  board.mv = 3540;
  // the shown value is an average of readings 8 s apart: the warning comes after about a minute
  for (int t = 0; t < 1500 && !ui->alertShowing(); t++) run(100);
  run(100);
  shotFrame("low_battery", bg ? "Батерия под 10%: известие и дълга вибрация" : "Battery below 10%: alert and a long buzz");
  board.mv = 3920;
  run(3000);
  prefs.ui_off = off;

  // the other text sizes: menus, lists and messages
  for (int t = 1; t <= 3; t++) {
    prefs.ui_menu_sz = t;
    prefs.ui_text_sz = t;
    static const char* TAGS[] = { "", "medium", "small", "tiny" };
    static const char* TB[] = { "", "среден размер", "малък размер", "мини размер" };
    static const char* TE[] = { "", "medium size", "small size", "tiny size" };
    const char* tag = TAGS[t];
    const char* tb = TB[t];
    const char* te = TE[t];
    char name[32], cap[96];
    holdBack();
    press();
    snprintf(name, sizeof(name), "main_menu_%s", tag);
    snprintf(cap, sizeof(cap), "%s: %s", bg ? "Главно меню" : "Main menu", bg ? tb : te); shot(name, cap);
    if (t >= 2) {   // the icon strip: the cursor on Network
      turn(3);
      snprintf(name, sizeof(name), "main_menu_net_%s", tag);
      snprintf(cap, sizeof(cap), "%s: %s", bg ? "Лента с икони, Мрежа" : "Icon strip, Network", bg ? tb : te); shot(name, cap);
      turn(-3);
    }
    press();
    snprintf(name, sizeof(name), "conversations_%s", tag);
    snprintf(cap, sizeof(cap), "%s: %s", bg ? "Разговори" : "Conversations", bg ? tb : te); shot(name, cap);
    turn(2); press();
    snprintf(name, sizeof(name), "thread_%s", tag);
    snprintf(cap, sizeof(cap), "%s: %s", bg ? "Разговор" : "Thread", bg ? tb : te); shot(name, cap);
    turn(-9);
    snprintf(name, sizeof(name), "thread_top_%s", tag);
    snprintf(cap, sizeof(cap), "%s: %s", bg ? "Разговор, по-нагоре" : "Thread, scrolled up", bg ? tb : te); shot(name, cap);
    hold();
    snprintf(name, sizeof(name), "msg_actions_%s", tag);
    snprintf(cap, sizeof(cap), "%s: %s", bg ? "Действия" : "Actions", bg ? tb : te); shot(name, cap);
    holdBack();
    press(); turn(1); press();
    snprintf(name, sizeof(name), "contacts_%s", tag);
    snprintf(cap, sizeof(cap), "%s: %s", bg ? "Контакти" : "Contacts", bg ? tb : te); shot(name, cap);
    turn(-1);
    snprintf(name, sizeof(name), "contacts_letters_%s", tag);
    snprintf(cap, sizeof(cap), "%s: %s", bg ? "Ред с букви" : "Letter row", bg ? tb : te); shot(name, cap);
  }
  // menus large, content small (the old "mixed" choice)
  prefs.ui_menu_sz = 0;
  prefs.ui_text_sz = 2;
  holdBack();
  press();
  shot("main_menu_mixed", bg ? "Меню голям, текст малък: главно меню" : "Menu large, text small: main menu");
  press();
  shot("conversations_mixed", bg ? "Меню голям, текст малък: разговори" : "Menu large, text small: conversations");
  prefs.ui_text_sz = 0;
  holdBack();

  // the standby cards in the other home font sizes (the status row stays large)
  for (int t = 1; t <= 3; t++) {
    static const char* TAGS[] = { "", "medium", "small", "tiny" };
    prefs.ui_home_sz = t;
    holdBack();
    char name[32];
    for (int card = 0; card < 4; card++) {
      static const char* CN[] = { "summary", "recent", "radio", "battery" };
      snprintf(name, sizeof(name), "home_%s_%s", CN[card], TAGS[t]);
      shot(name, bg ? "Начален екран: друг шрифт" : "Home screen: other font size");
      turn(1);
    }
  }
  prefs.ui_home_sz = 0;
  holdBack();

  // big digits (home clock, battery), the @ badge, outgoing and incoming messages in a chat at the four sizes, quiet hours
  prefs.ui_menu_sz = prefs.ui_text_sz = prefs.ui_home_sz = 0;
  holdBack();
  run(1000);
  shot("home_clock", bg ? "Началният екран: големият часовник (цифри 14x26)" : "Home screen: the big clock (14x26 digits)");
  turn(3);
  shot("home_battery_big", bg ? "Карта батерия: процентът с големите цифри" : "Battery card: the percent in the big digits");
  turn(2);
  receive(*ui, true, 1, NULL, "#bg-mesh", bg ? "Добри: @Petko-Z7 чуваш ли ме от Лозен?" : "Dobri: @Petko-Z7 can you hear me from Lozen?");
  ContactInfo* nina = the_mesh.addContact(bg ? "Нина" : "Nina", ADV_TYPE_CHAT, 0x90, now0 - 60, 1);
  receive(*ui, false, 0, nina, NULL, bg ? "Идваш ли довечера в хижата?" : "Are you coming to the hut tonight?");
  run(3500);
  shot("home_mention", bg ? "Непрочетено с @ за нас: значка след броя на съобщенията" : "An unread message names us: the @ badge after the count");
  press();
  back();
  shot("conv_mention", bg ? "Разговори: каналът с непрочетено @ има @ вместо плика" : "Conversations: the channel with an unread @ shows @ instead of the envelope");
  holdBack();
  const uint8_t* nk = nina->id.pub_key;
  uint32_t nts = rtc_clock.getCurrentTime();
  ui->addSent(nina->name, MSG_SRC_CONTACT, 0, nk, bg ? "Да, тръгвам в шест." : "Yes, I leave at six.", nts, 0, 0);
  receive(*ui, false, 0, nina, NULL, bg ? "Супер, вземи картата и фенер, ако имаш." : "Great, bring the map and a torch if you have one.");
  ui->addSent(nina->name, MSG_SRC_CONTACT, 0, nk, bg ? "Ок" : "Ok", nts, 0x7777, 8000);
  uint8_t ack7[4] = { 0x77, 0x77, 0, 0 };
  ui->ackReceived(ack7);
  ui->addSent(nina->name, MSG_SRC_CONTACT, 0, nk, bg ? "Ще се обадя от пътя." : "I will call from the road.", nts, 0x8888, 8000);
  run(3500);
  for (int t = 2; t <= 3; t++) {   // the 8x8 @ in the lists of the small sizes
    prefs.ui_menu_sz = prefs.ui_text_sz = t;
    if (t == 3) {   // the first pass read them: again, the mention in the channel, a plain one from Nina
      receive(*ui, true, 1, NULL, "#bg-mesh", bg ? "Добри: @Petko-Z7 там ли си?" : "Dobri: @Petko-Z7 are you there?");
      receive(*ui, false, 0, nina, NULL, bg ? "Чакам те" : "Waiting for you");
      run(3500);
    }
    holdBack();
    press(); back();   // the newest unread, then up to the conversations
    shot(t == 2 ? "conv_mention_small" : "conv_mention_tiny", bg ? "Разговори с непрочетено @ при малък шрифт (икона 8x8)" : "Conversations with an unread @ at the small sizes (8x8 icon)");
  }
  ui->markAllRead();   // so a press on standby opens the menu, not the newest unread
  for (int t = 0; t <= 3; t++) {
    static const char* TAGS[] = { "large", "medium", "small", "tiny" };
    static const char* TB[] = { "голям размер", "среден размер", "малък размер", "мини размер" };
    static const char* TE[] = { "large size", "medium size", "small size", "tiny size" };
    prefs.ui_menu_sz = prefs.ui_text_sz = t;
    holdBack();
    press(); press(); press();   // menu, conversations (newest first: Nina), her chat
    turn(-1);
    char name[32], cap[112];
    snprintf(name, sizeof(name), "chat_mix_%s", TAGS[t]);
    snprintf(cap, sizeof(cap), "%s: %s", bg ? "Чат: мои (точкова линия вляво) и техни, разделител между тях" : "Chat: mine (dotted line on the left) and theirs, a separator between", bg ? TB[t] : TE[t]);
    shot(name, cap);
    if (t == 0 || t == 1) {
      turn(-2);
      snprintf(name, sizeof(name), "chat_mix_top_%s", TAGS[t]);
      snprintf(cap, sizeof(cap), "%s: %s", bg ? "Чат, по-нагоре" : "Chat, further up", bg ? TB[t] : TE[t]);
      shot(name, cap);
    }
  }
  prefs.ui_menu_sz = prefs.ui_text_sz = 0;
  holdBack();
  // quiet hours: 23:40 local time is inside preset 1 (22:00-07:00)
  prefs.ui_quiet = 1;
  rtc_clock.setCurrentTime(now0 + 14 * 3600);
  ui->refresh();
  run(1000);
  shot("home_quiet", bg ? "Тихи часове (22-07): луна в лентата" : "Quiet hours (22-07): a moon in the status bar");
  prefs.ui_quiet = 0;
  rtc_clock.setCurrentTime(now0 + 3600);
  holdBack();

  // favourite contacts: stars first, in both sorts; the letter row starts with a star
  prefs.ui_menu_sz = prefs.ui_text_sz = 0;
  prefs.ui_csort = 0;
  holdBack();
  ui->markAllRead();
  { uint8_t k = 0x40; the_mesh.lookupContactByPubKey(&k, 1)->flags = 1; k = 0x70; the_mesh.lookupContactByPubKey(&k, 1)->flags = 1; }   // Alice, Dobri
  press(); turn(1); press();   // Menu > Contacts
  shot("contacts_fav", bg ? "Любими най-отгоре (звезда), после по име" : "Favourites on top (a star), then by name");
  turn(-1);
  shot("contacts_fav_letters", bg ? "Редът с букви започва със звезда: скача при любимите" : "The letter row starts with a star: it jumps to the favourites");
  turn(1);
  hold(); turn(3);
  shot("contact_actions_fav", bg ? "Действия на контакт: Любим: да (натискане го сменя)" : "Contact actions: Fav: yes (a press toggles it)");
  press();   // Alice is no favourite any more: she moves down, the cursor follows her
  run(1200);
  shot("contacts_fav_toggled", bg ? "Любим е махнат: контактът отиде при другите, курсорът го следва" : "Fav removed: the contact moved to the others, the cursor follows");
  holdBack();
  prefs.ui_csort = 1;
  press(); turn(1); press();
  shot("contacts_fav_recent", bg ? "Любими най-отгоре и по последно чут" : "Favourites on top, then most recently heard");
  holdBack();
  prefs.ui_csort = 0;

  // range test: the graph, the new rows
  the_mesh.tx_allowed = true;
  press(); turn(3); press(); turn(2); press();   // Menu > Network > Range test
  turn(1); press();   // start
  {
    static const int OUT[8] = { 40, 28, 12, -8, -50, 0, -68, 20 }, BACK[8] = { 32, 20, 8, -12, -60, 0, -52, 12 };
    for (int i = 0; i < 8; i++) {
      run(1500);
      if (i != 5) {   // one miss
        mesh::Packet pkt;
        pkt._snr = BACK[i];
        uint8_t snrs[1] = { (uint8_t)(int8_t)OUT[i] };
        uint8_t hashes[1] = { 0x80 };
        ui->onTraceRecv(&pkt, the_mesh.last_tag, 0, 0, snrs, hashes, 1);
      }
      run(28500);
    }
  }
  turn(4);
  shot("range_list_rows", bg ? "Тест на обхвата: Графика и Вибро" : "Range test: Graph and Buzz rows");
  press();
  shot("range_list_buzz", bg ? "Вибро: да (вибрации = чертички на по-слабата посока)" : "Buzz: yes (pulses = link bars of the weaker direction)");
  turn(-1); press();
  shot("range_graph", bg ? "Графика: последният отговор с големи цифри, линии за последните 8" : "Graph: the last answer in big digits, lines for the last 8");
  run(1500);
  {   // the next answer comes: the screen follows
    mesh::Packet pkt;
    pkt._snr = 30;
    uint8_t snrs[1] = { (uint8_t)(int8_t)36 };
    uint8_t hashes[1] = { 0x80 };
    ui->onTraceRecv(&pkt, the_mesh.last_tag, 0, 0, snrs, hashes, 1);
  }
  run(100);
  shot("range_graph_new", bg ? "Нов отговор: екранът се обновява сам" : "A new answer: the screen redraws by itself");
  run(40000);
  shot("range_graph_miss", bg ? "Без отговор: -- и чертичка долу" : "No answer: -- and a tick at the bottom");
  back(); turn(1); press();   // buzz off again (it is kept in RAM)
  turn(-4); press();          // stop
  back(); back();

  // profiles in the Quick menu: the list opens on the current one, turn = relative move
  prefs.vibe_quiet = 0; prefs.buzzer_quiet = 0; prefs.ui_bright_lvl = 9;
  the_mesh.tx_allowed = true;
  holdBack(); run(1000);
  hold(); turn(3);
  shot("quick_profile", bg ? "Бързо меню: ред Профил" : "Quick menu: the Profile row");
  press();
  shot("profile_list", bg ? "Профили: текущият е с отметка" : "Profiles: the current one has a check mark");
  turn(1); press();   // Quiet
  if (!prefs.vibe_quiet || !prefs.buzzer_quiet || prefs.ui_bright_lvl != 1 || !the_mesh.tx_allowed) { fprintf(stderr, "profile Quiet wrong\n"); exit(1); }
  press();
  shot("profile_list_quiet", bg ? "Профил Тих: вибрация и звук изключени, най-ниска яркост" : "Quiet profile: vibration and sound off, lowest brightness");
  turn(1); press();   // Stealth, from the snapshot: TX off
  if (the_mesh.tx_allowed || !prefs.vibe_quiet) { fprintf(stderr, "profile Stealth wrong\n"); exit(1); }
  press();
  shot("profile_list_stealth", bg ? "Профил Невидим: като Тих, но без предаване" : "Stealth profile: like Quiet, receive only");
  turn(1); press();   // SOS asks first
  shot("profile_sos_confirm", bg ? "Авариен пита като Настройки > Радио > Препредаване" : "SOS asks like Settings > Radio > Repeat");
  turn(-1); press();   // yes (the marker starts on no): 869.525 MHz does not allow repeat
  shot("profile_sos_refused", bg ? "Честотата не позволява препредаване: профилът не се сменя" : "The frequency does not allow repeat: the profile stays");
  if (prefs.isRepeatEn() || the_mesh.tx_allowed || !prefs.vibe_quiet) { fprintf(stderr, "profile SOS refusal changed something\n"); exit(1); }
  run(1600);
  prefs.freq = 869.495f;
  press(); turn(1); press();   // SOS again, now allowed
  turn(-1); press();           // yes: TX was off, so the antenna question comes
  shot("profile_sos_antenna", bg ? "Авариен с изключено предаване: пак въпросът за антената" : "SOS with TX off: the antenna question again");
  turn(-1); press();
  run(1300);
  if (!prefs.isRepeatEn() || !the_mesh.tx_allowed || prefs.vibe_quiet || prefs.ui_bright_lvl != 9) { fprintf(stderr, "profile SOS wrong\n"); exit(1); }
  press();
  shot("profile_list_sos", bg ? "Профил Авариен: препредаване и предаване, звукът както преди" : "SOS profile: repeat and TX on, sound as before");
  turn(-3); press();   // Normal: the snapshot
  if (prefs.isRepeatEn() || prefs.vibe_quiet || prefs.buzzer_quiet || prefs.ui_bright_lvl != 9 || !the_mesh.tx_allowed) { fprintf(stderr, "profile Normal did not restore\n"); exit(1); }
  // SOS from Stealth with "no" to the antenna: nothing changes (no repeat without TX)
  press(); turn(2); press();   // Stealth
  press(); turn(1); press();   // SOS asks first
  turn(-1); press();           // yes: the antenna question
  turn(1); press();            // no
  run(1300);
  if (prefs.isRepeatEn() || the_mesh.tx_allowed || !prefs.vibe_quiet) { fprintf(stderr, "profile SOS after antenna no changed something\n"); exit(1); }
  press(); turn(-2); press();  // Normal: TX back on asks about the antenna
  turn(-1); press();
  run(1300);
  if (prefs.vibe_quiet || !the_mesh.tx_allowed) { fprintf(stderr, "profile Normal after Stealth wrong\n"); exit(1); }
  prefs.freq = 869.525f;
  holdBack();

  // rescue screen
  ui->enterRescue();
  run(100);
  shot("rescue", bg ? "CLI rescue (задържан Back по време на началния екран)" : "CLI rescue (Back held during the splash)");
}

int main(int argc, char** argv) {
  if (argc > 1) out_dir = argv[1];
  crcInit();
  std::string m = out_dir + "/manifest.tsv";
  manifest = fopen(m.c_str(), "w");
  if (!manifest) { perror(m.c_str()); return 1; }
  scenario(0);
  scenario(1);
  fclose(manifest);
  printf("screens written to %s\n", out_dir.c_str());
  return 0;
}
