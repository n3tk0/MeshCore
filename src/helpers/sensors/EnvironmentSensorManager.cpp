#include "EnvironmentSensorManager.h"
#if SOLAR_BOARD_AUTO
#include <helpers/SmartMppt.h>
#endif
#include <math.h>

#include <Wire.h>
#include <helpers/I2CHealth.h>

#if ENV_PIN_SDA && ENV_PIN_SCL
#define TELEM_WIRE &Wire1  // Use Wire1 as the I2C bus for Environment Sensors
#else
#define TELEM_WIRE &Wire  // Use default I2C bus for Environment Sensors
#endif

// ============================================================
// Sensor library includes and static driver instances
// ============================================================

#if ENV_INCLUDE_BME680_BSEC
#ifndef TELEM_BME680_ADDRESS
#define TELEM_BME680_ADDRESS 0x76
#endif
#define TELEM_BME680_SEALEVELPRESSURE_HPA (1013.25)
#include <bsec.h>
#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>
static const uint8_t bsec_config_iaq[] = {
#include "config/generic_33v_3s_28d/bsec_iaq.txt" // 3.3v, LP, 28 day background calibration window
};
static Bsec     bsec_iaq;
static float    bsec_temperature     = 0;
static float    bsec_humidity        = 0;
static float    bsec_pressure_hpa    = 0;
static float    bsec_iaq_val         = 0;
static uint8_t  bsec_accuracy        = 0;
static bool     bsec_active          = false;
static bool     bsec_data_ready      = false;
static bool     bsec_first_save_done = false;
static uint32_t bsec_last_save_ms    = 0;
#define BSEC_STATE_FILE "/bsec_state.bin"
#define BSEC_SAVE_INTERVAL_MS (8UL * 60 * 60 * 1000) // 8 hour state-save interval
#endif

#if ENV_INCLUDE_BME680
#ifndef TELEM_BME680_ADDRESS
#define TELEM_BME680_ADDRESS 0x76
#endif
#define TELEM_BME680_SEALEVELPRESSURE_HPA (1013.25)
#include <Adafruit_BME680.h>
static Adafruit_BME680 BME680(TELEM_WIRE);
#endif

#if ENV_INCLUDE_BMP085
#define TELEM_BMP085_SEALEVELPRESSURE_HPA (1013.25)
#include <Adafruit_BMP085.h>
static Adafruit_BMP085 BMP085;
#endif

#if ENV_INCLUDE_AHTX0
#ifndef TELEM_AHTX_ADDRESS
#define TELEM_AHTX_ADDRESS      0x38      // AHT10, AHT20 temperature and humidity sensor I2C address
#endif
#include <Adafruit_AHTX0.h>
static Adafruit_AHTX0 AHTX0;
#endif

#if ENV_INCLUDE_BME280
#ifndef TELEM_BME280_ADDRESS
#define TELEM_BME280_ADDRESS    0x76      // BME280 environmental sensor I2C address
#endif
#define TELEM_BME280_SEALEVELPRESSURE_HPA (1013.25)    // Atmospheric pressure at sea level
#include <Adafruit_BME280.h>
static Adafruit_BME280 BME280;
#endif

#if ENV_INCLUDE_BMP280
#ifndef TELEM_BMP280_ADDRESS
#define TELEM_BMP280_ADDRESS    0x76      // BMP280 environmental sensor I2C address
#endif
#define TELEM_BMP280_SEALEVELPRESSURE_HPA (1013.25)    // Atmospheric pressure at sea level
#include <Adafruit_BMP280.h>
static Adafruit_BMP280 BMP280(TELEM_WIRE);
#endif

#if ENV_INCLUDE_SHTC3
#include <Adafruit_SHTC3.h>
static Adafruit_SHTC3 SHTC3;
#endif

#if ENV_INCLUDE_SHT4X
#ifndef TELEM_SHT4X_ADDRESS
#define TELEM_SHT4X_ADDRESS 0x44
#endif
#include <SensirionI2cSht4x.h>
static SensirionI2cSht4x SHT4X;
#endif

#if ENV_INCLUDE_LPS22HB
#include <Arduino_LPS22HB.h>
LPS22HBClass LPS22HB(*TELEM_WIRE);
#endif

#if ENV_INCLUDE_INA3221
#ifndef TELEM_INA3221_ADDRESS
#define TELEM_INA3221_ADDRESS     0x42    // INA3221 3 channel current sensor I2C address
#endif
#ifndef TELEM_INA3221_SHUNT_VALUE
#define TELEM_INA3221_SHUNT_VALUE 0.100 // most variants will have a 0.1 ohm shunts
#endif
#ifndef TELEM_INA3221_NUM_CHANNELS
#define TELEM_INA3221_NUM_CHANNELS 3
#endif
#include <Adafruit_INA3221.h>
static Adafruit_INA3221 INA3221;
#endif

// which sensors were found (set in begin())
static bool s_ina219_found = false;   // its bus is taken as the battery
static bool s_ina226_found = false;   // primary INA226 (0x44): its bus is the battery, with INA226_BATTERY
static bool s_bq_found = false;       // a BQ25798 charger: it measures the battery (before an INA219)
static bool s_ina226_2_found = false; // the panel INA226 (0x45)
// SOLAR_BOARD_AUTO: the board the scan found and the one that runs (solarBoardLock()). Without it the
// build flags decide, as before: the PWM may run and INA226_BATTERY holds from the start.
static uint8_t s_board_detected = SOLAR_BOARD_NONE;
static uint8_t s_board_active = SOLAR_BOARD_NONE;
static bool    s_mppt_ok = !SOLAR_BOARD_AUTO;                 // the PWM on SOLAR_MPPT_PWM_PIN may be driven
static bool    s_ina226_bat = INA226_BATTERY && !SOLAR_BOARD_AUTO;   // the primary INA226 is the battery
static bool    s_board_known = false;                         // begin() has looked (SOLAR_BOARD_AUTO)
#if ENV_INCLUDE_BQ25798
static bool    s_bq_attached = false;   // found later than the boot (the kept board's charger): its settings are due
#endif

const char* solarBoardName(uint8_t b) {
  static const char* names[] = { "none", "bq25798", "cn3791", "mspm0" };
  return b < 4 ? names[b] : "?";
}

#if ENV_INCLUDE_INA219 || (ENV_INCLUDE_INA226 && INA226_BATTERY)
#define ENV_INA_GAUGE 1
static BatteryGauge ina_gauge;   // in the battery line: its current is counted every 10 s
#else
#define ENV_INA_GAUGE 0
#endif

#if ENV_INCLUDE_INA219
#ifndef TELEM_INA219_ADDRESS
#define TELEM_INA219_ADDRESS    0x40      // INA219 single channel current sensor I2C address
#endif
#include <Adafruit_INA219.h>
static Adafruit_INA219 INA219(TELEM_INA219_ADDRESS);
#endif

#if ENV_INCLUDE_BQ25798
#include <helpers/sensors/BQ25798.h>
// the charger on its I2C bus; ~CE on a pin when the board has one (xiao-solar-lite: D0)
class WireBQ25798Bus : public BQ25798Bus {
public:
  TwoWire* wire = NULL;
  bool readRegs(uint8_t reg, uint8_t* buf, uint8_t n) override {
    if (wire == NULL) return false;
    wire->beginTransmission(BQ25798_ADDR);
    wire->write(reg);
    if (wire->endTransmission(false) != 0) return false;
    if (wire->requestFrom((uint8_t)BQ25798_ADDR, (uint8_t)n) != n) return false;
    for (uint8_t i = 0; i < n; i++) buf[i] = wire->read();
    return true;
  }
  bool writeRegs(uint8_t reg, const uint8_t* buf, uint8_t n) override {
    if (wire == NULL) return false;
    wire->beginTransmission(BQ25798_ADDR);
    wire->write(reg);
    for (uint8_t i = 0; i < n; i++) wire->write(buf[i]);
    return wire->endTransmission() == 0;
  }
  void setChargeEnable(bool on) override {
  #ifdef BQ25798_PIN_CE
    pinMode(BQ25798_PIN_CE, OUTPUT);
    digitalWrite(BQ25798_PIN_CE, on ? LOW : HIGH);   // ~CE: low = charge
  #else
    (void)on;
  #endif
  }
  int8_t readCeJumper() override {
  #ifdef BQ25798_PIN_CE
    pinMode(BQ25798_PIN_CE, INPUT);   // no pull: JP2 pulls it through 100k
    delayMicroseconds(100);
    return digitalRead(BQ25798_PIN_CE) == HIGH ? 1 : 0;
  #else
    return -1;
  #endif
  }
};
static WireBQ25798Bus bq_bus;
static BQ25798 bq_charger(bq_bus);
#if GAUGE_ESTIMATE
static BatteryTest bq_test;    // `battery test`
#endif
static BatteryGauge bq_gauge;   // fed from the charger's ADC every 10 s
#endif

#if ENV_INCLUDE_INA260
#ifndef TELEM_INA260_ADDRESS
#define TELEM_INA260_ADDRESS    0x41      // INA260 single channel current sensor I2C address
#endif
#include <Adafruit_INA260.h>
static Adafruit_INA260 INA260;
#endif

#if ENV_INCLUDE_INA226
#ifndef TELEM_INA226_ADDRESS
#define TELEM_INA226_ADDRESS     0x44
#endif
#ifndef TELEM_INA226_2_ADDRESS
#define TELEM_INA226_2_ADDRESS   0x45
#endif
#ifndef TELEM_INA226_SHUNT_VALUE
#define TELEM_INA226_SHUNT_VALUE 0.100
#endif
#ifndef TELEM_INA226_MAX_AMP
#define TELEM_INA226_MAX_AMP     0.8
#endif
#include <INA226.h>
static INA226 INA226_1(TELEM_INA226_ADDRESS, TELEM_WIRE);
static INA226 INA226_2(TELEM_INA226_2_ADDRESS, TELEM_WIRE);

