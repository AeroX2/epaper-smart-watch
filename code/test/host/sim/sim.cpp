// Simulator core: the virtual clock, the fake radio controller and the fake
// STM32duinoBLE library in front of it.

#include <Arduino.h>
#include <STM32duinoBLE.h>
#include <utility/ATT.h>
#include <utility/HCI.h>

#include "stm32wbxx_hal.h"

// The transport variables the real watch_ble.cpp reads directly.
volatile uint16_t _read_index = 0;
volatile uint16_t _write_index = 0;
volatile bool data_overflow = false;
volatile bool acl_data_on = false;
volatile uint32_t acl_data_acks = 0;

SimSerial Serial;
SimAtt ATT;
SimHci HCI;
SimRtcRegisters sim_rtc_registers{};
SimPwrRegisters sim_pwr_registers{};
uint32_t SystemCoreClock = 32000000;

extern "C" void SystemClock_Config(void) {}
extern "C" void configIPClock(void) {}

namespace sim {

uint64_t now_us = 0;
uint64_t millis_lost_us = 0;
bool fault_stop_loses_millis = false;
int64_t rtc_offset_us = 0;
bool rtc_time_set = false;
int pin_level[PIN_COUNT];
std::string console;
std::deque<uint8_t> console_in;
uint32_t frames_shown = 0;
uint8_t panel[PANEL_STRIDE * 240];
std::function<void()> on_refresh_tick;
uint32_t steps = 0;
uint16_t accel_interrupt_status = 0;
float battery_percent = 80.0f;
float battery_voltage = 3.9f;
std::vector<uint8_t> flash;
uint32_t sleeps = 0;
uint64_t stop_us = 0;
uint64_t idle_us = 0;
bool system_reset = false;
uint64_t sleep_limit_us = UINT64_MAX;
void (*isr_button)() = nullptr;
void (*isr_accelerometer)() = nullptr;
void (*isr_battery)() = nullptr;
uint64_t last_feed_us = 0;
uint32_t watchdog_bites = 0;
Radio radio;

namespace {

constexpr uint64_t WATCHDOG_US = 20000000;

struct Event {
  enum Type { Connect, Disconnect, Write, AclDone } type;
  uint64_t at_us;
  std::string data;
  SimCharacteristic* characteristic;
};

std::deque<Event> air;    // on its way to the watch, ordered by time
std::deque<Event> fifo;   // arrived; waits for the host to poll
unsigned pending_packets = 0;  // the library's _pendingPkt
uint64_t take_at_us = 0;
std::string flight_data;
SimCharacteristic* flight_characteristic = nullptr;

uint64_t air_event_us = 0;     // connection event being filled
unsigned air_event_used = 0;

// When a packet taken now goes over the air: the next connection event
// that still has room.
uint64_t nextAirSlotUs() {
  const uint64_t interval = radio.connection_interval_us;
  uint64_t event = (now_us / interval + 1) * interval;
  if (event < air_event_us) event = air_event_us;
  if (event == air_event_us && air_event_used >= radio.packets_per_event) {
    event += interval;
  }
  if (event != air_event_us) {
    air_event_us = event;
    air_event_used = 0;
  }
  ++air_event_used;
  return event;
}

std::vector<std::shared_ptr<SimCharacteristic>>& characteristics() {
  static std::vector<std::shared_ptr<SimCharacteristic>> list;
  return list;
}

SimCharacteristic* find(const char* uuid_start) {
  for (auto& characteristic : characteristics()) {
    if (characteristic->uuid.rfind(uuid_start, 0) == 0) {
      return characteristic.get();
    }
  }
  return nullptr;
}
SimCharacteristic* phoneToWatch() { return find("7BD10001"); }
SimCharacteristic* watchToPhone() { return find("7BD10002"); }
SimCharacteristic* logData() { return find("7BD10004"); }

void schedule(Event event) {
  auto at = air.begin();
  while (at != air.end() && at->at_us <= event.at_us) ++at;
  air.insert(at, std::move(event));
}

void clearTransport() {
  air_event_us = 0;
  air_event_used = 0;
  air.clear();
  fifo.clear();
  pending_packets = 0;
  acl_data_on = false;
  _read_index = 0;
  _write_index = 0;
}

void dropLink() {
  radio.connected = false;
  for (auto& characteristic : characteristics()) {
    characteristic->subscribed = false;
  }
  pending_packets = 0;
}

// The host side of the transport: what the library does in HCI.poll().
void pollHost() {
  while (!fifo.empty()) {
    Event event = std::move(fifo.front());
    fifo.pop_front();
    _read_index = static_cast<uint16_t>(_read_index + 1);
    switch (event.type) {
      case Event::Connect:
        if (radio.begun && !radio.connected) {
          radio.connected = true;
          radio.advertising = false;
          if (watchToPhone() != nullptr) watchToPhone()->subscribed = true;
          if (radio.subscribe_logs && logData() != nullptr) {
            logData()->subscribed = true;
          }
        }
        break;
      case Event::Disconnect:
        if (radio.connected) {
          dropLink();
          radio.advertising = true;  // the library advertises again
        }
        break;
      case Event::Write:
        if (radio.connected && event.characteristic != nullptr) {
          SimCharacteristic& target = *event.characteristic;
          target.value.assign(event.data.begin(), event.data.end());
          if (target.written != nullptr) {
            BLECharacteristic handle;
            for (auto& characteristic : characteristics()) {
              if (characteristic.get() == &target) {
                handle.state_ = characteristic;
              }
            }
            target.written(BLEDevice(), handle);
          }
        }
        break;
      case Event::AclDone:
        if (pending_packets > 0) --pending_packets;
        break;
    }
  }
}

// Hands one ACL packet to the radio core, as HCIClass::sendAclPkt() and the
// shared-memory transport do, including their (patched) waits.
int sendAcl(SimCharacteristic* characteristic, const uint8_t* data,
            int length) {
  if (!radio.begun || !radio.connected) {
    return 0;
  }
  // No controller buffer: the library polls for up to 2 s, then drops.
  for (uint64_t start = now_us; pending_packets >= radio.acl_buffers;) {
    if (now_us - start >= 2000000) {
      ++radio.dropped;
      return 1;
    }
    advanceMs(1);
    pollHost();
    if (!radio.connected) return 0;
  }
  // The previous packet not yet taken by CPU2: the transport waits 250 ms.
  for (uint64_t start = now_us; acl_data_on;) {
    if (now_us - start >= 250000) {
      ++radio.dropped;
      return 1;
    }
    advanceMs(1);
  }
  flight_characteristic = characteristic;
  flight_data.assign(reinterpret_cast<const char*>(data),
                     static_cast<size_t>(length));
  take_at_us = now_us + radio.take_delay_us;
  acl_data_on = true;
  ++pending_packets;
  ++radio.acl_sent;
  return 1;
}

}  // namespace

void Radio::reset() { *this = Radio(); }

void serviceRadio() {
  // CPU2 takes the packet: the "TX free" interrupt clears the flag.
  if (acl_data_on && !radio.cpu2_stalled && now_us >= take_at_us) {
    acl_data_on = false;
    acl_data_acks = acl_data_acks + 1;
    schedule({Event::AclDone, nextAirSlotUs(), flight_data,
              flight_characteristic});
  }
  while (!air.empty() && air.front().at_us <= now_us) {
    Event event = std::move(air.front());
    air.pop_front();
    if (event.type == Event::AclDone && radio.connected) {
      // The phone has it.
      if (event.characteristic == watchToPhone()) {
        radio.notifications.push_back(event.data);
      } else if (event.characteristic == logData()) {
        ++radio.log_packets;
      }
    }
    fifo.push_back(std::move(event));
    _write_index = static_cast<uint16_t>(_write_index + 1);
  }
}

uint64_t nextRadioEventUs() {
  if (!fifo.empty()) return now_us;
  uint64_t next = UINT64_MAX;
  if (acl_data_on && !radio.cpu2_stalled) next = take_at_us;
  if (!air.empty()) next = std::min(next, air.front().at_us);
  return next;
}

void advanceUs(uint32_t us) {
  now_us += us;
  if (now_us - last_feed_us > WATCHDOG_US) {
    ++watchdog_bites;
    last_feed_us = now_us;
  }
  serviceRadio();
}

void advanceMs(uint32_t ms) {
  // In steps, so the radio's events land at their own time.
  const uint64_t target = now_us + static_cast<uint64_t>(ms) * 1000;
  while (now_us < target) {
    const uint64_t next = nextRadioEventUs();
    const uint64_t to = next > now_us && next < target ? next : target;
    advanceUs(static_cast<uint32_t>(to - now_us));
  }
}

bool phoneConnect() {
  if (!radio.begun || !radio.advertising || radio.connected) {
    return false;
  }
  schedule({Event::Connect, now_us, "", nullptr});
  serviceRadio();
  return true;
}

void phoneDisconnect() {
  schedule({Event::Disconnect, now_us, "", nullptr});
  serviceRadio();
}

void phoneWrite(const std::string& message) {
  schedule({Event::Write, now_us, message, phoneToWatch()});
  serviceRadio();
}

std::vector<std::string> phoneMessages() {
  std::vector<std::string> messages;
  std::string partial;
  for (const std::string& chunk : radio.notifications) {
    if (!chunk.empty() && chunk[0] == '+') {
      partial += chunk.substr(1);
    } else if (!chunk.empty() && chunk[0] == '=') {
      messages.push_back(partial + chunk.substr(1));
      partial.clear();
    } else {
      messages.push_back(chunk);
    }
  }
  return messages;
}

void setUsbPower(bool powered) {
  const bool was = usbPowered();
  if (powered) {
    sim_pwr_registers.SR2 &= ~PWR_SR2_PVMO1;
  } else {
    sim_pwr_registers.SR2 |= PWR_SR2_PVMO1;
  }
  if (was != powered) usbSupplyChanged();
}

bool usbPowered() { return (sim_pwr_registers.SR2 & PWR_SR2_PVMO1) == 0; }

void resetAll() {
  now_us = 0;
  millis_lost_us = 0;
  rtc_offset_us = 0;
  rtc_time_set = false;
  for (int& level : pin_level) level = LOW;
  // Buttons idle high (pull-ups): PC10, PC2, PC12, PB4.
  pin_level[PC10] = pin_level[PC2] = pin_level[PC12] = pin_level[PB4] = HIGH;
  console.clear();
  console_in.clear();
  frames_shown = 0;
  memset(panel, 0, sizeof(panel));
  on_refresh_tick = nullptr;
  steps = 0;
  accel_interrupt_status = 0;
  battery_percent = 80.0f;
  battery_voltage = 3.9f;
  flash.assign(0x400000, 0xFF);
  sleeps = 0;
  stop_us = 0;
  idle_us = 0;
  system_reset = false;
  sleep_limit_us = UINT64_MAX;
  last_feed_us = 0;
  watchdog_bites = 0;
  for (uint32_t& value : sim_rtc_registers.BKP) value = 0;
  sim_pwr_registers = SimPwrRegisters{};
  sim_pwr_registers.SR2 = PWR_SR2_PVMO1;  // on battery
  radio.reset();
  clearTransport();
  acl_data_acks = 0;
  for (auto& characteristic : characteristics()) {
    characteristic->subscribed = false;
    characteristic->written = nullptr;
  }
}

}  // namespace sim

