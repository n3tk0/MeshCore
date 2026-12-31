#pragma once

#include "MyMesh.h"

#if ROOM_WEB

#include <DNSServer.h>
#include <ESPAsyncWebServer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <functional>

// Wi-Fi and the web server of the web room server (docs/room_server_web.md).
//
// The web server's handlers run in the async TCP task. They never touch the mesh, the file system
// or Wi-Fi themselves: each hands a function to loop() and waits for it (runInLoop), so that all of
// that stays on one task.
class RoomWeb {
public:
  void begin(MyMesh* mesh);
  void loop();
  void stop();                                     // for `start ota`
  void forgetWifi();                               // and restart
  const char* setPassword(const char* password);   // NULL = ok
  bool usingDefaultPassword();                     // or the password file is damaged
  bool hasOwnPassword();                           // else the admin password opens the page
  void endSessions() { _drop_sessions = true; }    // everybody logs in again
  void formatStatus(char* out, size_t max);

private:
  enum State { OFF, CONNECTING, ONLINE, PORTAL };
  struct Config {
    char magic[4];
    char ssid[33];
    char pass[65];
  };
  struct Session {
    char token[33];
    unsigned long expires;
  };
  static const int SESSIONS = 4;
  static const int LOGIN_TRIES = 5;   // wrong passwords per minute

  MyMesh* _mesh = NULL;
  AsyncWebServer* _server = NULL;
  DNSServer _dns;
  volatile State _state = OFF;
  Config _cfg;
  bool _configured = false;            // set up once: the setup page asks for the password
  unsigned long _deadline = 0;         // CONNECTING: give up; PORTAL: next try of the saved network
  unsigned long _retry_until = 0;      // PORTAL: a try of the saved network is running
  volatile unsigned long _setup_used = 0;   // PORTAL: when somebody last used the setup page, 0 = not
  unsigned long _reconnect_at = 0;
  unsigned long _reboot_at = 0;
  bool _mdns = false;

  // one request at a time from the web server's task to loop()
  enum JobState { IDLE, PENDING, RUNNING };
  volatile JobState _job_state = IDLE;
  std::function<void()>* _job = NULL;
  SemaphoreHandle_t _job_done = NULL;
  portMUX_TYPE _job_mux = portMUX_INITIALIZER_UNLOCKED;

  // only touched by the web server's task
  Session _sessions[SESSIONS] = {};
  unsigned long _failed[LOGIN_TRIES] = {};
  volatile bool _drop_sessions = false;            // set by loop()

  bool runInLoop(std::function<void()> fn);
  void runJob();

  void startStation();
  void startPortal();
  void goOnline();
  bool saveConfig();
  void restartSoon() { _reboot_at = millis() + 2000; if (!_reboot_at) _reboot_at = 1; }
  bool checkPassword(const char* password);

  void routes();
  bool loginBlocked();
  void dropSessionsIfAsked();
  void loginFailed();
  bool authed(AsyncWebServerRequest* req);
  bool allowPost(AsyncWebServerRequest* req);
  void newSession(char* token);
  void endOtherSessions(AsyncWebServerRequest* req);
  static bool cookieToken(AsyncWebServerRequest* req, char* token);

  void handleLogin(AsyncWebServerRequest* req);
  void handleSetup(AsyncWebServerRequest* req);
  void handleScan(AsyncWebServerRequest* req);
  void handleSettings(AsyncWebServerRequest* req);

  AsyncWebServerRequest* _upload = NULL;   // sends a firmware file; only the web server's task
  void firmwareRoutes();
  void firmwareBody(AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total);
};

extern RoomWeb room_web;

#endif  // ROOM_WEB
