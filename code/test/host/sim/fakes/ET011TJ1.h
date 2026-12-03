#pragma once
// Fake e-paper panel: every refresh succeeds, costs virtual time, and the
// last framebuffer is kept so a test can look at pixels.
#include <Arduino.h>
#include <SPI.h>

enum class ET011TJ1Pattern : uint8_t { White, Black, Diagnostic };

class ET011TJ1 {
 public:
  static constexpr uint16_t WIDTH = 240;
  static constexpr uint16_t HEIGHT = 240;
  static constexpr uint32_t REFRESH_MS = 350;  // roughly a KW partial update

  ET011TJ1(SPIClass&, uint32_t, uint32_t, uint32_t, uint32_t) {}

  void prepare() {}
  void shutdown() {}
  void setWaitHook(void (*hook)()) { wait_hook_ = hook; }
  void setIdleBusPins(uint32_t, uint32_t) {}
  void setUnusedMisoPin(uint32_t) {}
  void setMisoHook(void (*)(bool)) {}
  bool logicProbe(Print&) { return true; }
  bool show(ET011TJ1Pattern, Print&) { return refresh(); }
  bool showFrame(const uint8_t*, size_t, Print&) { return refresh(); }
  bool showFrameFast(const uint8_t*, const uint8_t*, size_t, Print&) {
    return refresh();
  }
  bool showFrameKw(const uint8_t*, const uint8_t*, size_t, Print&) {
    return refresh();
  }
  bool showSolidKw(bool, bool, Print&) { return refresh(); }
  int busyLevel() const { return 1; }

 private:
  // The real driver calls the wait hook while the panel is busy; the
  // application services Bluetooth and the watchdog from it.
  bool refresh() {
    for (uint32_t waited = 0; waited < REFRESH_MS; waited += 10) {
      sim::advanceMs(10);
      if (wait_hook_ != nullptr) wait_hook_();
    }
    ++sim::frames_shown;
    return true;
  }
  void (*wait_hook_)() = nullptr;
};