// ---- Fake STM32duinoBLE ----------------------------------------------------

using namespace sim;

BLECharacteristic::BLECharacteristic(const char* uuid, unsigned properties,
                                     int value_size)
    : state_(std::make_shared<SimCharacteristic>()) {
  state_->uuid = uuid;
  state_->properties = properties;
  state_->value_size = value_size;
  characteristics().push_back(state_);
}

// As BLELocalCharacteristic::writeValue() and ATTClass::handleNotify() of
// STM32duinoBLE 1.5.0: the value is stored; without a subscriber nothing is
// sent and the result is the stored length; with one, the notification is
// cut to the ATT MTU minus 3 and the result is the length sent (0 when no
// peer is connected).
int BLECharacteristic::writeValue(const uint8_t* data, int length) {
  if (state_->value_size > 0 && length > state_->value_size) {
    length = state_->value_size;
  }
  state_->value.assign(data, data + length);
  if ((state_->properties & BLENotify) == 0 || !state_->subscribed) {
    return length;
  }
  if (!radio.begun || !radio.connected) {
    return 0;
  }
  length = std::min(length, static_cast<int>(radio.mtu) - 3);
  sendAcl(state_.get(), data, length);
  return radio.connected ? length : 0;
}

int BLELocalDevice::begin() {
  clearTransport();
  radio.begun = true;
  radio.connected = false;
  radio.advertising = false;
  ++radio.begins;
  return 1;
}

void BLELocalDevice::end() {
  dropLink();
  clearTransport();
  radio.begun = false;
  radio.advertising = false;
  ++radio.ends;
}

void BLELocalDevice::poll() { pollHost(); }

bool BLELocalDevice::connected() {
  pollHost();
  return radio.connected;
}

bool BLELocalDevice::disconnect() {
  if (radio.connected) {
    dropLink();
    radio.advertising = true;
  }
  return true;
}

int BLELocalDevice::advertise() {
  if (!radio.begun) return 0;
  if (!radio.connected) radio.advertising = true;
  return 1;
}

void BLELocalDevice::stopAdvertise() { radio.advertising = false; }

bool SimHci::aclBufferFree() const {
  return pending_packets < radio.acl_buffers;
}
