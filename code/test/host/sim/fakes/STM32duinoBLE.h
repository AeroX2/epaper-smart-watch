#pragma once
// Fake of the STM32duinoBLE library surface that src/watch_ble.cpp uses,
// in front of the simulator's fake radio controller (see sim.h). The real
// WatchBle runs unchanged on top of it.
#include <Arduino.h>

#include <memory>
#include <vector>

enum {
  BLEBroadcast = 0x01,
  BLERead = 0x02,
  BLEWriteWithoutResponse = 0x04,
  BLEWrite = 0x08,
  BLENotify = 0x10,
  BLEIndicate = 0x20,
};
enum BLECharacteristicEvent {
  BLESubscribed = 0,
  BLEUnsubscribed = 1,
  BLEWritten = 3,
};
enum { PUBLIC_ADDR = 0, STATIC_RANDOM_ADDR = 1 };

class BLEDevice {};
class BLECharacteristic;
using BLECharacteristicEventHandler = void (*)(BLEDevice,
                                               BLECharacteristic);

struct SimCharacteristic {
  std::string uuid;
  unsigned properties = 0;
  int value_size = 0;
  std::vector<uint8_t> value;
  bool subscribed = false;
  BLECharacteristicEventHandler written = nullptr;
};

// A handle, as in the library: copies share one characteristic.
class BLECharacteristic {
 public:
  BLECharacteristic() = default;
  BLECharacteristic(const char* uuid, unsigned properties, int value_size = 0);
  int writeValue(const uint8_t* data, int length);
  int writeValue(uint8_t value) { return writeValue(&value, 1); }
  const uint8_t* value() const { return state_->value.data(); }
  int valueLength() const { return static_cast<int>(state_->value.size()); }
  bool subscribed() const { return state_->subscribed; }
  void setEventHandler(int event, BLECharacteristicEventHandler handler) {
    if (event == BLEWritten) state_->written = handler;
  }
  std::shared_ptr<SimCharacteristic> state_;
};

class BLEUnsignedCharCharacteristic : public BLECharacteristic {
 public:
  BLEUnsignedCharCharacteristic(const char* uuid, unsigned properties)
      : BLECharacteristic(uuid, properties, 1) {}
};

class BLEService {
 public:
  explicit BLEService(const char*) {}
  void addCharacteristic(BLECharacteristic&) {}
};

class BLELocalDevice {
 public:
  explicit BLELocalDevice(int = STATIC_RANDOM_ADDR) {}
  int begin();
  void end();
  void poll();
  bool connected();
  bool disconnect();
  int advertise();
  void stopAdvertise();
  void setLocalName(const char*) {}
  void setDeviceName(const char*) {}
  void setAdvertisedService(BLEService&) {}
  void addService(BLEService&) {}
  void setAdvertisingInterval(uint16_t) {}
  void setPairable(uint8_t) {}
  void setStoreLTK(int (*)(uint8_t*, uint8_t*)) {}
  void setGetLTK(int (*)(uint8_t*, uint8_t*)) {}
};
