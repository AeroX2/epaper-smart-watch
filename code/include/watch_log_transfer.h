#pragma once

#include <Arduino.h>

#include "watch_ble.h"
#include "watch_flash_ring.h"

// Sends the power log or the climate log to the phone when it asks
// (PROTOCOL.md "Log download"). The records go out as they are stored in
// the external flash, as one byte stream across notifications on the log
// data characteristic, each notification starting with a packet counter.
//
// Runs from the main loop only: service() sends a few packets per pass, so
// buttons, the display and the minute log records keep working meanwhile.
class WatchLogTransfer {
 public:
  static constexpr uint8_t LOG_POWER = 0;
  static constexpr uint8_t LOG_CLIMATE = 1;

  WatchLogTransfer(WatchBle& ble, WatchFlashRing& power,
                   WatchFlashRing& climate);

  // LOG_BEGIN. busy: a firmware update is running, so nothing is sent.
  // A new request replaces a running transfer.
  void begin(uint8_t log, uint32_t after_seq, uint16_t packet_bytes,
             bool busy, Print& out);
  // LOG_ABORT, or a firmware update starting. No reply beyond the ACK.
  void abort(Print& out);
  // The link dropped: forget the transfer.
  void onDisconnect();
  // Sends the next packets. Call on every loop pass.
  void service(Print& out);
  bool active() const { return active_; }
  // The last pass could not send: the controller had no buffer free.
  bool waiting() const { return waiting_; }

 private:
  static constexpr uint8_t HEADER_BYTES = 1;
  // Per loop pass: at most this many packets, and no new packet after this
  // long (each send can wait for the controller to free a buffer).
  static constexpr uint8_t PACKETS_PER_PASS = 8;
  static constexpr uint32_t PASS_MS = 30;
  // Given up when nothing could be sent for this long while connected.
  static constexpr uint32_t STALL_MS = 10000;

  // Fills packet_ with the next records; false when there is nothing left.
  bool fillPacket();
  void sendPackets(Print& out);
  void finish(Print& out);
  void fail(const char* reason, Print& out);
  // Queues final_ (END or ERROR); the transfer stays active until it is.
  void sendFinal();

  WatchBle& ble_;
  WatchFlashRing& power_;
  WatchFlashRing& climate_;

  bool active_ = false;
  bool waiting_ = false;
  WatchFlashRing* ring_ = nullptr;
  WatchFlashRing::Cursor cursor_{};
  uint16_t packet_bytes_ = 0;
  uint8_t packet_counter_ = 0;
  uint32_t records_sent_ = 0;
  bool records_done_ = false;
  uint32_t progress_ms_ = 0;  // start, or the last packet that went out
  // The last message, waiting for room in the outbound queue.
  bool final_pending_ = false;
  char final_[40]{};

  // Record being split across packets.
  uint8_t record_[WatchFlashRing::MAX_RECORD_SIZE]{};
  uint16_t record_offset_ = 0;
  uint16_t record_length_ = 0;

  uint8_t packet_[WatchBle::LOG_PACKET_MAX]{};
  uint16_t packet_length_ = 0;
};
