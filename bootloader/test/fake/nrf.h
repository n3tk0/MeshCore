// Host test: the registers ota_stage.c uses, with the flash behind them (see test_ota_stage.c)
#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef struct { volatile uint32_t READY, CONFIG, ERASEPAGE; } fake_nvmc_t;
typedef struct { volatile uint32_t RUNSTATUS, RREN, RR[8]; } fake_wdt_t;
typedef struct { volatile uint32_t SCK, CSN, IO0, IO1, IO2, IO3; } fake_qspi_psel_t;
typedef struct { volatile uint32_t SRC, DST, CNT; } fake_qspi_read_t;
typedef struct { volatile uint32_t PTR, LEN; } fake_qspi_erase_t;
typedef struct {
  fake_qspi_psel_t PSEL;
  fake_qspi_read_t READ, WRITE;
  fake_qspi_erase_t ERASE;
  volatile uint32_t INTENCLR, IFCONFIG0, IFCONFIG1, ENABLE, EVENTS_READY, TASKS_ACTIVATE, TASKS_DEACTIVATE,
                    CINSTRCONF, CINSTRDAT0, TASKS_READSTART, TASKS_WRITESTART, TASKS_ERASESTART;
} fake_qspi_t;

fake_nvmc_t* fake_nvmc(void);
fake_qspi_t* fake_qspi(void);
extern fake_wdt_t fake_wdt;

typedef struct { volatile uint32_t RESETREAS, GPREGRET, GPREGRET2; } fake_power_t;
extern fake_power_t fake_power;
#define NRF_POWER (&fake_power)
#define POWER_RESETREAS_RESETPIN_Msk 0x1UL
#define POWER_RESETREAS_DOG_Msk      0x2UL
#define POWER_RESETREAS_SREQ_Msk     0x4UL
#define POWER_RESETREAS_LOCKUP_Msk   0x8UL
#define POWER_RESETREAS_OFF_Msk      0x10000UL

#define NRF_NVMC  (fake_nvmc())
#define NRF_QSPI  (fake_qspi())
#define NRF_WDT   (&fake_wdt)

#define NVMC_CONFIG_WEN_Ren 0
#define NVMC_CONFIG_WEN_Wen 1
#define NVMC_CONFIG_WEN_Een 2
#define WDT_RR_RR_Reload 0x6E524635UL
#define QSPI_CINSTRCONF_LENGTH_Pos 8
#define QSPI_CINSTRCONF_LIO2_Msk (1UL << 12)
#define QSPI_CINSTRCONF_LIO3_Msk (1UL << 13)
#define QSPI_IFCONFIG1_SCKDELAY_Pos 0
#define QSPI_IFCONFIG1_SCKFREQ_Pos 28
#define NRFX_DELAY_US(us) ((void)(us))

// the GPIO calls qspi_wake() makes (test_ota_stage.c decodes them)
void nrf_gpio_cfg_output(uint32_t pin);
void nrf_gpio_pin_set(uint32_t pin);
void nrf_gpio_pin_clear(uint32_t pin);
void nrf_gpio_pin_write(uint32_t pin, uint32_t value);