// One reading of an INA226: voltages in V, current in A, power in W (from one conversion).
struct Ina226Sample { float vbus, vshunt, amps, watts; };
static uint8_t ina226_timeouts = 0;   // bit n: INA226 n gave no conversion-ready; noteRead() counts it as a failed read
static bool    ina226_waited = false; // a conversion was waited for since the loop began (see mpptLoop)
#if INA226_BATTERY
static uint16_t ina226_last_mv = 0;   // the battery INA226's last good value (0: never)
#endif
#if INA226_LOW_POWER
// Triggered mode, 16 averages of 1.1 ms (bus + shunt): 35 ms a reading, ~2 uA in between (continuous: ~330 uA)
#define INA226_CONV_MS       36      // the wait before the first look
#define INA226_CONV_TIMEOUT  80      // ms from the trigger: after this the chip is taken as not answering
#define INA226_CACHE_MS      200     // a reading this young is used again (two values from one call)
static Ina226Sample ina226_cache[2];
static uint32_t     ina226_cache_ms[2];
static bool         ina226_cache_ok[2] = {false, false};
#endif

// Reads dev (idx 0: battery 0x44, 1: panel 0x45). In low power mode it triggers a conversion and waits for it
// (a timeout sets the bit in ina226_timeouts and fails). False: the read failed (I2C error or timeout).
static bool ina226Read(INA226& dev, uint8_t idx, Ina226Sample& s) {
  uint32_t errors = i2cErrorCount(*TELEM_WIRE);
  #if INA226_LOW_POWER
  if (ina226_cache_ok[idx] && (uint32_t)(millis() - ina226_cache_ms[idx]) < INA226_CACHE_MS) {
    s = ina226_cache[idx];
    return true;
  }
  ina226_cache_ok[idx] = false;
  dev.setModeShuntBusTrigger();   // writing the mode starts one conversion
  ina226_waited = true;
  uint32_t t0 = millis();
  delay(INA226_CONV_MS);
  while (!dev.isConversionReady()) {
    if (i2cErrorCount(*TELEM_WIRE) != errors || (uint32_t)(millis() - t0) >= INA226_CONV_TIMEOUT) {
      ina226_timeouts |= (uint8_t)(1 << idx);
      return false;
    }
    delay(2);
  }
  #endif
  s.vbus = dev.getBusVoltage();
  s.vshunt = dev.getShuntVoltage();
  s.amps = dev.getCurrent();
  s.watts = dev.getPower();
  bool ok = i2cErrorCount(*TELEM_WIRE) == errors;
  #if INA226_LOW_POWER
  if (ok) {
    ina226_cache[idx] = s;
    ina226_cache_ms[idx] = millis();
    ina226_cache_ok[idx] = true;
  }
  #endif
  return ok;
}
#endif

#if ENV_INCLUDE_INA226 && defined(SOLAR_MPPT_PWM_PIN)
#include <helpers/sensors/SolarMppt.h>
static SolarMppt solar_mppt;
static void mpptApplyPin();
static void mpptDisownPin();
static void mpptReleasePin();
#elif defined(SOLAR_MPPT_PWM_PIN)
#error "SOLAR_MPPT_PWM_PIN needs ENV_INCLUDE_INA226 (the panel is measured by the INA226 on 0x45)"
#endif

// The battery: INA219 (not on the solar input), else the primary INA226 with INA226_BATTERY.
#if ENV_INA_GAUGE
enum { BS_NONE = 0, BS_INA219, BS_INA226 };
static uint8_t batterySource() {
  #if ENV_INCLUDE_INA219
  if (s_ina219_found
  #if ENV_INCLUDE_BQ25798
      && !bq_charger.inaSun()   // `charger ina sun`: the INA219 is on the solar input, not the battery
  #endif
     ) return BS_INA219;
  #endif
  #if ENV_INCLUDE_INA226 && INA226_BATTERY
  if (s_ina226_found && s_ina226_bat) return BS_INA226;
  #endif
  return BS_NONE;
}
// true when ina_gauge is fed by this source (a BQ25798 has its own gauge)
static bool gaugeFedBy(uint8_t src) {
  return !s_bq_found && batterySource() == src;
}
#endif

// a read that timed out (no I2C error, but no result): true once, for noteRead()
static bool takeReadTimeout(void (*query)(uint8_t, uint8_t, CayenneLPP&));

#if ENV_INCLUDE_MLX90614
#ifndef TELEM_MLX90614_ADDRESS
#define TELEM_MLX90614_ADDRESS 0x5A      // MLX90614 IR temperature sensor I2C address
#endif
#include <Adafruit_MLX90614.h>
static Adafruit_MLX90614 MLX90614;
#endif

#if ENV_INCLUDE_VL53L0X
#ifndef TELEM_VL53L0X_ADDRESS
#define TELEM_VL53L0X_ADDRESS 0x29      // VL53L0X time-of-flight distance sensor I2C address
#endif
#include <Adafruit_VL53L0X.h>
static Adafruit_VL53L0X VL53L0X;
#endif

#if ENV_INCLUDE_RAK12035
#ifndef TELEM_RAK12035_ADDRESS
#define TELEM_RAK12035_ADDRESS 0x20      // RAK12035 Soil Moisture sensor I2C address
#endif
#include "RAK12035_SoilMoisture.h"
static RAK12035_SoilMoisture RAK12035;
#endif

// ============================================================
// I2C bus scanner
// Probes every valid address and records which ones ACK.
// This runs before any sensor library is touched, so a missing
// device is never initialized by a library. On nRF52 the probes
// have a timeout (I2CHealth.h): an address that times out is listed
// as off, and on a stuck bus the scan ends there. Boards without
// sensors can skip the scan with -D DISABLE_ENV_SENSORS.
// ============================================================

static void scanI2CBus(TwoWire* wire, bool found[128]) {
  for (uint8_t addr = 0x08; addr < 0x78; addr++) {
    I2CProbeResult r = i2cProbe(*wire, addr);
    found[addr] = r == I2C_PROBE_ACK;
    if (i2cBusStuck(*wire)) { i2cSetBusStuck(*wire); break; }
    if (r == I2C_PROBE_TIMEOUT) i2cListDevice(addr, NULL, I2C_DEV_OFF_BOOT_TIMEOUT);
  }
}

// ============================================================
// Per-sensor init and query functions
//
// init(wire, address) — called only when the address was seen
//   on the bus. Returns 0 on failure, or the number of
//   telemetry channels the sensor will consume (1 for all
//   single-output sensors; INA3221 returns one per enabled
//   hardware channel; MLX90614 and RAK12035+calibration
//   return 2).
//
// query(channel, sub_channel, lpp) — called once per active
//   sensor entry during querySensors(). sub_channel is always
//   0 for single-output sensors.
// ============================================================

#if ENV_INCLUDE_AHTX0
static uint8_t init_ahtx0(TwoWire* wire, uint8_t addr) {
  return AHTX0.begin(wire, 0, addr) ? 1 : 0;
}
static void query_ahtx0(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  sensors_event_t humidity, temp;
  AHTX0.getEvent(&humidity, &temp);
  lpp.addTemperature(ch, temp.temperature);
  lpp.addRelativeHumidity(ch, humidity.relative_humidity);
}
#endif

#if ENV_INCLUDE_BME680
static uint8_t init_bme680(TwoWire*, uint8_t addr) {
  // Wire was set in the static constructor; begin() takes address only.
  return BME680.begin(addr) ? 1 : 0;
}
static void query_bme680(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  if (BME680.performReading()) {
    lpp.addTemperature(ch, BME680.temperature);
    lpp.addRelativeHumidity(ch, BME680.humidity);
    const float pressure_hpa = BME680.pressure / 100.0f;
    lpp.addBarometricPressure(ch, pressure_hpa);
    lpp.addAltitude(ch, 44330.0f * (1.0f - powf(pressure_hpa / (float)TELEM_BME680_SEALEVELPRESSURE_HPA, 0.1903f)));
    lpp.addGenericSensor(ch, BME680.gas_resistance);
  }
}
#endif

#if ENV_INCLUDE_BME280
static uint8_t init_bme280(TwoWire* wire, uint8_t addr) {
  if (!BME280.begin(addr, wire)) return 0;
  BME280.setSampling(Adafruit_BME280::MODE_FORCED,
                     Adafruit_BME280::SAMPLING_X1,
                     Adafruit_BME280::SAMPLING_X1,
                     Adafruit_BME280::SAMPLING_X1,
                     Adafruit_BME280::FILTER_OFF,
                     Adafruit_BME280::STANDBY_MS_1000);
  return 1;
}
static void query_bme280(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  if (BME280.takeForcedMeasurement()) {
    lpp.addTemperature(ch, BME280.readTemperature());
    lpp.addRelativeHumidity(ch, BME280.readHumidity());
    lpp.addBarometricPressure(ch, BME280.readPressure() / 100);
    lpp.addAltitude(ch, BME280.readAltitude(TELEM_BME280_SEALEVELPRESSURE_HPA));
  }
}
#endif

#if ENV_INCLUDE_BMP280
static uint8_t init_bmp280(TwoWire*, uint8_t addr) {
  // BMP280 static instance was constructed with TELEM_WIRE; begin() uses it.
  return BMP280.begin(addr) ? 1 : 0;
}
static void query_bmp280(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  lpp.addTemperature(ch, BMP280.readTemperature());
  lpp.addBarometricPressure(ch, BMP280.readPressure() / 100);
  lpp.addAltitude(ch, BMP280.readAltitude(TELEM_BMP280_SEALEVELPRESSURE_HPA));
}
#endif

#if ENV_INCLUDE_SHTC3
static uint8_t init_shtc3(TwoWire* wire, uint8_t) {
  // Adafruit_SHTC3::begin() does not accept an address (fixed at 0x70).
  return SHTC3.begin(wire) ? 1 : 0;
}
static void query_shtc3(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  sensors_event_t humidity, temp;
  SHTC3.getEvent(&humidity, &temp);
  lpp.addTemperature(ch, temp.temperature);
  lpp.addRelativeHumidity(ch, humidity.relative_humidity);
}
#endif

