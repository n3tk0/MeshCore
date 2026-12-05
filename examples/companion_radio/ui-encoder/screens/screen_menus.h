// Part of UITask.cpp, included there in one translation unit: main and quick menus.
// Not a standalone header: it relies on the includes, macros and statics above its
// #include line in UITask.cpp, and has no include guard.
// ---------------------------------------------------------------- menus

static ListScreen* network_menu;   // Network: nearby, airtime, range test (defined with the tools)

class MainMenuScreen : public ListScreen {
protected:
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_MENU)); }
  int count() override { return 5; }
  void label(int i, char* buf, size_t n) override {
    static const StrId L[] = { S_MSGS, S_CONTACTS, S_CHANNELS, S_NETWORK, S_SETTINGS };
    snprintf(buf, n, "%s", T(L[i]));
  }
  bool onEnter(int i) override {
    if (i == 0) { conversations->reset(); _task->push(conversations); }
    else if (i == 1) { contacts_screen->open(); _task->push(contacts_screen); }
    else if (i == 2) { channels_screen->open(); channels_screen->reset(); _task->push(channels_screen); }
    else if (i == 3) { network_menu->reset(); _task->push(network_menu); }
    else { settings_screen->reset(); _task->push(settings_screen); }
    return true;
  }
public:
  MainMenuScreen(UITask* task) : ListScreen(task) { }
};

static void doHibernate(UITask* task) { task->hibernate(false); }

class QuickMenuScreen : public ListScreen {
  enum { ADVERT, ADVERT_ALL, TRANSMIT, BLUETOOTH, SYNC,
#if ENV_INCLUDE_GPS == 1
    GPS,
#endif
#ifndef UI_INPUT_ENCODER
    LOCK,   // the Faketec locks with hold Back on the standby screen; the other boards have no such gesture
#endif
    HIBERNATE, COUNT };
protected:
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_QUICK)); }
  int count() override { return COUNT; }
  void label(int i, char* buf, size_t n) override {
    switch (i) {
      case ADVERT: snprintf(buf, n, "%s", T(S_SEND_ADV)); break;
      case ADVERT_ALL: snprintf(buf, n, "%s", T(S_SEND_ADV_ALL)); break;
      case TRANSMIT: snprintf(buf, n, T(S_TX_FMT), the_mesh.isTxAllowed() ? T(S_ON) : T(S_OFF)); break;
      case BLUETOOTH:
        // the pairing PIN is shown while Bluetooth waits for a phone
        if (_task->isBluetoothEnabled() && !_task->hasConnection() && the_mesh.getBLEPin() != 0) {
          snprintf(buf, n, "PIN %06lu", (unsigned long)the_mesh.getBLEPin());
        } else {
          snprintf(buf, n, "BT: %s", _task->isBluetoothEnabled() ? T(S_ON) : T(S_OFF));
        }
        break;
      case SYNC: snprintf(buf, n, "%s", T(S_SYNC)); break;
#if ENV_INCLUDE_GPS == 1
      case GPS: snprintf(buf, n, "GPS: %s", _task->getGPSState() ? T(S_ON) : T(S_OFF)); break;
#endif
#ifndef UI_INPUT_ENCODER
      case LOCK: snprintf(buf, n, "%s", T(S_SET_LOCK)); break;
#endif
      default: snprintf(buf, n, "%s", T(S_HIBERNATE)); break;
    }
  }
  bool onEnter(int i) override {
    switch (i) {
      case ADVERT:
      case ADVERT_ALL:
        if (the_mesh.advert(i == ADVERT_ALL)) {
          _task->notify(UIEventType::ack);
          _task->showAlert(T(S_ADV_SENT), 1000);
        } else {
          _task->showAlert(failText(S_ADV_FAIL), 1000);
        }
        break;
      case TRANSMIT:
        if (the_mesh.isTxAllowed()) {
          _task->setTransmit(false);
          _task->notify(UIEventType::ack);
        } else {
          turnTransmitOn(_task);
        }
        break;
      case BLUETOOTH:
        if (_task->isBluetoothEnabled()) _task->disableBluetooth();
        else _task->enableBluetooth();
        _task->notify(UIEventType::ack);
        break;
      case SYNC:
        doClockSync(_task);
        break;
#if ENV_INCLUDE_GPS == 1
      case GPS:
        _task->toggleGPS();
        break;
#endif
#ifndef UI_INPUT_ENCODER
      case LOCK:
        _task->lock();
        break;
#endif
      default:
        askConfirm(_task, T(S_HIB_Q), doHibernate);
        break;
    }
    return true;
  }
public:
  QuickMenuScreen(UITask* task) : ListScreen(task) { }
};

static MainMenuScreen* main_menu;
static QuickMenuScreen* quick_menu;

