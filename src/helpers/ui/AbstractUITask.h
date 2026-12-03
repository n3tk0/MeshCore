#pragma once

#include <MeshCore.h>
#include <helpers/ui/DisplayDriver.h>
#include <helpers/ui/UIScreen.h>
#include <helpers/SensorManager.h>
#include <helpers/MultiSerialInterface.h>
#include <helpers/MeshEventListener.h>
#include <helpers/CompanionNodePrefs.h>
#include <Arduino.h>

#ifdef PIN_BUZZER
  #include <helpers/ui/buzzer.h>
#endif

enum class UIEventType {
    none,
    contactMessage,
    channelMessage,
    roomMessage,
    newContactMessage,
    ack
};

class AbstractUITask : public MeshEventListener {
protected:
  mesh::MainBoard* _board;
  MultiSerialInterface* _interfaceManager;
  unsigned long _last_input = 0;   // power save: a button or turn, see noteInput()
  void noteInput() { _last_input = millis() ? millis() : 1; }

  AbstractUITask(mesh::MainBoard* board, MultiSerialInterface* interfaceManager = NULL) : _board(board), _interfaceManager(interfaceManager) {
  }

public:
  bool hasConnection() const { return _interfaceManager->isConnected(); }
  uint16_t getBattMilliVolts() const { return _board->getBattMilliVolts(); }
  bool isBluetoothEnabled() const { return _interfaceManager->isBluetoothEnabled(); }
  void enableBluetooth() { _interfaceManager->enableBluetooth(); }
  void disableBluetooth() { _interfaceManager->disableBluetooth(); }

  virtual void notify(UIEventType t = UIEventType::none) = 0;
  // a message alert; by default only when no app is connected (the app shows it then)
  virtual void notifyMsg(UIEventType t, bool connected) { if (!connected) notify(t); }
  // an ACK hash (4 bytes) arrived, for UIs that track their own sent messages
  virtual void ackReceived(const uint8_t* ack) { }
  virtual void loop() = 0;
  unsigned long lastUserInput() const override { return _last_input; }
};
