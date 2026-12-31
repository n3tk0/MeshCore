#pragma once

#include "MyMesh.h"

#if ROOM_WEB

#include <Arduino.h>
#include <esp_ota_ops.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mutex>

#include "RoomFirmware.h"

// New firmware from the web page: the newest GitHub release, or a file the browser sends.
//
// Talking to GitHub takes seconds, so it runs in a task of its own; the file from the browser comes in
// the web server's task. One of them at a time. The image goes to the other app slot, and the room
// restarts only when all of it is there and checked. The new firmware must then prove itself (loop()),
// else the next restart goes back to the old one.
class RoomUpdate {
public:
  enum State { IDLE, CHECKING, DOWNLOADING, UPLOADING, DONE, FAILED };

  void loop(bool online);          // from RoomWeb::loop()
  void confirm();                  // the running firmware works: keep it
  bool close();                    // for `start ota`: nothing starts here any more. False: an update runs
  bool takeDone();                 // once: installed, restart now
  void json(String& out);

  bool check(bool automatic);      // false: busy
  bool install();                  // the release that check() found; false: busy, or there is none

  // the web server's task: begin, any number of writes, then finish or abort
  const char* beginUpload(uint32_t size);
  const char* writeUpload(const uint8_t* data, size_t len);
  const char* finishUpload();
  void abortUpload(const char* err);

private:
  volatile State _state = IDLE;
  volatile bool _closed = false, _done = false;
  volatile bool _confirmed = false;
  std::mutex _confirming;          // confirm() runs in three tasks
  unsigned long _confirm_at = 0;
  unsigned long _online_at = 0;
  volatile uint32_t _got = 0, _size = 0;
  const char* volatile _err = NULL;
  portMUX_TYPE _mux = portMUX_INITIALIZER_UNLOCKED;

  // the last check: only written while CHECKING
  bool _checked = false, _have = false, _newer = false, _same = false;
  unsigned long _checked_at = 0;
  unsigned long _failed_at = 0;    // 0: the last check went well
  char _tag[ROOM_FW_TAG_LEN] = "";
  RoomFwFile _file = {};

  esp_ota_handle_t _handle = 0;
  const esp_partition_t* _part = NULL;
  bool _open = false;
  RoomFwImageCheck* _image = NULL;

  bool idle() const { return _state == IDLE || _state == FAILED; }
  bool claim(State s);
  void end(const char* err);
  bool start(State s, void (*fn)(void*));
  const char* openSlot(uint32_t size);
  const char* writeSlot(const uint8_t* data, size_t len);
  const char* closeSlot();
  void dropSlot();
  const char* runCheck();
  const char* runInstall();
};

extern RoomUpdate room_update;

#endif  // ROOM_WEB