#if ENV_INCLUDE_SHT4X
static uint8_t init_sht4x(TwoWire* wire, uint8_t addr) {
  // SensirionI2cSht4x::begin() does not probe the hardware; use serialNumber()
  // as the actual presence check since it performs a real I2C transaction.
  SHT4X.begin(*wire, addr);
  uint32_t serial = 0;
  return (SHT4X.serialNumber(serial) == 0) ? 1 : 0;
}
static void query_sht4x(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  float temperature, humidity;
  if (SHT4X.measureLowestPrecision(temperature, humidity) == 0) {
    lpp.addTemperature(ch, temperature);
    lpp.addRelativeHumidity(ch, humidity);
  }
}
#endif

#if ENV_INCLUDE_LPS22HB
static uint8_t init_lps22hb(TwoWire*, uint8_t) {
  // LPS22HBClass is constructed with the wire reference; begin() uses it.
  return LPS22HB.begin() ? 1 : 0;
}
static void query_lps22hb(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  lpp.addTemperature(ch, LPS22HB.readTemperature());
  lpp.addBarometricPressure(ch, LPS22HB.readPressure() * 10); // convert kPa to hPa
}
#endif

#if ENV_INCLUDE_INA3221
static uint8_t init_ina3221(TwoWire* wire, uint8_t addr) {
  if (!INA3221.begin(addr, wire)) return 0;
  for (int i = 0; i < TELEM_INA3221_NUM_CHANNELS; i++) {
    INA3221.setShuntResistance(i, TELEM_INA3221_SHUNT_VALUE);
  }
  // Each enabled hardware channel becomes its own telemetry channel.
  uint8_t enabled = 0;
  for (int i = 0; i < TELEM_INA3221_NUM_CHANNELS; i++) {
    if (INA3221.isChannelEnabled(i)) enabled++;
  }
  return enabled > 0 ? enabled : 1;
}
static void query_ina3221(uint8_t ch, uint8_t sub_ch, CayenneLPP& lpp) {
  // sub_ch is the index of the nth enabled hardware channel.
  uint8_t seen = 0;
  for (int i = 0; i < TELEM_INA3221_NUM_CHANNELS; i++) {
    if (INA3221.isChannelEnabled(i)) {
      if (seen == sub_ch) {
        float v = INA3221.getBusVoltage(i);
        float c = INA3221.getCurrentAmps(i);
        lpp.addVoltage(ch, v);
        lpp.addCurrent(ch, c);
        lpp.addPower(ch, v * c);
        return;
      }
      seen++;
    }
  }
}
#endif

#if ENV_INCLUDE_INA219
static Adafruit_INA219 INA219_ALT((TELEM_INA219_ADDRESS == 0x40) ? 0x41 : 0x40);
static Adafruit_INA219* active_ina219 = &INA219;

static uint8_t init_ina219(TwoWire* wire, uint8_t addr) {
  active_ina219 = (addr == TELEM_INA219_ADDRESS) ? &INA219 : &INA219_ALT;
  return active_ina219->begin(wire) ? 1 : 0;
}
static void query_ina219(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  float amps = active_ina219->getCurrent_mA() / 1000.0f;
  lpp.addVoltage(ch, active_ina219->getBusVoltage_V());
  lpp.addCurrent(ch, amps < 0 ? -amps : amps);
  lpp.addPower(ch, active_ina219->getPower_mW() / 1000.0f);
  // LPP current has no sign: the direction (charge / discharge in a battery line) as a signed analog value too
  lpp.addAnalogInput(ch, amps);
  if (gaugeFedBy(BS_INA219)) {   // only the sensor that feeds the gauge (not an INA219 on the solar input)
    int pct = ina_gauge.percent();
    if (pct >= 0) lpp.addPercentage(ch, pct);   // the counted charge (see BatteryGauge)
  }
}
#endif

#if ENV_INCLUDE_BQ25798
static uint8_t init_bq25798(TwoWire* wire, uint8_t) {
  bq_bus.wire = wire;
  if (!bq_charger.begin(millis())) return 0;
  if (bq_charger.applied()) bq_charger.apply(bq_charger.settings());   // back after an outage: set up again
  return 2;   // channel 1: battery, channel 2: panel
}
static void query_bq25798(uint8_t ch, uint8_t sub, CayenneLPP& lpp) {
  const BQ25798Reading& r = bq_charger.reading();
  if (!r.valid) return;
  if (sub == 0) {
    float amps = -bq_charger.batteryCurrentMa() / 1000.0f;   // as an INA219 in the battery line: + = out of the battery (an INA219's own reading when there is one)
    lpp.addVoltage(ch, r.vbat_mv / 1000.0f);
    lpp.addCurrent(ch, amps < 0 ? -amps : amps);
    lpp.addAnalogInput(ch, amps);
    int pct = bq_gauge.percent();
    if (pct >= 0) lpp.addPercentage(ch, pct);
    if (r.tcell_dc != BQ_TCELL_NONE) lpp.addTemperature(ch, r.tcell_dc / 10.0f);   // the NTC, with sun
  } else {
    float v = bq_charger.vbusPresent() ? r.vbus_mv / 1000.0f : 0;
    float a = bq_charger.vbusPresent() && r.ibus_ma > 0 ? r.ibus_ma / 1000.0f : 0;
    lpp.addVoltage(ch, v);
    lpp.addCurrent(ch, a);
    lpp.addPower(ch, v * a);
  }
}
#endif

#if ENV_INCLUDE_INA260
static uint8_t init_ina260(TwoWire* wire, uint8_t addr) {
  return INA260.begin(addr, wire) ? 1 : 0;
}
static void query_ina260(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  lpp.addVoltage(ch, INA260.readBusVoltage() / 1000.0f);
  lpp.addCurrent(ch, INA260.readCurrent() / 1000.0f);
  lpp.addPower(ch, INA260.readPower() / 1000.0f);
}
#endif

#if ENV_INCLUDE_INA226
static uint8_t init_ina226_dev(INA226& dev) {
  uint32_t errors = i2cErrorCount(*TELEM_WIRE);   // the library's set*() report no I2C write errors
  if (!dev.begin()) return 0;
  if (dev.getManufacturerID() != 0x5449) return 0;   // TI INA226 (distinguish from e.g. SHT4X at 0x44)
  if (dev.setMaxCurrentShunt(TELEM_INA226_MAX_AMP, TELEM_INA226_SHUNT_VALUE) != INA226_ERR_NONE) return 0;   // else it would measure 0
  #if INA226_LOW_POWER
  if (!dev.setAverage(INA226_16_SAMPLES)) return 0;
  if (!dev.setBusVoltageConversionTime(INA226_1100_us)) return 0;
  if (!dev.setShuntVoltageConversionTime(INA226_1100_us)) return 0;
  dev.setModeShuntBusTrigger();   // one conversion, then it rests until the next trigger (ina226Read)
  #endif
  if (i2cErrorCount(*TELEM_WIRE) != errors) return 0;   // a setting may not have been written
  return 1;
}
static uint8_t init_ina226(TwoWire*, uint8_t) {
  return init_ina226_dev(INA226_1);
}
static uint8_t init_ina226_2(TwoWire*, uint8_t) {
  return init_ina226_dev(INA226_2);
}
static void query_ina226(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  Ina226Sample s;
  if (!ina226Read(INA226_1, 0, s)) return;   // a failed read adds nothing (noteRead() counts it)
  lpp.addVoltage(ch, s.vbus);
  lpp.addCurrent(ch, s.amps < 0 ? -s.amps : s.amps);
  lpp.addPower(ch, s.watts);
  // LPP current has no sign: the direction (charge / discharge in a battery line) as a signed analog value too
  lpp.addAnalogInput(ch, s.amps);
  #if INA226_BATTERY
  if (gaugeFedBy(BS_INA226)) {   // only the sensor that feeds the gauge
    int pct = ina_gauge.percent();
    if (pct >= 0) lpp.addPercentage(ch, pct);   // the counted charge (see BatteryGauge)
  }
  #endif
}
static void query_ina226_2(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  Ina226Sample s;
  if (!ina226Read(INA226_2, 1, s)) return;
  lpp.addVoltage(ch, s.vbus);
  lpp.addCurrent(ch, s.amps < 0 ? -s.amps : s.amps);
  lpp.addPower(ch, s.watts);
}
#endif

#if ENV_INCLUDE_MLX90614
static uint8_t init_mlx90614(TwoWire* wire, uint8_t addr) {
  return MLX90614.begin(addr, wire) ? 2 : 0;  // 2 channels: object temp, ambient temp
}
static void query_mlx90614(uint8_t ch, uint8_t sub_ch, CayenneLPP& lpp) {
  if (sub_ch == 0)
    lpp.addTemperature(ch, MLX90614.readObjectTempC());
  else
    lpp.addTemperature(ch, MLX90614.readAmbientTempC());
}
#endif

#if ENV_INCLUDE_VL53L0X
static uint8_t init_vl53l0x(TwoWire* wire, uint8_t addr) {
  return VL53L0X.begin(addr, false, wire) ? 1 : 0;
}
static void query_vl53l0x(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  VL53L0X_RangingMeasurementData_t measure;
  VL53L0X.rangingTest(&measure, false);
  lpp.addDistance(ch, measure.RangeStatus != 4 ? measure.RangeMilliMeter / 1000.0f : 0.0f);
}
#endif

#if ENV_INCLUDE_BMP085
static uint8_t init_bmp085(TwoWire* wire, uint8_t) {
  return BMP085.begin(0, wire) ? 1 : 0;  // mode 0 = ULTRALOWPOWER
}
static void query_bmp085(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  lpp.addTemperature(ch, BMP085.readTemperature());
  lpp.addBarometricPressure(ch, BMP085.readPressure() / 100);
  lpp.addAltitude(ch, BMP085.readAltitude(TELEM_BMP085_SEALEVELPRESSURE_HPA * 100));
}
#endif

