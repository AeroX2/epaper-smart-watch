#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

class WatchFlash {
 public:
  static constexpr uint32_t SECTOR_SIZE = 4096;
  std::array<uint8_t, SECTOR_SIZE * 3> bytes;
  bool reject_program = false;
  bool reject_erase = false;
  bool reject_record_read = false;
  size_t read_bytes = 0;

  explicit WatchFlash(uint32_t origin = 0) : origin_(origin) {
    bytes.fill(0xFF);
  }
  uint32_t capacityBytes() const { return origin_ + bytes.size(); }
  bool present() const { return true; }
  void acquire() {}
  void release() {}
  bool read(uint32_t address, uint8_t* data, size_t length) {
    read_bytes += length;
    if (length > sizeof(uint32_t) && reject_record_read) {
      reject_record_read = false;
      return false;
    }
    memcpy(data, bytes.data() + (address - origin_), length);
    return true;
  }
  bool program(uint32_t address, const uint8_t* data, size_t length) {
    if (reject_program) {
      reject_program = false;
      return false;
    }
    for (size_t i = 0; i < length; ++i) bytes[address - origin_ + i] &= data[i];
    return true;
  }
  bool eraseSector(uint32_t address) {
    if (reject_erase) {
      reject_erase = false;
      return false;
    }
    std::fill_n(bytes.begin() + (address - origin_), SECTOR_SIZE, 0xFF);
    return true;
  }
 private:
  uint32_t origin_;
};
