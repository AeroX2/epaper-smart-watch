#pragma once
// Fake e-paper panel: every refresh succeeds, costs virtual time, and what
// the firmware sent is kept in sim::panel (1 bit per pixel, 1 = black, 30
// bytes a row) so a test can look at the pixels.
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
  bool show(ET011TJ1Pattern pattern, Print&) {
    fill(pattern == ET011TJ1Pattern::Black);
    return refresh();
  }
  bool showFrame(const uint8_t* frame, size_t stride, Print&) {
    keep(frame, stride);
    return refresh();
  }
  bool showFrameFast(const uint8_t* frame, const uint8_t*, size_t stride,
                     Print&) {
    keep(frame, stride);
    return refresh();
  }
  bool showFrameKw(const uint8_t* frame, const uint8_t*, size_t stride,
                   Print&) {
    keep(frame, stride);
    return refresh();
  }
  bool showSolidKw(bool black, bool, Print&) {
    fill(black);
    return refresh();
  }
  int busyLevel() const { return 1; }

 private:
  // The real driver calls the wait hook while the panel is busy; the
  // application services Bluetooth and the watchdog from it.
  bool refresh() {
    for (uint32_t waited = 0; waited < REFRESH_MS; waited += 10) {
      sim::advanceMs(10);
      if (sim::on_refresh_tick) sim::on_refresh_tick();
      if (wait_hook_ != nullptr) wait_hook_();
    }
    ++sim::frames_shown;
    return true;
  }
  static void fill(bool black) {
    memset(sim::panel, black ? 0xFF : 0x00, sizeof(sim::panel));
  }
  static void keep(const uint8_t* frame, size_t stride) {
    for (size_t row = 0; row < HEIGHT; ++row) {
      memcpy(sim::panel + row * sim::PANEL_STRIDE, frame + row * stride,
             sim::PANEL_STRIDE);
    }
  }
  void (*wait_hook_)() = nullptr;
};