#if ENV_INCLUDE_RAK12035
static uint8_t init_rak12035(TwoWire* wire, uint8_t addr) {
  // RAK12035 requires setup() before begin().
  RAK12035.setup(*wire);
  if (!RAK12035.begin(addr)) return 0;
#ifdef ENABLE_RAK12035_CALIBRATION
  return 2;  // moisture channel + calibration channel
#else
  return 1;
#endif
}
static void query_rak12035(uint8_t ch, uint8_t sub_ch, CayenneLPP& lpp) {
  if (sub_ch == 0) {
    lpp.addTemperature(ch, RAK12035.get_sensor_temperature());
    lpp.addPercentage(ch, RAK12035.get_sensor_moisture());
  } else {
#ifdef ENABLE_RAK12035_CALIBRATION
    float cap = RAK12035.get_sensor_capacitance();
    float wet = RAK12035.get_humidity_full();
    float dry = RAK12035.get_humidity_zero();
    lpp.addFrequency(ch, cap);
    lpp.addTemperature(ch, wet);
    lpp.addPower(ch, dry);
    if (cap > dry) RAK12035.set_humidity_zero(cap);
    if (cap < wet) RAK12035.set_humidity_full(cap);
#endif
  }
}
#endif

#if ENV_INCLUDE_BME680_BSEC
static void bsec_load_state() {
  using namespace Adafruit_LittleFS_Namespace;
  File f = InternalFS.open(BSEC_STATE_FILE, FILE_O_READ);
  if (!f) return;
  uint8_t state[BSEC_MAX_STATE_BLOB_SIZE] = {0};
  int n = f.read(state, BSEC_MAX_STATE_BLOB_SIZE);
  f.close();
  if (n != BSEC_MAX_STATE_BLOB_SIZE) return;   // short/corrupt file: don't feed garbage to BSEC
  bsec_iaq.setState(state);
}

static void bsec_save_state() {
  using namespace Adafruit_LittleFS_Namespace;
  uint8_t state[BSEC_MAX_STATE_BLOB_SIZE] = {0};
  bsec_iaq.getState(state);
  InternalFS.remove(BSEC_STATE_FILE);
  File f = InternalFS.open(BSEC_STATE_FILE, FILE_O_WRITE);
  if (!f) return;
  f.write(state, BSEC_MAX_STATE_BLOB_SIZE);
  f.close();
}

static uint8_t init_bme680_bsec(TwoWire* wire, uint8_t addr) {
  bsec_iaq.begin(addr, *wire);
  if (bsec_iaq.bsecStatus != BSEC_OK) return 0;

  bsec_iaq.setConfig(bsec_config_iaq);
  if (bsec_iaq.bsecStatus != BSEC_OK) return 0;

  bsec_virtual_sensor_t outputs[] = {
    BSEC_OUTPUT_IAQ,
    BSEC_OUTPUT_SENSOR_HEAT_COMPENSATED_TEMPERATURE,
    BSEC_OUTPUT_SENSOR_HEAT_COMPENSATED_HUMIDITY,
    BSEC_OUTPUT_RAW_PRESSURE,
    BSEC_OUTPUT_STABILIZATION_STATUS,
    BSEC_OUTPUT_RUN_IN_STATUS,
  };
  bsec_iaq.updateSubscription(outputs, 6, BSEC_SAMPLE_RATE_LP);
  if (bsec_iaq.bsecStatus != BSEC_OK) return 0;

  bsec_load_state();
  bsec_active = true;
  return 1;
}

static void query_bme680_bsec(uint8_t ch, uint8_t, CayenneLPP& lpp) {
  if (!bsec_data_ready) return;
  lpp.addTemperature(ch, bsec_temperature);
  lpp.addRelativeHumidity(ch, bsec_humidity);
  lpp.addBarometricPressure(ch, bsec_pressure_hpa);
  lpp.addAltitude(ch, 44330.0f * (1.0f - powf(bsec_pressure_hpa / (float)TELEM_BME680_SEALEVELPRESSURE_HPA, 0.1903f)));
  lpp.addGenericSensor(ch, (uint16_t)bsec_iaq_val);
  lpp.addAnalogInput(ch, (float)bsec_accuracy);
}
#endif

// ============================================================
// Sensor descriptor table
//
// Each entry maps an I2C address to a sensor's init and query
// functions. Only entries whose ENV_INCLUDE_* guard is defined
// are compiled in. The sentinel at the end keeps the array
// non-empty regardless of which sensors are enabled.
//
// Bosch BMP/BME SDO selects 0x76 or 0x77; probe both.
//
// Ordering here determines channel assignment at runtime:
// the first detected+initialized sensor gets channel 2, the
// next gets channel 3, and so on.
// ============================================================

struct SensorDef {
  uint8_t     address;
  const char* name;
  uint8_t   (*init)(TwoWire* wire, uint8_t address);
  void      (*query)(uint8_t channel, uint8_t sub_channel, CayenneLPP& telemetry);
};

#define TELEM_BOSCH_ALT_ADDR(addr) ((uint8_t)((addr) == 0x76 ? 0x77 : 0x76))
#define TELEM_INA219_ALT_ADDR(addr) ((uint8_t)((addr) == 0x40 ? 0x41 : 0x40))

static const SensorDef SENSOR_TABLE[] = {
#if ENV_INCLUDE_AHTX0
  { TELEM_AHTX_ADDRESS,    "AHT10/AHT20", init_ahtx0,    query_ahtx0    },
#endif
#if ENV_INCLUDE_BME680
  { TELEM_BME680_ADDRESS,                       "BME680",       init_bme680,      query_bme680      },
  { TELEM_BOSCH_ALT_ADDR(TELEM_BME680_ADDRESS), "BME680",       init_bme680,      query_bme680      },
#endif
#if ENV_INCLUDE_BME680_BSEC
  { TELEM_BME680_ADDRESS,                       "BME680+BSEC",  init_bme680_bsec, query_bme680_bsec },
  { TELEM_BOSCH_ALT_ADDR(TELEM_BME680_ADDRESS), "BME680+BSEC",  init_bme680_bsec, query_bme680_bsec },
#endif
#if ENV_INCLUDE_BME280
  { TELEM_BME280_ADDRESS,                       "BME280",       init_bme280,      query_bme280      },
  { TELEM_BOSCH_ALT_ADDR(TELEM_BME280_ADDRESS), "BME280",       init_bme280,      query_bme280      },
#endif
#if ENV_INCLUDE_BMP280
  { TELEM_BMP280_ADDRESS,                       "BMP280",       init_bmp280,      query_bmp280      },
  { TELEM_BOSCH_ALT_ADDR(TELEM_BMP280_ADDRESS), "BMP280",       init_bmp280,      query_bmp280      },
#endif
#if ENV_INCLUDE_SHTC3
  { 0x70,                  "SHTC3",        init_shtc3,    query_shtc3    },
#endif
#if ENV_INCLUDE_SHT4X
  { TELEM_SHT4X_ADDRESS,   "SHT4X",        init_sht4x,    query_sht4x    },
#endif
#if ENV_INCLUDE_LPS22HB
  { 0x5C,                  "LPS22HB",      init_lps22hb,  query_lps22hb  },
#endif
#if ENV_INCLUDE_INA3221
  { TELEM_INA3221_ADDRESS, "INA3221",      init_ina3221,  query_ina3221  },
#endif
#if ENV_INCLUDE_BQ25798
  { BQ25798_ADDR,          "BQ25798",      init_bq25798,  query_bq25798  },
#endif
// INA260 before the INA219 entries: its begin() checks the chip ID, the INA219's does not, so the
// INA219 fallback on 0x41 would otherwise claim an INA260 (or the MSPM0's INA260 emulation on 0x41)
#if ENV_INCLUDE_INA260
  { TELEM_INA260_ADDRESS,  "INA260",       init_ina260,   query_ina260   },
#endif
#if ENV_INCLUDE_INA219
  { TELEM_INA219_ADDRESS,  "INA219",       init_ina219,   query_ina219   },
  { TELEM_INA219_ALT_ADDR(TELEM_INA219_ADDRESS), "INA219", init_ina219, query_ina219 },
#endif
#if ENV_INCLUDE_INA226
  { TELEM_INA226_ADDRESS,  "INA226",       init_ina226,   query_ina226   },
  { TELEM_INA226_2_ADDRESS,"INA226",       init_ina226_2, query_ina226_2 },
#endif
#if ENV_INCLUDE_MLX90614
  { TELEM_MLX90614_ADDRESS,"MLX90614",     init_mlx90614, query_mlx90614 },
#endif
#if ENV_INCLUDE_VL53L0X
  { TELEM_VL53L0X_ADDRESS, "VL53L0X",      init_vl53l0x,  query_vl53l0x  },
#endif
#if ENV_INCLUDE_BMP085
  { 0x77,                  "BMP085",       init_bmp085,   query_bmp085   },
#endif
#if ENV_INCLUDE_RAK12035
  { TELEM_RAK12035_ADDRESS,"RAK12035",     init_rak12035, query_rak12035 },
#endif
  { 0, nullptr, nullptr, nullptr }  // sentinel — keeps the array non-empty
};

#undef TELEM_BOSCH_ALT_ADDR
#undef TELEM_INA219_ALT_ADDR

static const size_t SENSOR_TABLE_SIZE = (sizeof(SENSOR_TABLE) / sizeof(SENSOR_TABLE[0])) - 1;

// ============================================================
// begin() — scan the I2C bus, then initialize only what was
// found. A sensor whose address does not ACK during the scan
// is never touched by a library call, preventing hangs or
// crashes caused by absent or misbehaving hardware.
// ============================================================

