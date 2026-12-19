/*
 * The MIT License (MIT)
 *
 * Seeed SenseCAP MeshTracker X1 for MeshCore's OTAFIX bootloader (bootloader/build.sh copies this
 * folder into OTAFIX src/boards/). Pins from variants/meshtracker_x1/variant.h; the button scheme and
 * the USB ids as Seeed's factory bootloader (UF2 Bootloader 0.10.0-18, VID/PID 2886:0057) and the
 * Meshtastic bootloader's mesh_tracker_x1 board.
 */

#ifndef _MESHTRACKER_X1_H
#define _MESHTRACKER_X1_H

#define _PINNUM(port, pin)    ((port)*32 + (pin))

/*------------------------------------------------------------------*/
/* LED: one active-high RGB LED (R P0.03, G P0.24, B P0.28); the bootloader blinks the green one
 *------------------------------------------------------------------*/
#define LEDS_NUMBER           1
#define LED_PRIMARY_PIN       _PINNUM(0, 24)
#define LED_STATE_ON          1

#define NEOPIXELS_NUMBER      0

/*------------------------------------------------------------------*/
/* BUTTON: the only button, P0.06, active high (pull-down). P0.18 is the chip's RESET pin, which has
 * no button on the X1: no double reset, so a hold of the button at start enters DFU (main.c,
 * BUTTON_DFU_HOLD). BUTTON_2 only satisfies boards.h; nothing reads it with BUTTON_DFU_HOLD.
 *------------------------------------------------------------------*/
#define BUTTONS_NUMBER        2
#define BUTTON_1              _PINNUM(0, 6)
#define BUTTON_2              BUTTON_1
#define BUTTON_PULL           NRF_GPIO_PIN_PULLDOWN

#define BUTTON_DFU_HOLD       BUTTON_1
#define BUTTON_DFU_HOLD_MS    3000
#define BUTTON_DFU_HOLD_LEDS  { _PINNUM(0, 3), _PINNUM(0, 28) }   // red + blue: with the green one white once the hold counts

//--------------------------------------------------------------------+
// BLE OTA
//--------------------------------------------------------------------+
#define BLEDIS_MANUFACTURER   "Seeed Studio"
#define BLEDIS_MODEL          "MeshTracker-X1"

//--------------------------------------------------------------------+
// USB
//--------------------------------------------------------------------+
#define USB_DESC_VID           0x2886
#define USB_DESC_UF2_PID       0x0057
#define USB_DESC_CDC_ONLY_PID  0x0057

//------------- UF2 -------------//
#define UF2_PRODUCT_NAME   "Seeed MeshTracker-X1"
#define UF2_VOLUME_LABEL   "X1"
#define UF2_BOARD_ID       "nRF52840-MeshTracker-X1-v1"
#define UF2_INDEX_URL      "https://wiki.seeedstudio.com/meshtracker_x1_node"

/*------------------------------------------------------------------*/
/* QSPI flash GD25Q64C (8 MB, the layout uses the last 2 MB; the companion's file system the first 7 MB):
 * DFU backup / rollback (src/ota_stage.c).
 * Its supply is switched by P0.15 (high = on, PIN_FLASH_EN in the variant).
 *------------------------------------------------------------------*/
#define OTA_STAGE_QSPI_SCK    _PINNUM(0, 19)
#define OTA_STAGE_QSPI_CSN    _PINNUM(0, 20)
#define OTA_STAGE_QSPI_IO0    _PINNUM(0, 21)
#define OTA_STAGE_QSPI_IO1    _PINNUM(0, 22)
#define OTA_STAGE_QSPI_IO2    _PINNUM(0, 23)
#define OTA_STAGE_QSPI_IO3    _PINNUM(1, 0)
#define OTA_STAGE_QSPI_PWR_1  _PINNUM(0, 15)
#define OTA_STAGE_QSPI_BASE   0x600000u   // the 2 MB layout in the last 2 MB (as -D in variants/meshtracker_x1)

#endif // _MESHTRACKER_X1_H
