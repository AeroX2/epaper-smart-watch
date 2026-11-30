#pragma once

#include <Arduino.h>

class WatchFlash;

// A ring of fixed-size records in one region of the external flash, used by
// the power log and the climate log. Every record starts with a uint32
// sequence number (1, 2, 3...; 0 and 0xFFFFFFFF are never written) and ends
// with a CRC-32 of the bytes before it. Records are found again after a
// reset by their sequence numbers, so nothing else is stored. The oldest
// 4 KiB sector is erased when the ring wraps.
class WatchFlashRing {
 public:
  static constexpr uint32_t SECTOR_SIZE = 4096;
  static constexpr uint16_t MAX_RECORD_SIZE = 64;

  // region_start and region_size are whole sectors; record_size divides a
  // sector and is at most MAX_RECORD_SIZE.
  constexpr WatchFlashRing(uint32_t region_start, uint32_t region_size,
                           uint16_t record_size)
      : start_(region_start),
        sectors_(region_size / SECTOR_SIZE),
        record_size_(record_size),
        per_sector_(SECTOR_SIZE / record_size) {}

  // Finds the newest record. Without a working flash the ring stays off.
  void begin(WatchFlash& flash);
  bool available() const { return flash_ != nullptr; }

  // Fills in the sequence number and CRC, then writes the record.
  bool append(uint8_t* record);

  // A reading position, so records can be read a few at a time between
  // other work (sending them to the phone). Records appended meanwhile are
  // still reached if the cursor has not passed their slot yet.
  struct Cursor {
    uint32_t sector = 0;        // ring sector being read
    uint16_t index = 0;         // record within it
    uint32_t sectors_left = 0;  // sectors still to read, this one included
    uint32_t last_seq = 0;      // only records newer than this are returned
  };

  // Places cursor at the oldest record whose sequence number is above
  // after_seq (0 = from the oldest record). Skips whole sectors without
  // reading their records.
  void seek(Cursor& cursor, uint32_t after_seq);
  // Copies the next valid record into record (record_size bytes) and
  // returns true, or returns false at the end. Feeds the watchdog.
  bool next(Cursor& cursor, uint8_t* record);

  // Calls visit(record, context) for every valid record, oldest first, and
  // returns how many there were. Feeds the watchdog as it goes.
  uint32_t forEach(void (*visit)(const uint8_t* record, void* context),
                   void* context);

  // Keeps the flash chip awake across several next() calls (each would
  // otherwise wake it and put it back to sleep). Calls nest.
  void hold();
  void unhold();

  // Erases every sector that holds records; returns how many.
  uint32_t clear();

  uint16_t recordSize() const { return record_size_; }
  uint32_t slots() const { return sectors_ * per_sector_; }
  uint32_t records() const { return records_; }
  uint32_t nextSeq() const { return next_seq_; }
  uint32_t writeFailures() const { return write_failures_; }

 private:
  uint32_t slotAddress(uint32_t slot) const {
    return start_ + slot * record_size_;
  }
  bool firstSeq(uint32_t sector, uint32_t& seq) const;
  bool recover();
  bool recoverTail(uint32_t sector, uint32_t used_sectors);
  bool valid(const uint8_t* record) const;
  // The sector holding the oldest records: where a full lap starts.
  uint32_t oldestSector() const;
  void advance(Cursor& cursor) const;

  const uint32_t start_;
  const uint32_t sectors_;
  const uint16_t record_size_;
  const uint16_t per_sector_;
  WatchFlash* flash_ = nullptr;
  uint32_t next_slot_ = 0;  // where the next record goes
  uint32_t next_seq_ = 1;
  uint32_t sector_end_ = 0;  // one past the highest occupied sector
  uint32_t records_ = 0;    // valid records found at begin + appended
  uint32_t write_failures_ = 0;
};