bool EnvironmentSensorManager::begin() {
  #if ENV_INCLUDE_GPS
  initBasicGPS();
  #endif

  #if ENV_PIN_SDA && ENV_PIN_SCL
    #ifdef NRF52_PLATFORM
  Wire1.setPins(ENV_PIN_SDA, ENV_PIN_SCL);
  Wire1.setClock(100000);
  Wire1.begin();
    #else
  Wire1.begin(ENV_PIN_SDA, ENV_PIN_SCL, 100000);
    #endif
  MESH_DEBUG_PRINTLN("Second I2C initialized on pins SDA: %d SCL: %d", ENV_PIN_SDA, ENV_PIN_SCL);
  #endif

  #ifdef SOLAR_MPPT_PWM_PIN
  // untouched until the board is known (solarBoardLock() drives it low on the CN3791 one): on a BQ25798 board
  // (same pin = ~CE, SOLAR_BOARD_AUTO) the jumper's pull holds it until the charger driver takes it
  pinMode(SOLAR_MPPT_PWM_PIN, INPUT);
  #endif

  // Scan the I2C bus before touching any sensor library.
  bool detected[128] = {};
  #ifndef DISABLE_ENV_SENSORS
  scanI2CBus(TELEM_WIRE, detected);
  #endif
  #if SOLAR_BOARD_AUTO
  // the MSPM0 of xiao-solar v0.5 / solar-smart-mppt answers on 0x42 before any table entry may claim it
  // (an INA3221 there would write its reset into the MSPM0's registers and be listed as failed)
  bool mspm0 = detected[0x42] && smpptPresent(*TELEM_WIRE);
  if (mspm0) {
    i2cListDevice(0x42, "SMPPT", I2C_DEV_OK);
    detected[0x42] = false;
  }
  #endif

  // Walk the sensor table and initialize only detected devices.
  // Several entries can share an address (BME680/BME280/BMP280 on 0x76, SHT4X/INA226 on 0x44):
  // one that does not start is only a miss until every entry there was tried.
  struct { uint8_t address; const char* name; } misses[SENSOR_TABLE_SIZE + 1];
  int miss_count = 0;
  _active_sensor_count = 0;
  for (size_t i = 0; i < SENSOR_TABLE_SIZE && _active_sensor_count < MAX_ACTIVE_SENSORS; i++) {
    const SensorDef& def = SENSOR_TABLE[i];
    // One static driver instance per type: an alternate address is a fallback, not a second device.
    bool already_active = false;
    for (int j = 0; j < _active_sensor_count; j++) {
      if (_active_sensors[j].query == def.query) { already_active = true; break; }
    }
    if (already_active) continue;
    if (!detected[def.address]) {
      MESH_DEBUG_PRINTLN("%s not detected at I2C address %02X", def.name, def.address);
      continue;
    }
    uint32_t timeouts = i2cTimeoutCount(*TELEM_WIRE);
    uint8_t n = def.init(TELEM_WIRE, def.address);
    if (i2cTimeoutCount(*TELEM_WIRE) != timeouts) {
      // it answered the scan, then hung the bus: keep away from it
      i2cListDevice(def.address, def.name, I2C_DEV_OFF_BOOT_TIMEOUT);
      detected[def.address] = false;
      if (i2cBusStuck(*TELEM_WIRE)) { i2cSetBusStuck(*TELEM_WIRE); break; }
      continue;
    }
    if (n == 0) {
      MESH_DEBUG_PRINTLN("%s found at %02X but failed to initialize", def.name, def.address);
      misses[miss_count++] = { def.address, def.name };
      continue;
    }
    i2cListDevice(def.address, def.name, I2C_DEV_OK);
    MESH_DEBUG_PRINTLN("Found %s at address: %02X", def.name, def.address);
    detected[def.address] = false;  // consumed; later entries must not re-claim this device
    #if ENV_INCLUDE_INA219
    if (def.init == init_ina219) s_ina219_found = true;
    #endif
    #if ENV_INCLUDE_INA226
    if (def.init == init_ina226) s_ina226_found = true;
    if (def.init == init_ina226_2) s_ina226_2_found = true;
    #endif
    #if ENV_INCLUDE_BQ25798
    if (def.init == init_bq25798) s_bq_found = true;
    #endif
    for (uint8_t sub = 0; sub < n && _active_sensor_count < MAX_ACTIVE_SENSORS; sub++) {
      _active_sensors[_active_sensor_count++] = { def.query, def.init, sub, def.address, def.name, 0, false, 0, 0 };
    }
  }

  // An address still unclaimed answered the scan, but none of its drivers started
  for (int i = 0; i < miss_count; i++) {
    uint8_t addr = misses[i].address;
    if (!detected[addr]) continue;  // another entry took it, or it was already listed
    #if defined(RAK_WISBLOCK_GPS) && defined(TELEM_RAK12500_ADDRESS)
    if (addr == TELEM_RAK12500_ADDRESS && i2cGPSFlag) continue;  // the GPS, not an INA3221
    #endif
    bool shared = false;
    for (int j = i + 1; j < miss_count; j++) {
      if (misses[j].address == addr && strcmp(misses[j].name, misses[i].name) != 0) shared = true;
    }
    i2cListDevice(addr, shared ? NULL : misses[i].name, I2C_DEV_OFF_INIT_FAILED);  // "?" when it could be several
    detected[addr] = false;
  }

  // The solar board. A BQ25798 answers with its part number, so it wins; two INA226 (battery + panel) are the
  // CN3791 board; the MSPM0 answers its ID on 0x42. Nothing drives D0 here: solarBoardLock() decides.
  // Only in SOLAR_BOARD_AUTO builds: elsewhere 0x42 may be a u-blox GPS, which takes any write as data.
  #if SOLAR_BOARD_AUTO
  if (s_bq_found) s_board_detected = SOLAR_BOARD_BQ25798;
  else if (s_ina226_found && s_ina226_2_found) s_board_detected = SOLAR_BOARD_CN3791;
  else if (mspm0) s_board_detected = SOLAR_BOARD_MSPM0;
  else s_board_detected = SOLAR_BOARD_NONE;
  s_ina226_bat = INA226_BATTERY && s_board_detected == SOLAR_BOARD_CN3791;
  s_board_active = s_board_detected;   // until solarBoardLock(); the PWM stays off until then
  s_board_known = true;
  #endif

  return true;
}

#if SOLAR_BOARD_AUTO
// MSPM0 boards: pack voltage and sun from 0x42, read at most every 10 s (status, battsave, OTA and telemetry ask often)
static uint16_t smppt_vpack = 0;
static bool     smppt_sun = false, smppt_ok = false;
static uint32_t smppt_at = 0;
static bool     smppt_read_once = false;
static void smpptRefresh() {
  if (smppt_read_once && (uint32_t)(millis() - smppt_at) < 10000) return;
  smppt_read_once = true;
  smppt_at = millis();
  uint16_t mv;
  bool sun;
  smppt_ok = smpptPowerState(*TELEM_WIRE, &mv, &sun);
  if (smppt_ok) {
    if (mv > 0) smppt_vpack = mv;
    smppt_sun = sun;
  }
}
#endif

uint8_t EnvironmentSensorManager::solarBoardDetected() const { return s_board_detected; }
uint8_t EnvironmentSensorManager::solarBoardActive() const { return s_board_active; }

// stored: the board kept in /board (SOLAR_BOARD_NONE: none yet). The chips found always run (a BQ25798 that
// answers is really there, and its driver owns ~CE); only the D0 PWM needs the kept board to agree, so that a
// BQ25798 board whose charger did not answer at this boot never gets PWM on its ~CE.
void EnvironmentSensorManager::solarBoardLock(uint8_t stored) {
  #if SOLAR_BOARD_AUTO
  #if ENV_INCLUDE_BQ25798
  if (stored == SOLAR_BOARD_BQ25798 && !s_bq_found) watchMissingCharger();
  #endif
  s_board_active = s_board_detected;
  s_mppt_ok = s_board_detected == SOLAR_BOARD_CN3791 && (stored == SOLAR_BOARD_NONE || stored == SOLAR_BOARD_CN3791);
  #if ENV_INCLUDE_INA226 && defined(SOLAR_MPPT_PWM_PIN)
  if (s_mppt_ok) mpptApplyPin();   // at once: from here D0 is low (or PWM), no longer floating
  else if (stored == SOLAR_BOARD_CN3791 && s_board_detected == SOLAR_BOARD_NONE) mpptReleasePin();
    // the kept CN3791 board, one INA226 missed at this boot: D0 low (4.82 V, a 5 V panel charges) rather than
    // floating (a pull-up on D0 would hold the set-point at 6.63 V)
  else mpptDisownPin();
  #endif
  #else
  (void)stored;
  #endif
}

bool EnvironmentSensorManager::inaBatteryNow(uint16_t* mv, int* ma) {
  #if ENV_INCLUDE_INA226 && INA226_BATTERY
  if (!s_ina226_found || !s_ina226_bat) return false;
  float a;
  if (!readIna226Battery(mv, &a)) return false;
  if (ma) *ma = -(int)lroundf(a);   // the sensor's + is out of the battery
  return true;
  #else
  (void)mv; (void)ma;
  return false;
  #endif
}

bool EnvironmentSensorManager::batteryOnlyFromSensor() const {
  #if SOLAR_BOARD_AUTO
  return true;   // the XIAO's BAT pad is open on every board this build is for, found or not
  #else
  return INA226_BATTERY != 0;
  #endif
}

