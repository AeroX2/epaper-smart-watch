#include "watch_log_transfer.h"

#include <stdio.h>
#include <string.h>

WatchLogTransfer::WatchLogTransfer(WatchBle& ble, WatchFlashRing& power,
                                   WatchFlashRing& climate)
    : ble_(ble), power_(power), climate_(climate) {}

void WatchLogTransfer::begin(uint8_t log, uint32_t after_seq,
                             uint16_t packet_bytes, bool busy, Print& out) {
  active_ = false;
  waiting_ = false;
  final_pending_ = false;
  WatchFlashRing& ring = log == LOG_CLIMATE ? climate_ : power_;
  if (busy) {
    ble_.send("LOG_STATE|ERROR|BUSY");
    return;
  }
  if (!ring.available()) {
    ble_.send("LOG_STATE|ERROR|NOLOG");
    return;
  }
  if (!ble_.logSubscribed()) {
    ble_.send("LOG_STATE|ERROR|SUBSCRIBE");
    return;
  }
  if (packet_bytes < WatchBle::LOG_PACKET_MIN) {
    packet_bytes = WatchBle::LOG_PACKET_MIN;
  } else if (packet_bytes > WatchBle::LOG_PACKET_MAX) {
    packet_bytes = WatchBle::LOG_PACKET_MAX;
  }

  ring_ = &ring;
  ring.seek(cursor_, after_seq);
  packet_bytes_ = packet_bytes;
  packet_counter_ = 0;
  records_sent_ = 0;
  records_done_ = false;
  record_offset_ = 0;
  record_length_ = 0;
  packet_length_ = 0;
  progress_ms_ = millis();

  // Records still to come, for the phone's progress bar: an upper bound,
  // since records() also counts any with a bad CRC.
  const uint32_t newest = ring.nextSeq() - 1;
  uint32_t estimate = newest > after_seq ? newest - after_seq : 0;
  if (estimate > ring.records()) {
    estimate = ring.records();
  }
  if (!ble_.sendf("LOG_STATE|START|%s|%u|%lu|%lu",
                  log == LOG_CLIMATE ? "CLIMATE" : "POWER",
                  static_cast<unsigned>(ring.recordSize()),
                  static_cast<unsigned long>(estimate),
                  static_cast<unsigned long>(newest))) {
    return;  // the phone's request times out and it asks again
  }
  active_ = true;
  out.print(log == LOG_CLIMATE ? F("Climate") : F("Power"));
  out.print(F(" log download: about "));
  out.print(estimate);
  out.print(F(" records after #"));
  out.println(after_seq);
}

void WatchLogTransfer::abort(Print& out) {
  waiting_ = false;
  if (active_) {
    active_ = false;
    final_pending_ = false;
    out.println(F("Log download cancelled."));
  }
}

void WatchLogTransfer::onDisconnect() {
  active_ = false;
  waiting_ = false;
  final_pending_ = false;
}

void WatchLogTransfer::service(Print& out) {
  if (!active_) {
    return;
  }
  if (!ble_.connected()) {
    onDisconnect();
    return;
  }
  if (final_pending_) {
    if (millis() - progress_ms_ >= STALL_MS) {
      onDisconnect();  // the phone times out and asks again
    } else {
      sendFinal();
    }
    return;
  }
  if (millis() - progress_ms_ >= STALL_MS) {
    fail("LINK", out);
    return;
  }
  // Text messages first: the phone must see START before the data, and END
  // after it, and ACKs must not wait behind a long transfer.
  if (!ble_.outboundIdle()) {
    waiting_ = false;
    return;
  }
  if (!ble_.logSubscribed()) {
    fail("SUBSCRIBE", out);
    return;
  }
  ring_->hold();  // one flash wake for the pass, not one per record
  sendPackets(out);
  ring_->unhold();
}

void WatchLogTransfer::sendPackets(Print& out) {
  const uint32_t started = millis();
  waiting_ = false;
  for (uint8_t i = 0; i < PACKETS_PER_PASS && millis() - started < PASS_MS;
       ++i) {
    if (packet_length_ == 0 && !fillPacket()) {
      finish(out);
      return;
    }
    const size_t sent = ble_.sendLogPacket(packet_, packet_length_);
    if (sent == 0) {
      waiting_ = true;  // no controller buffer: try again on the next pass
      return;
    }
    if (sent < packet_length_) {
      fail("MTU", out);  // cut short by the ATT MTU: the stream is broken
      return;
    }
    packet_length_ = 0;
    ++packet_counter_;
    progress_ms_ = millis();
  }
}

bool WatchLogTransfer::fillPacket() {
  packet_[0] = packet_counter_;
  uint16_t used = HEADER_BYTES;
  while (used < packet_bytes_) {
    if (record_offset_ >= record_length_) {
      if (records_done_ || !ring_->next(cursor_, record_)) {
        records_done_ = true;
        break;
      }
      record_length_ = ring_->recordSize();
      record_offset_ = 0;
      ++records_sent_;
    }
    const uint16_t room = packet_bytes_ - used;
    const uint16_t left = record_length_ - record_offset_;
    const uint16_t take = room < left ? room : left;
    memcpy(packet_ + used, record_ + record_offset_, take);
    used += take;
    record_offset_ += take;
  }
  if (used == HEADER_BYTES) {
    return false;
  }
  packet_length_ = used;
  return true;
}

void WatchLogTransfer::finish(Print& out) {
  snprintf(final_, sizeof(final_), "LOG_STATE|END|%lu|%lu",
           static_cast<unsigned long>(records_sent_),
           static_cast<unsigned long>(cursor_.last_seq));
  final_pending_ = true;
  progress_ms_ = millis();
  sendFinal();
  out.print(F("Log download: sent "));
  out.print(records_sent_);
  out.println(F(" records."));
}

void WatchLogTransfer::fail(const char* reason, Print& out) {
  waiting_ = false;
  snprintf(final_, sizeof(final_), "LOG_STATE|ERROR|%s", reason);
  final_pending_ = true;
  progress_ms_ = millis();
  sendFinal();
  out.print(F("[WARN] Log download stopped: "));
  out.println(reason);
}

void WatchLogTransfer::sendFinal() {
  if (ble_.send(final_)) {
    final_pending_ = false;
    active_ = false;
  }
}
