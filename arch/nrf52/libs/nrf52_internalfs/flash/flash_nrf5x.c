/*
 * The MIT License (MIT)
 *
 * Copyright (c) 2019 Ha Thach for Adafruit Industries
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include "flash_nrf5x.h"
#include "flash_cache.h"
#include "nrf_sdm.h"
#include "nrf_soc.h"
#include "delay.h"
#include "rtos.h"

#ifdef NRF52840_XXAA
  #define BOOTLOADER_ADDR        0xF4000
#else
  #define BOOTLOADER_ADDR        0x74000
#endif

// How many retry attempts when performing flash operations
#define MAX_RETRY 20

// defined in linker script
extern uint32_t __flash_arduino_start[];
//extern uint32_t __flash_arduino_end[];

//--------------------------------------------------------------------+
// MACRO TYPEDEF CONSTANT ENUM DECLARATION
//--------------------------------------------------------------------+
static SemaphoreHandle_t _sem = NULL;
static uint32_t _flash_op_result = NRF_EVT_FLASH_OPERATION_SUCCESS;

// Flash Abstraction Layer
static bool fal_erase (uint32_t addr);
static uint32_t fal_program (uint32_t dst, void const * src, uint32_t len);
static uint32_t fal_read (void* dst, uint32_t src, uint32_t len);
static bool fal_verify (uint32_t addr, void const * buf, uint32_t len);

static uint8_t _cache_buffer[FLASH_CACHE_SIZE] __attribute__((aligned(4)));

static flash_cache_t _cache =
{
  .erase      = fal_erase,
  .program    = fal_program,
  .read       = fal_read,
  .verify     = fal_verify,

  .cache_addr = FLASH_CACHE_INVALID_ADDR,
  .cache_buf  = _cache_buffer
};

void flash_nrf5x_event_cb (uint32_t event) {
  if ( _sem ) {
    // Record the result, for consumption by fal_erase or fal_program
    // Used to reattempt failed operations
    _flash_op_result = event;

    // Signal to fal_erase or fal_program that our async flash op is now complete
    xSemaphoreGive(_sem);
  }
}

// When soft device is enabled, flash ops are async
// Eventual success is reported via callback, which we await
static uint32_t wait_for_async_flash_op_completion(void) {
  uint8_t sd_en = 0;
  (void) sd_softdevice_is_enabled(&sd_en);

  if (sd_en) {
    xSemaphoreTake(_sem, portMAX_DELAY);
    return (_flash_op_result == NRF_EVT_FLASH_OPERATION_SUCCESS) ? NRF_SUCCESS : NRF_ERROR_TIMEOUT;
  } else {
    return NRF_SUCCESS;
  }
}

//--------------------------------------------------------------------+
// Application API
//--------------------------------------------------------------------+
// MeshCore: one page cache for all: littlefs calls these under its own lock (loop task, and the Bluetooth task when
// it writes a bond), but the firmware also writes and flushes directly (settings check, LoRa OTA, rescue slot). Two
// tasks in the cache at once could put one page's data over another. Always taken after littlefs' lock, never before.
static SemaphoreHandle_t _cache_mutex = NULL;
static StaticSemaphore_t _cache_mutex_mem;

static void cache_lock (void)
{
  if ( _cache_mutex == NULL )   // the first call is the mount at start, before there is another task that writes
  {
    _cache_mutex = xSemaphoreCreateMutexStatic(&_cache_mutex_mem);
  }
  xSemaphoreTake(_cache_mutex, portMAX_DELAY);
}

static void cache_unlock (void)
{
  xSemaphoreGive(_cache_mutex);
}

bool flash_nrf5x_flush (void)
{
  cache_lock();
  bool ok = flash_cache_flush(&_cache);
  cache_unlock();
  return ok;
}

int flash_nrf5x_write (uint32_t dst, void const * src, uint32_t len)
{
  // Softdevice region
  VERIFY(dst >= ((uint32_t) __flash_arduino_start), -1);

  // Bootloader region
  VERIFY(dst < BOOTLOADER_ADDR, -1);

  cache_lock();
  int n = flash_cache_write(&_cache, dst, src, len);
  cache_unlock();
  return n;
}

int flash_nrf5x_read (void* dst, uint32_t src, uint32_t len)
{
  cache_lock();
  int n = flash_cache_read(&_cache, dst, src, len);
  cache_unlock();
  return n;
}

bool flash_nrf5x_erase(uint32_t addr)
{
  cache_lock();
  // MeshCore: a cached copy of this page would be written back over the erase (or, stuck after a failed
  // write, keep every other write out): it goes with the page
  if ( _cache.cache_addr == (addr & ~(FLASH_CACHE_SIZE - 1)) ) _cache.cache_addr = FLASH_CACHE_INVALID_ADDR;
  bool ok = fal_erase(addr);
  cache_unlock();
  return ok;
}

// MeshCore: drop a cached page in [from, to) without writing it (its data is being thrown away, e.g. a format):
// a page there that keeps failing to write would otherwise stop the format before it starts
void flash_nrf5x_discard(uint32_t from, uint32_t to)
{
  cache_lock();
  if ( _cache.cache_addr != FLASH_CACHE_INVALID_ADDR && _cache.cache_addr >= from && _cache.cache_addr < to )
  {
    _cache.cache_addr = FLASH_CACHE_INVALID_ADDR;
  }
  cache_unlock();
}

//--------------------------------------------------------------------+
// HAL for caching
//--------------------------------------------------------------------+
static bool fal_erase (uint32_t addr)
{
  // Init semaphore for first call
  if ( _sem == NULL ) {
    _sem = xSemaphoreCreateBinary();
    VERIFY(_sem);
  }

  // Erase the page: Multiple attempts if needed
  for (uint8_t attempt = 0; attempt < MAX_RETRY; ++attempt) {
    // MeshCore: a flash write outside this file (OtaTrial/OTA marks call sd_flash_write directly) also ends in
    // flash_nrf5x_event_cb, which leaves a token here: taken now, it would end the wait below at once
    if ( _sem ) xSemaphoreTake(_sem, 0);
    if (NRF_SUCCESS == sd_flash_page_erase(addr / FLASH_NRF52_PAGE_SIZE)) {
      if (NRF_SUCCESS == wait_for_async_flash_op_completion()) {
        return true;
      }
    }
    delay(1);
  }
  return false;
}

// helper for fal_program()
static bool fal_sub_program(uint32_t dst, void const * src, uint32_t len) {
  for (uint8_t attempt = 0; attempt < MAX_RETRY; ++attempt) {
    // MeshCore: a flash write outside this file (OtaTrial/OTA marks call sd_flash_write directly) also ends in
    // flash_nrf5x_event_cb, which leaves a token here: taken now, it would end the wait below at once
    if ( _sem ) xSemaphoreTake(_sem, 0);
    if (NRF_SUCCESS == sd_flash_write((uint32_t*) dst, (uint32_t const *) src, len/4)) {
      if (NRF_SUCCESS == wait_for_async_flash_op_completion()) {
        return true;
      }
    }
    delay(1);
  }
  return false;
}

static uint32_t fal_program (uint32_t dst, void const * src, uint32_t len) {
#if NRF52832_XXAA
  VERIFY(fal_sub_program(dst, src, len), 0);
#else
  // Somehow S140 v6.1.1 assert an error when writing a whole page
  // https://devzone.nordicsemi.com/f/nordic-q-a/40088/sd_flash_write-cause-nrf_fault_id_sd_assert
  // Workaround: write half page at a time.
  VERIFY(fal_sub_program(dst, src, len/2), 0); // 1st half

  dst += len/2;
  src += len/2;
  VERIFY(fal_sub_program(dst, src, len/2), 0); // 2nd half
#endif

  return len;
}

static uint32_t fal_read (void* dst, uint32_t src, uint32_t len)
{
  memcpy(dst, (void*) src, len);
  return len;
}

static bool fal_verify (uint32_t addr, void const * buf, uint32_t len)
{
  return 0 == memcmp((void*) addr, buf, len);
}