#if ENV_INCLUDE_INA226 && INA226_BATTERY
// One read of the battery INA226 (0x44): its bus voltage plus the drop over the shunt, and the current
// (+ = out of the battery). The conversion happens once for both. False: the sensor is off or the read failed.
bool EnvironmentSensorManager::readIna226Battery(uint16_t* mv_out, float* ma_out) {
  for (int i = 0; i < _active_sensor_count; i++) {
    if (_active_sensors[i].query == query_ina226 && _active_sensors[i].off) return false;
  }
  uint32_t errors = i2cErrorCount(*TELEM_WIRE);
  Ina226Sample smp;
  bool ok = ina226Read(INA226_1, 0, smp);
  noteRead(query_ina226, errors);   // I2C errors and timeouts: 3 in a row turn it off
  if (!ok || i2cErrorCount(*TELEM_WIRE) != errors) return false;
  float mv = (smp.vbus + smp.vshunt) * 1000.0f;
  if (!(mv > 0 && mv < 65535)) return false;   // also NaN
  ina226_last_mv = (uint16_t)mv;
  if (mv_out) *mv_out = (uint16_t)mv;
  if (ma_out) *ma_out = smp.amps * 1000.0f;
  return true;
}
#else
bool EnvironmentSensorManager::readIna226Battery(uint16_t*, float*) { return false; }
#endif

// An INA219 or (INA226_BATTERY) the primary INA226 sits in the battery line (battery on Vin+, the load and
// charger on Vin-): the battery is the bus voltage plus the drop over the shunt. 0 without one: the board's
// own reading counts. One source only: when the INA219 is the battery and cannot be read, it is 0, not the INA226.
// With the INA226 as the battery a failed read, or the sensor turned off, gives its last good value
// (0 only until the first good read, and callers treat 0 as unknown, see MyMesh.cpp battMilliVolts()).
uint16_t EnvironmentSensorManager::getBatteryMilliVolts() {
  #if ENV_INCLUDE_BQ25798
  if (bqActive() && bq_charger.reading().valid) return bq_charger.reading().vbat_mv;   // the last ADC, no I2C here
  #endif
  #if SOLAR_BOARD_AUTO
  if (s_board_detected == SOLAR_BOARD_MSPM0) {   // the pack voltage the MSPM0 measures (0x42 R_VPACK)
    smpptRefresh();
    return smppt_vpack;   // the last good value (0 before the first): callers take 0 as unknown
  }
  #endif
  #if ENV_INA_GAUGE
  switch (batterySource()) {
    #if ENV_INCLUDE_INA219
    case BS_INA219: {
      for (int i = 0; i < _active_sensor_count; i++) {
        if (_active_sensors[i].query == query_ina219 && _active_sensors[i].off) return 0;  // the board's own reading
      }
      uint32_t errors = i2cErrorCount(*TELEM_WIRE);
      float mv = active_ina219->getBusVoltage_V() * 1000.0f + active_ina219->getShuntVoltage_mV();
      noteRead(query_ina219, errors);
      if (i2cErrorCount(*TELEM_WIRE) != errors) return 0;  // a half-read value: the board's own reading
      return (mv > 0 && mv < 65535) ? (uint16_t)mv : 0;
    }
    #endif
    #if ENV_INCLUDE_INA226 && INA226_BATTERY
    case BS_INA226: {
      uint16_t mv;
      return readIna226Battery(&mv, NULL) ? mv : ina226_last_mv;
    }
    #endif
    default: break;
  }
  #endif
  return 0;
}

// A read that made I2C errors (a NACK, a timeout) counts against its device; 3 in a row turn it
// off, every channel of it (an INA3221 has three). It is tried again later: see retryOffSensors()
#define SENSOR_GOOD_RESET_MS  (24 * 60 * 60000UL)

#define CHARGER_RETRY_MS      60000UL   // a charger off for errors: tried every minute, always

static uint32_t sensorRetryDelay(uint8_t retries, void (*query)(uint8_t, uint8_t, CayenneLPP&)) {
  #if ENV_INCLUDE_BQ25798
  // the BQ25798 runs on its own while nobody talks to it, but a weak panel's poor source leaves it in HIZ
  // (no charging) until the driver clears EN_HIZ: hours without it can empty the battery
  if (query == query_bq25798) return CHARGER_RETRY_MS;
  #endif
  (void)query;
  return retries == 0 ? 10 * 60000UL : retries == 1 ? 60 * 60000UL : 6 * 60 * 60000UL;
}

static bool takeReadTimeout(void (*query)(uint8_t, uint8_t, CayenneLPP&)) {
  #if ENV_INCLUDE_INA226
  if (query == query_ina226 && (ina226_timeouts & 1)) { ina226_timeouts &= ~1; return true; }
  if (query == query_ina226_2 && (ina226_timeouts & 2)) { ina226_timeouts &= ~2; return true; }
  #endif
  return false;
}

void EnvironmentSensorManager::noteRead(void (*query)(uint8_t, uint8_t, CayenneLPP&), uint32_t errors_before) {
  bool failed = i2cErrorCount(*TELEM_WIRE) != errors_before;
  if (takeReadTimeout(query)) failed = true;   // a conversion that never finished counts like an I2C error
  for (int i = 0; i < _active_sensor_count; i++) {
    ActiveSensor& a = _active_sensors[i];
    if (a.query != query || a.off) continue;
    a.fails = failed ? a.fails + 1 : 0;
    if (a.fails >= 3) {
      a.off = true;
      #if ENV_INCLUDE_BQ25798
      if (a.query == query_bq25798) bq_charger.lostContact();
      #endif
      // a day without an error since it came back: a new drop-out starts again from 10 minutes;
      // one that keeps coming and going stays on the long pause
      if (a.retries && (uint32_t)(millis() - a.retry_at) >= SENSOR_GOOD_RESET_MS) a.retries = 0;
      a.retry_at = millis() + sensorRetryDelay(a.retries, a.query);
      if (a.sub_channel == 0) i2cListDevice(a.address, a.name, I2C_DEV_OFF_ERRORS);
    }
  }
  if (i2cBusStuck(*TELEM_WIRE)) i2cSetBusStuck(*TELEM_WIRE);
}

// A sensor turned off for errors gets another chance after 10 min, 1 h, then every 6 h: it answers
// its address and one read makes no I2C error -> on again. A repeater on a roof may not be
// restarted for weeks, and a loose wire or a wet connector can come good again.
void EnvironmentSensorManager::retryOffSensors() {
  static CayenneLPP scratch(64);
  for (int i = 0; i < _active_sensor_count; i++) {
    ActiveSensor& a = _active_sensors[i];
    if (!a.off || a.sub_channel != 0 || (int32_t)(millis() - a.retry_at) < 0) continue;
    uint32_t errors = i2cErrorCount(*TELEM_WIRE);
    bool ok = i2cProbe(*TELEM_WIRE, a.address) == I2C_PROBE_ACK;
    if (i2cBusStuck(*TELEM_WIRE)) {   // bus recovery did not clear it: wait for the next slot
      a.retry_at = millis() + sensorRetryDelay(a.retries, a.query);
      return;
    }
    // set it up again: after a lost supply its registers are back to reset values (an INA219's
    // calibration, a BME280's mode), and reads would make no error but wrong values
    if (ok) ok = a.init(TELEM_WIRE, a.address) != 0 && i2cErrorCount(*TELEM_WIRE) == errors;
    if (ok) {
      scratch.reset();
      takeReadTimeout(a.query);   // forget an old one
      a.query(TELEM_CHANNEL_SELF + 1, 0, scratch);
      ok = i2cErrorCount(*TELEM_WIRE) == errors && !takeReadTimeout(a.query);
    }
    for (int j = i; j < _active_sensor_count; j++) {   // every channel of the device
      ActiveSensor& c = _active_sensors[j];
      if (c.query != a.query) continue;
      if (ok) {
        c.off = false;
        c.fails = 0;
        c.retry_at = millis();   // while it is on: since when (see noteRead)
      } else {
        c.retries = c.retries < 255 ? c.retries + 1 : c.retries;
        c.retry_at = millis() + sensorRetryDelay(c.retries, c.query);
      }
    }
    if (ok) {
      MESH_DEBUG_PRINTLN("I2C %02X %s answers again: back on", a.address, a.name);
      #if ENV_INCLUDE_BQ25798
      if (a.query == query_bq25798 && !s_bq_found) {   // missing at boot: the board is known from now on
        s_bq_found = true;
        s_board_detected = s_board_active = SOLAR_BOARD_BQ25798;
        s_bq_attached = true;
      }
      #endif
      i2cListDevice(a.address, a.name, I2C_DEV_OK);
      #if ENV_INCLUDE_BME680_BSEC
      if (a.query == query_bme680_bsec) bsec_active = true;
      #endif
    }
    return;   // one device per loop: the bus is not held long
  }
}

#if ENV_INCLUDE_BQ25798
// The kept board is a BQ25798 one, but its charger did not answer at this boot (a stuck bus, a cold or wet
// connector): listed as off, so retryOffSensors() tries it every minute instead of leaving the chip
// unmanaged until a restart. Both channels (battery, panel), as init_bq25798() gives them.
void EnvironmentSensorManager::watchMissingCharger() {
  for (int i = 0; i < _active_sensor_count; i++) {
    if (_active_sensors[i].query == query_bq25798) return;   // already there
  }
  if (_active_sensor_count + 2 > MAX_ACTIVE_SENSORS) return;
  for (uint8_t sub = 0; sub < 2; sub++) {
    _active_sensors[_active_sensor_count++] = { query_bq25798, init_bq25798, sub, BQ25798_ADDR, "BQ25798", 0, true, 0,
                                                (uint32_t)(millis() + CHARGER_RETRY_MS) };
  }
  i2cListDevice(BQ25798_ADDR, "BQ25798", I2C_DEV_OFF_MISSING);
}

bool EnvironmentSensorManager::takeChargerAttached() {
  bool a = s_bq_attached;
  s_bq_attached = false;
  return a;
}

bool EnvironmentSensorManager::bqActive() const {
  if (!s_bq_found) return false;
  for (int i = 0; i < _active_sensor_count; i++) {
    if (_active_sensors[i].query == query_bq25798 && _active_sensors[i].off) return false;
  }
  return true;
}

