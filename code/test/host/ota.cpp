#include <array>
#include <cassert>
#include <fstream>

#include "ota_format.h"
#include "watch_ble.h"
#include "watch_crc32.h"
#include "watch_flash.h"
#include "watch_ota.h"

uint32_t ticks = 0;

// Drop the queued report, restart the application, then acknowledge it.
static void installReport(uint32_t result, const char* expected) {
  WatchFlash flash(WatchOta::HEADER_ADDRESS);
  watchWriteLe32(flash.bytes.data(), ota::kMagic);
  watchWriteLe32(flash.bytes.data() + 12, 42);
  watchWriteLe32(flash.bytes.data() + 20, ota::kReady);
  watchWriteLe32(flash.bytes.data() + ota::kResultOffset, result);
  WatchBle ble;
  WatchUiModel model;
  Print out;
  for (int boot = 0; boot < 2; ++boot) {
    WatchOta app(flash, ble, model);
    app.begin(out);
    app.sendBootReport(out);
    assert(ble.queued == expected);
    ble.queued.clear();
    app.acknowledgeBootReport(41, out);
    app.sendBootReport(out);
    assert(ble.queued == expected);
    ble.queued.clear();
    if (boot == 1) app.acknowledgeBootReport(42, out);
  }
  WatchOta app(flash, ble, model);
  app.begin(out);
  app.sendBootReport(out);
  assert(ble.queued.empty());
}

// PlatformIO adds a DFU suffix to the upload binary on some hosts.
static bool acceptsBinary(const char* path) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  assert(file);
  uint32_t size = static_cast<uint32_t>(file.tellg());
  std::array<uint8_t, 16> suffix{};
  file.seekg(-16, std::ios::end);
  assert(file.read(reinterpret_cast<char*>(suffix.data()), suffix.size()));
  if (memcmp(suffix.data() + 8, "UFD\x10", 4) == 0) size -= suffix.size();
  std::array<uint8_t, ota::kPrefixSize> prefix{};
  file.seekg(0);
  assert(file.read(reinterpret_cast<char*>(prefix.data()), prefix.size()));
  return ota::stagedImageIsValid(prefix.data(), size);
}

int main(int argc, char** argv) {
  installReport(ota::kResultInstalled, "OTA_STATE|INSTALLED|1|42");
  installReport(ota::kResultBadImage, "OTA_STATE|FAILED|3|42");
  installReport(ota::kErased, "OTA_STATE|FAILED|0|42");
  if (argc > 1) {
    assert(acceptsBinary(argv[1]));
    for (int i = 2; i < argc; ++i) assert(!acceptsBinary(argv[i]));
  }
}
