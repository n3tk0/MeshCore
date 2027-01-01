// SPDX-License-Identifier: GPL-3.0-only
// The microSD card as a disk of the computer at the other end of the cable. On the P4 the USB-C socket has one USB part
// behind it (the fast one), which already carries the log. A disk cannot be added to it while it runs, so the device
// starts again with the disk described from the first moment; a second restart gives the card back to the device.
#include "UITask.h"
#include <USB.h>
#include <USBMSC.h>
#include <tusb.h>
#include <esp_attr.h>
#include <driver/sdmmc_host.h>
#include "P4Board.h"

using namespace l2;

static constexpr uint32_t ASKED = 0x5D15C0DE;
RTC_NOINIT_ATTR static uint32_t usb_asked;              // kept over a restart, not over a loss of power
static sdmmc_card_t disk;
static std::atomic<bool> ejected{false}, ready{false};
static USBMSC* msc = nullptr;

// before USB starts (it starts before setup()): only then can the disk be part of what the computer is told
static struct UsbDiskEarly {
  UsbDiskEarly() {
    if (usb_asked != ASKED) return;
    usb_asked = 0;                                      // once: a crash before the disk is up must not start it again and again
    msc = new USBMSC();
    msc->vendorID("MeshP4"); msc->productID("microSD"); msc->productRevision("1");
    msc->onRead([](uint32_t at, uint32_t ofs, void* to, uint32_t n) -> int32_t { return !ready || ofs || n % 512 || sdmmc_read_sectors(&disk, to, at, n / 512) != ESP_OK ? -1 : (int32_t)n; });
    msc->onWrite([](uint32_t at, uint32_t ofs, uint8_t* from, uint32_t n) -> int32_t { return !ready || ofs || n % 512 || sdmmc_write_sectors(&disk, from, at, n / 512) != ESP_OK ? -1 : (int32_t)n; });
    msc->onStartStop([](uint8_t, bool start, bool eject) -> bool { if (eject && !start) ejected = true; return true; });
    msc->mediaPresent(false);
  }
} usb_disk_early;

const char* UITask::usbDisk() {
  if (_usb) return nullptr;
  if (!_card.in()) return "Няма карта";
  if (_net.busy()) return "Wi-Fi е зает, опитай след минута";
  if (_job >= 0 || _restart_at || updating()) return "Не стана";
  saveAll();
  usb_asked = ASKED;
  _usb = 1; _usb_from = millis();
  restartSoon();
  return nullptr;
}
// from UITask::begin(), once the card has been looked at
void UITask::usbDiskStart() {
  if (!msc) return;
  if (!_card.in() || !_card.lend(disk)) { _usb = 4; restartSoon(); return; }
  msc->begin(disk.csd.capacity, 512);
  ready = true; msc->mediaPresent(true);
  _usb = 2; _usb_from = millis();
}
void UITask::loopUsb(uint32_t ms) {
  if (_usb == 2 && tud_mounted()) _usb = 3;
  if ((_usb == 2 || _usb == 3) && ejected) { ready = false; _usb = 4; restartSoon(); }
}
void UITask::usbEnd() { if (_usb) { if (msc) msc->mediaPresent(false); ready = false; usb_asked = 0; _usb = 4; restartSoon(); } }
// a computer on the USB counts frames; asleep we would drop off it
bool UITask::usbHost(uint32_t ms) {
  bool on = tud_mounted() && !tud_suspended();
  if (on) _usb_at = ms | 1;
  return on || (_usb_at && ms - _usb_at < 1000);
}