void EnvironmentSensorManager::bqLoop() {
  if (!bq_charger.due(millis()) || !bqActive()) return;   // it talks to the chip every 10 s
  uint32_t errors = i2cErrorCount(*TELEM_WIRE);
  uint32_t adcs = bq_charger.adcCount();
  bq_charger.loop(millis());
  noteRead(query_bq25798, errors);   // 3 polls in a row with I2C errors: off, tried again later
  bq_gauge.setChargerFull(true);   // full = the chip's "done" (ITERM), not 4.15 V with less than C/20 going in
#if GAUGE_ESTIMATE
  bq_test.tick(millis());
  bq_charger.setTestHold(bq_test.holdCharge());   // also lets go after `battery test stop` or when the readings stop
#endif
  if (bq_charger.adcCount() == adcs) return;   // the "done" flag is sticky: taken after the reading below
  // an INA219 in the battery line measures the current better than the charger's ADC (which then
  // learns from it, see IbatCal.h); without one the corrected ADC counts. `charger ina sun`: the INA219
  // is on the solar input, it is the reference of the IBUS ADC instead (the battery current is the BQ's)
  #if ENV_INCLUDE_INA219
  bool ref = false;
  if (s_ina219_found) {
    bool on = true;
    for (int i = 0; i < _active_sensor_count; i++) {
      if (_active_sensors[i].query == query_ina219 && _active_sensors[i].off) on = false;
    }
    if (on) {
      uint32_t ina_errors = i2cErrorCount(*TELEM_WIRE);
      float ma = active_ina219->getCurrent_mA();
      noteRead(query_ina219, ina_errors);
      if (i2cErrorCount(*TELEM_WIRE) == ina_errors && ma > -30000.0f && ma < 30000.0f) {   // also rules out NaN
        if (bq_charger.inaSun()) bq_charger.setSunReference((int16_t)lroundf(ma), millis());   // on the solar input: + = from the panel; IBAT is left alone
        else bq_charger.setBatteryReference((int16_t)lroundf(-ma), millis());   // the BQ counts + = charging
        ref = true;
      }
    }
  }
  if (!ref) bq_charger.clearBatteryReference();
  #endif
  const BQ25798Reading& r = bq_charger.reading();
  bq_gauge.update(millis(), r.vbat_mv, -bq_charger.batteryCurrentMa(), gaugeDay());   // the gauge counts + = out of the battery
  // after update(): a reading after a long gap would drop the full mark again, and the last 10 s are counted first
  if (bq_charger.takeFull()) bq_gauge.markFull();
#if GAUGE_ESTIMATE
  bq_test.update(millis(), r.vbat_mv, -bq_charger.batteryCurrentMa(), bq_charger.chargeState() == 7);
  if (bq_test.takeResult()) bq_gauge.setMeasured(bq_test.capacity());
  bq_charger.setTestHold(bq_test.holdCharge());
  bq_gauge.holdEstimate(bq_test.running());
#endif
}

BQ25798* EnvironmentSensorManager::getCharger() {
  #if SOLAR_BOARD_AUTO
  if (s_board_known && !s_bq_found) return NULL;   // another solar board: no settings for a charger it has not
  #endif
  return &bq_charger;   // apply() before begin() keeps the settings; status says "no BQ25798"
}

#endif

#if ENV_INCLUDE_BQ25798 || defined(SOLAR_MPPT_PWM_PIN)
#define BQ_EXT_MIN_IBAT_MA  (-10)   // the node's own few mA from the battery still count as powered (ADC noise)
int EnvironmentSensorManager::externalPower() {
  #if ENV_INCLUDE_BQ25798
  if (s_bq_found) {
    if (!bqActive()) return 0;   // turned off for I2C errors: not the board's USB detection (always on with SYS on 5V)
    // a panel at dusk shows its open voltage (VBUS present) but gives nothing under load: only a qualified input
    // (PG) that keeps the battery from discharging counts, else battsave would boot the node again and again
    // charge done (CHG_STAT 7): full, the panel feeds SYS; an uncalibrated IBAT can read -15..-30 mA there
    bool not_draining = bq_charger.chargeState() == 7 || bq_charger.batteryCurrentMa() >= BQ_EXT_MIN_IBAT_MA;
    return bq_charger.vbusPresent() && bq_charger.powerGood() && not_draining ? 1 : 0;
  }
  #endif
  #if SOLAR_BOARD_AUTO
  // these boards feed the XIAO's 5V from SYS: its own USB detection is always on, never ask it
  if (s_board_detected == SOLAR_BOARD_MSPM0) {
    smpptRefresh();
    return smppt_ok && smppt_sun ? 1 : 0;
  }
  if (!s_mppt_ok) return 0;   // no board found, or the CN3791 one held by /board: not known, taken as no sun
  #endif
  #ifdef SOLAR_MPPT_PWM_PIN
  if (!s_mppt_ok) return -1;   // not the CN3791 board: the board's own detection
  // The XIAO's VBUS detection sees the battery on its 5V pin (through the ideal diode), day and night: not
  // usable. The panel feeds the charger when its last reading (0x45, every 10..60 s) is above the battery
  // (CN3791 leaves sleep at VCC - VBAT > ~0.32 V) and gives some power. No reading: on battery.
  if (solar_mppt.scanning()) return 1;   // a scan starts in sun; its points above the open voltage read 0 W
  if (!solar_mppt.hasPanel()) return 0;
  float batt_v = 0;
  #if INA226_BATTERY
  batt_v = ina226_last_mv / 1000.0f;   // 0: not known
  #endif
  return (solar_mppt.panelV() > batt_v + 0.3f && solar_mppt.panelW() >= SOLAR_MPPT_MIN_W) ? 1 : 0;
  #else
  return -1;
  #endif
}
#endif

// the day the gauges' 'today' counts in; no clock (it boots in May 2024): days since boot, their own range
uint32_t EnvironmentSensorManager::gaugeDay() const {
  uint32_t t = day_clock ? day_clock() : 0;
  return t >= 1735689600UL ? t / 86400 : GAUGE_NO_CLOCK_DAY + millis() / 86400000UL;
}

#if GAUGE_ESTIMATE
BatteryTest* EnvironmentSensorManager::getBatteryTest() {
  #if ENV_INCLUDE_BQ25798
  if (s_bq_found) return &bq_test;
  #endif
  return NULL;
}
#endif

BatteryGauge* EnvironmentSensorManager::getBatteryGauge() {
  #if ENV_INCLUDE_BQ25798
  if (s_bq_found) return &bq_gauge;
  #endif
  #if ENV_INA_GAUGE
  if (batterySource() != BS_NONE) return &ina_gauge;   // `charger ina sun` with no battery INA226: NULL
  #endif
  return NULL;
}

void EnvironmentSensorManager::sampleBatteryGauge() {
  #if ENV_INA_GAUGE
  if (s_bq_found) return;   // getBatteryGauge() returns &bq_gauge when a BQ25798 is present
  static uint32_t next_sample = 0;
  if ((int32_t)(millis() - next_sample) < 0) return;

  uint8_t src = batterySource();
  if (src == BS_NONE) return;
  next_sample = millis() + 10000;

  #if ENV_INCLUDE_INA219
  if (src == BS_INA219) {
    for (int i = 0; i < _active_sensor_count; i++) {
      if (_active_sensors[i].query == query_ina219 && _active_sensors[i].off) return;
    }
    uint32_t errors = i2cErrorCount(*TELEM_WIRE);
    float mv = active_ina219->getBusVoltage_V() * 1000.0f + active_ina219->getShuntVoltage_mV();
    float ma = active_ina219->getCurrent_mA();
    noteRead(query_ina219, errors);
    if (i2cErrorCount(*TELEM_WIRE) != errors || mv <= 0 || mv >= 65535) return;
    ina_gauge.update(millis(), (uint16_t)mv, ma, gaugeDay());
    return;
  }
  #endif

  #if ENV_INCLUDE_INA226 && INA226_BATTERY
  uint16_t mv;
  float ma;
  if (readIna226Battery(&mv, &ma)) ina_gauge.update(millis(), mv, ma, gaugeDay());
  #endif
  #endif
}

// ============================================================
// querySensors() — GPS stays on channel 1; each active sensor
// gets the next available channel in the order it was
// initialized.
// ============================================================

bool EnvironmentSensorManager::querySensors(uint8_t requester_permissions, CayenneLPP& telemetry) {
  next_available_channel = TELEM_CHANNEL_SELF + 1;

  #if ENV_INCLUDE_GPS
  if (requester_permissions & TELEM_PERM_LOCATION && _location->isGpsOn()) {
    telemetry.addGPS(TELEM_CHANNEL_SELF, node_lat, node_lon, node_altitude);
  }
  #endif

  if (requester_permissions & TELEM_PERM_ENVIRONMENT) {
    uint32_t device_errors = 0;
    for (int i = 0; i < _active_sensor_count; i++) {
      // a sensor turned off keeps its channel, so the ones after it do not move
      // the errors of all channels of a device (an INA3221 has three) count as one read
      ActiveSensor& a = _active_sensors[i];
      if (a.sub_channel == 0) device_errors = i2cErrorCount(*TELEM_WIRE);
      if (!a.off) a.query(next_available_channel, a.sub_channel, telemetry);
      bool last_channel = i + 1 >= _active_sensor_count || _active_sensors[i + 1].query != a.query;
      if (last_channel && !a.off) noteRead(a.query, device_errors);
      next_available_channel++;
    }
  }

  return true;
}


int EnvironmentSensorManager::getNumSettings() const {
  int settings = 0;
  #if ENV_INCLUDE_GPS
    if (gps_detected) settings += 1;  // GPS enablement
  #endif
  return settings;
}

const char* EnvironmentSensorManager::getSettingName(int i) const {
  int settings = 0;
  #if ENV_INCLUDE_GPS
    if (gps_detected && i == settings++) {
      return "gps";
    }
  #endif
  return NULL;
}

