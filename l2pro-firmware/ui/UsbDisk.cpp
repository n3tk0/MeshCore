// SPDX-License-Identifier: GPL-3.0-only
// The microSD card as a disk of the computer at the other end of the cable. The device has one USB port with two chips
// behind it: the usual one (the log, flashing) and the one that can be a disk. A restart gives it back.
#include "UITask.h"
#include <USB.h>
#include <USBMSC.h>
#include <tusb.h>
#include <driver/sdmmc_host.h>
#include <soc/rtc_cntl_reg.h>
#include <soc/usb_serial_jtag_reg.h>
#include "L2ProBoard.h"

using namespace l2;

static sdmmc_card_t disk;
static std::atomic<bool> ejected{false};
static USBMSC* msc = nullptr;                           // made only when it is wanted: from then on the port is described as a disk

const char* UITask::usbDisk() {
  if (_usb) return nullptr;
  if (!_card.in()) return "Няма карта";
  if (_net.busy()) return "Wi-Fi е зает, опитай след минута";
  if (_job >= 0 || _restart_at || updating()) return "Не стана";
  saveAll();
  if (!_card.lend(disk)) return "Картата не се чете";
  Serial.flush(); Serial.setTxTimeoutMs(0);
  CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_USB_PAD_ENABLE);      // off the cable for a moment, so that the computer looks again
  _usb = 1; _usb_from = millis();
  return nullptr;
}
void UITask::loopUsb(uint32_t ms) {
  if (_usb == 1 && (int32_t)(ms - _usb_from) > 400) {
    msc = new USBMSC();
    msc->vendorID("L2 Pro"); msc->productID("microSD"); msc->productRevision("1");
    msc->onRead([](uint32_t at, uint32_t ofs, void* to, uint32_t n) -> int32_t { return ofs || n % 512 || sdmmc_read_sectors(&disk, to, at, n / 512) != ESP_OK ? -1 : (int32_t)n; });
    msc->onWrite([](uint32_t at, uint32_t ofs, uint8_t* from, uint32_t n) -> int32_t { return ofs || n % 512 || sdmmc_write_sectors(&disk, from, at, n / 512) != ESP_OK ? -1 : (int32_t)n; });
    msc->onStartStop([](uint8_t, bool start, bool eject) -> bool { if (eject && !start) ejected = true; return true; });
    msc->begin(disk.csd.capacity, 512); msc->mediaPresent(true);
    USB.PID(0x4002); USB.usbClass(0); USB.usbSubClass(0); USB.usbProtocol(0); USB.productName("L2 Pro microSD"); USB.manufacturerName("L2 Pro");
    _usb = USB.begin() ? 2 : 4;
  }
  if (_usb == 2 && USB) _usb = 3;
  if ((_usb == 2 || _usb == 3) && ejected) { _usb = 4; restartSoon(); }
}
void UITask::usbEnd() { if (_usb) { if (msc) msc->mediaPresent(false); _usb = 4; restartSoon(); } }
// a computer on the USB counts frames; asleep we would drop off it
bool UITask::usbHost(uint32_t ms) {
  if (_usb) return tud_ready();                         // as a disk the other USB part has the cable, and this one counts nothing
  uint32_t n = REG_GET_FIELD(USB_SERIAL_JTAG_FRAM_NUM_REG, USB_SERIAL_JTAG_SOF_FRAME_INDEX);
  if (n != _usb_frame) { _usb_frame = n; _usb_at = ms | 1; }
  return _usb_at && ms - _usb_at < 1000;
}