const char* EnvironmentSensorManager::getSettingValue(int i) const {
  int settings = 0;
  #if ENV_INCLUDE_GPS
    if (gps_detected && i == settings++) {
      return _location->isGpsOn() ? "1" : "0";
    }
  #endif
  return NULL;
}

bool EnvironmentSensorManager::setSettingValue(const char* name, const char* value) {
  #if ENV_INCLUDE_GPS
  if (gps_detected && strcmp(name, "gps") == 0) {
    if (strcmp(value, "0") == 0) {
      stop_gps();
    } else {
      start_gps();
    }
    return true;
  }
  if (strcmp(name, "gps_interval") == 0) {
    uint32_t interval_seconds = atoi(value);
    gps_update_interval_sec = interval_seconds > 0 ? interval_seconds : 1;
    return true;
  }
  #endif
  return false;  // not supported
}

#if ENV_INCLUDE_GPS
void EnvironmentSensorManager::initBasicGPS() {
  #ifndef PIN_GPS_EN
    MESH_DEBUG_PRINTLN("No GPS wake/reset pin found for this board. Continuing on...");
  #endif

  gps_detected = _location->autoDetect();
  MESH_DEBUG_PRINTLN("%s", gps_detected ? "GPS detected" : "No GPS detected");
}

void EnvironmentSensorManager::start_gps() {
  _location->setGpsOn(true);

#ifndef PIN_GPS_EN
  MESH_DEBUG_PRINTLN("Start GPS is N/A on this board. Actual GPS state unchanged");
#endif
}

void EnvironmentSensorManager::stop_gps() {
  _location->setGpsOn(false);

#ifndef PIN_GPS_EN
  MESH_DEBUG_PRINTLN("Stop GPS is N/A on this board. Actual GPS state unchanged");
#endif
}
#endif // ENV_INCLUDE_GPS

#ifdef SOLAR_MPPT_PWM_PIN
SolarMppt* EnvironmentSensorManager::getSolarMppt() { return s_mppt_ok ? &solar_mppt : NULL; }

// The PWM pin (Q8's gate on the CN3791 board) is in one of three states:
//   not ours   untouched: an input without pull until the board is known (on a BQ25798 board the pin is ~CE)
//   low        released: output low, no PWM module taken (never hi-Z here: a 10k pull-up on the radio board's
//              D0 would open Q8 and give the highest set-point). Kept through System OFF (`poweroff`).
//   PWM        ~1 kHz from a HwPWM module of its own (not analogWrite: 62.5 kHz is far too fast for the
//              circuit, see SolarMppt.h). The GPIO stays output low underneath.
#define MPPT_PWM_TOKEN 0x5450504DUL   // "MPPT"
static bool         mppt_pin_owned = false;
static HardwarePWM* mppt_pwm = NULL;
static uint16_t     mppt_pwm_value = 0;

static void mpptStopPwm() {
  if (mppt_pwm == NULL) return;
  mppt_pwm->removePin(SOLAR_MPPT_PWM_PIN);   // the pin falls back to the GPIO: low
  mppt_pwm->stop();                          // the module and its clock request off
  mppt_pwm->releaseOwnership(MPPT_PWM_TOKEN);
  mppt_pwm = NULL;
}

static void mpptReleasePin() {
  mpptStopPwm();
  digitalWrite(SOLAR_MPPT_PWM_PIN, LOW);   // the level first, then output
  pinMode(SOLAR_MPPT_PWM_PIN, OUTPUT);
  mppt_pin_owned = true;
}

// the pin is not the CN3791's (any more): let it go, if it was ever taken
static void mpptDisownPin() {
  if (!mppt_pin_owned) return;
  mpptStopPwm();
  pinMode(SOLAR_MPPT_PWM_PIN, INPUT);
  mppt_pin_owned = false;
}

static bool mpptStartPwm() {
  // from the top: analogWrite() takes modules from 0 up, tone() wants HwPWM2
  #ifdef NRF_PWM3
  static HardwarePWM* const modules[] = { &HwPWM3, &HwPWM1, &HwPWM0 };
  #else
  static HardwarePWM* const modules[] = { &HwPWM1, &HwPWM0 };
  #endif
  for (HardwarePWM* m : modules) {
    if (!m->takeOwnership(MPPT_PWM_TOKEN)) continue;
    m->setClockDiv(PWM_PRESCALER_PRESCALER_DIV_16);   // 1 MHz
    m->setMaxValue(SOLAR_MPPT_PWM_TOP);               // 1 kHz
    if (m->addPin(SOLAR_MPPT_PWM_PIN)) {
      mppt_pwm = m;
      return true;
    }
    m->releaseOwnership(MPPT_PWM_TOKEN);
  }
  return false;   // none free: the pin stays low (the default set-point), tried again at the next look
}

static void mpptApplyPin() {
  if (!solar_mppt.driven()) {
    if (!mppt_pin_owned || mppt_pwm != NULL) mpptReleasePin();
    return;
  }
  if (!mppt_pin_owned) mpptReleasePin();
  uint16_t v = solar_mppt.pwmCounts();
  if (mppt_pwm == NULL) {
    if (!mpptStartPwm()) return;
  } else if (v == mppt_pwm_value) {
    return;
  }
  mppt_pwm->writePin(SOLAR_MPPT_PWM_PIN, v);   // high for v / TOP of the period
  mppt_pwm_value = v;
}

#endif

// Panel tracker tick: a mode change from the CLI is applied at once, a measurement is due every 10 s (60 s
// while the pin is released, 2 s while scanning). It reads the panel INA226 (0x45) and never touches the radio.
void EnvironmentSensorManager::mpptLoop() {
  #ifdef SOLAR_MPPT_PWM_PIN
  if (!s_mppt_ok) {   // not the CN3791 board, or /board disagrees: D0 is never driven
    mpptDisownPin();
    return;
  }
  mpptApplyPin();
  uint32_t now = millis();
  if (!solar_mppt.due(now)) return;
  if (ina226_waited) return;   // the battery read just waited for its conversion: not twice in one pass

  bool found = false, off = false;
  for (int i = 0; i < _active_sensor_count; i++) {
    if (_active_sensors[i].query == query_ina226_2) { found = true; off = _active_sensors[i].off; }
  }
  if (!found || off) {
    solar_mppt.panelUnavailable(now, !found);   // no panel reading: auto releases the pin
    mpptApplyPin();
    return;
  }
  uint32_t errors = i2cErrorCount(*TELEM_WIRE);
  Ina226Sample smp;
  bool ok = ina226Read(INA226_2, 1, smp);
  noteRead(query_ina226_2, errors);
  if (!ok || i2cErrorCount(*TELEM_WIRE) != errors) {
    solar_mppt.panelUnavailable(millis(), false);
  } else {
    float batt_v = 0, batt_a = NAN;
    #if INA226_BATTERY
    batt_v = ina226_last_mv / 1000.0f;   // 0: not known
    // a charge limit (`charger ichg`) under the CN3791's own: the battery current too (a second conversion)
    float ma;
    if (solar_mppt.wantsBatteryCurrent() && s_ina226_found && s_ina226_bat && readIna226Battery(NULL, &ma)) batt_a = -ma / 1000.0f;
    #endif
    solar_mppt.update(millis(), smp.vbus, smp.amps, batt_v, batt_a);
  }
  mpptApplyPin();
  #endif
}

void EnvironmentSensorManager::loop() {
  #if ENV_INCLUDE_INA226
  ina226_waited = false;
  #endif
  retryOffSensors();
  sampleBatteryGauge();
  mpptLoop();
  #if ENV_INCLUDE_BQ25798
  bqLoop();
  #endif

  #if ENV_INCLUDE_GPS
  static unsigned long next_gps_update = 0;
  _location->loop();
  if ((long)(millis() - next_gps_update) > 0) {

    if (_location->isGpsOn() && _location->hasValidFix()) {
      node_lat = ((double)_location->getLatitude())/1000000.;
      node_lon = ((double)_location->getLongitude())/1000000.;
      MESH_DEBUG_PRINTLN("lat %f lon %f", node_lat, node_lon);
      node_altitude = ((double)_location->getAltitude()) / 1000.0;
      MESH_DEBUG_PRINTLN("lat %f lon %f alt %f", node_lat, node_lon, node_altitude);
    }
    next_gps_update = millis() + (gps_update_interval_sec * 1000);
  }
  #endif
  #if ENV_INCLUDE_BME680_BSEC
  if (bsec_active) {
    for (int i = 0; i < _active_sensor_count; i++) {
      if (_active_sensors[i].query == query_bme680_bsec && _active_sensors[i].off) bsec_active = false;
    }
  }
  uint32_t bsec_errors = bsec_active ? i2cErrorCount(*TELEM_WIRE) : 0;
  bool bsec_sample = bsec_active && bsec_iaq.run();
  // the BSEC reads the sensor here, not in querySensors(): a sample, or an I2C error, is a read
  if (bsec_active && (bsec_sample || i2cErrorCount(*TELEM_WIRE) != bsec_errors)) {
    noteRead(query_bme680_bsec, bsec_errors);
  }
  if (bsec_sample) {
    uint8_t prev_accuracy = bsec_accuracy;
    bsec_temperature  = bsec_iaq.temperature;
    bsec_humidity     = bsec_iaq.humidity;
    bsec_pressure_hpa = bsec_iaq.pressure / 100.0f;
    bsec_iaq_val      = bsec_iaq.iaq;
    bsec_accuracy     = bsec_iaq.iaqAccuracy;
    bsec_data_ready   = true;

    if (bsec_accuracy == 3) {
      if (!bsec_first_save_done) {
        bsec_save_state();
        bsec_last_save_ms = millis();
        bsec_first_save_done = true;
      } else if ((millis() - bsec_last_save_ms) >= BSEC_SAVE_INTERVAL_MS) {
        bsec_save_state();
        bsec_last_save_ms = millis();
      }
    }
  }
  #endif  // ENV_INCLUDE_BME680_BSEC
}
