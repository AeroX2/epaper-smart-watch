#include "watch_flash_ring.h"

#include "watch_crc32.h"
#include "watch_flash.h"
#include "watch_watchdog.h"

namespace {

constexpr uint32_t ERASED = 0xFFFFFFFFUL;

}  // namespace

bool WatchFlashRing::valid(const uint8_t* record) const {
  const uint32_t seq = watchReadLe32(record);
  return seq != 0 && seq != ERASED &&
         watchReadLe32(record + record_size_ - 4) ==
             watchCrc32(record, record_size_ - 4U);
}

uint32_t WatchFlashRing::firstSeq(uint32_t sector) const {
  uint32_t seq = ERASED;
  flash_->read(slotAddress(sector * per_sector_),
               reinterpret_cast<uint8_t*>(&seq), sizeof(seq));
  return seq;
}

void WatchFlashRing::begin(WatchFlash& flash) {
  flash_ = nullptr;
  next_slot_ = 0;
  next_seq_ = 1;
  records_ = 0;
  if (!flash.present()) {
    return;
  }
  flash_ = &flash;
  flash.acquire();
  // Records are written in order, so each sector's first record has the
  // lowest sequence number in it: the newest sector is the one whose first
  // record has the highest. Then find the end of that sector.
  uint32_t best_seq = 0;
  uint32_t best_sector = 0;
  uint32_t used_sectors = 0;
  for (uint32_t sector = 0; sector < sectors_; ++sector) {
    const uint32_t seq = firstSeq(sector);
    if (seq != ERASED && seq != 0) {
      ++used_sectors;
      if (seq > best_seq) {
        best_seq = seq;
        best_sector = sector;
      }
    }
    if ((sector & 63U) == 0) {
      WatchWatchdog::feed();
    }
  }
  if (best_seq != 0) {
    uint8_t record[MAX_RECORD_SIZE];
    uint32_t last_slot = best_sector * per_sector_;
    uint32_t last_seq = best_seq;
    for (uint32_t i = 1; i < per_sector_; ++i) {
      const uint32_t slot = best_sector * per_sector_ + i;
      if (!flash.read(slotAddress(slot), record, record_size_) ||
          watchReadLe32(record) == ERASED) {
        break;
      }
      if (valid(record) && watchReadLe32(record) > last_seq) {
        last_seq = watchReadLe32(record);
      }
      last_slot = slot;
    }
    next_slot_ = (last_slot + 1) % slots();
    next_seq_ = last_seq + 1;
    // Full sectors before this one, plus this one's records (an estimate:
    // records with a bad CRC are counted too).
    records_ = (used_sectors - 1) * per_sector_ +
               (last_slot - best_sector * per_sector_ + 1);
  }
  flash.release();
}

bool WatchFlashRing::append(uint8_t* record) {
  if (flash_ == nullptr) {
    return false;
  }
  watchWriteLe32(record, next_seq_);
  watchWriteLe32(record + record_size_ - 4,
            watchCrc32(record, record_size_ - 4U));
  const uint32_t address = slotAddress(next_slot_);
  flash_->acquire();
  bool ok = true;
  bool erase_failed = false;
  if (next_slot_ % per_sector_ == 0) {
    // Starting a sector: it may hold the oldest records of a full ring.
    ok = flash_->eraseSector(address);
    erase_failed = !ok;
    if (ok && records_ >= slots() - per_sector_) {
      records_ -= per_sector_;
    }
  }
  ok = ok && flash_->program(address, record, record_size_);
  flash_->release();
  if (ok) {
    ++records_;
    ++next_seq_;
    next_slot_ = (next_slot_ + 1) % slots();
  } else {
    ++write_failures_;
    if (erase_failed) {
      // The sector is not clean: leave next_slot_ at its start so the next
      // append tries the erase again instead of writing onto old data.
    } else {
      // Skip the slot: a half-written record fails its CRC and is ignored.
      next_slot_ = (next_slot_ + 1) % slots();
    }
  }
  return ok;
}

uint32_t WatchFlashRing::oldestSector() const {
  // The sector the next record goes into holds the newest records
  // (mid-sector) or the oldest ones (at a sector boundary, before it is
  // erased).
  const uint32_t next_sector = next_slot_ / per_sector_;
  return next_slot_ % per_sector_ == 0 ? next_sector
                                       : (next_sector + 1) % sectors_;
}

void WatchFlashRing::advance(Cursor& cursor) const {
  cursor.index = 0;
  cursor.sector = (cursor.sector + 1) % sectors_;
  --cursor.sectors_left;
  WatchWatchdog::feed();
}

void WatchFlashRing::seek(Cursor& cursor, uint32_t after_seq) {
  cursor = Cursor{};
  cursor.last_seq = after_seq;
  if (flash_ == nullptr) {
    return;
  }
  cursor.sector = oldestSector();
  cursor.sectors_left = sectors_;
  flash_->acquire();
  // Going round once, oldest first. An empty sector is skipped, and so is a
  // sector whose successor starts at or below after_seq + 1: everything in
  // it is older. The last sector of the lap is always read.
  while (cursor.sectors_left > 1) {
    const uint32_t seq = firstSeq(cursor.sector);
    bool skip = seq == ERASED;
    if (!skip) {
      const uint32_t following = firstSeq((cursor.sector + 1) % sectors_);
      skip = following != ERASED && following > seq &&
             following - 1U <= after_seq;
    }
    if (!skip) {
      break;
    }
    advance(cursor);
  }
  flash_->release();
}

bool WatchFlashRing::next(Cursor& cursor, uint8_t* record) {
  if (flash_ == nullptr) {
    return false;
  }
  flash_->acquire();
  bool found = false;
  while (!found && cursor.sectors_left > 0) {
    if (cursor.index >= per_sector_) {
      advance(cursor);
      continue;
    }
    const uint32_t slot = cursor.sector * per_sector_ + cursor.index;
    if (!flash_->read(slotAddress(slot), record, record_size_) ||
        watchReadLe32(record) == ERASED) {
      advance(cursor);  // the rest of this sector is empty
      continue;
    }
    ++cursor.index;
    const uint32_t seq = watchReadLe32(record);
    if (valid(record) && seq > cursor.last_seq) {
      cursor.last_seq = seq;
      found = true;
    }
  }
  flash_->release();
  return found;
}

uint32_t WatchFlashRing::forEach(
    void (*visit)(const uint8_t* record, void* context), void* context) {
  if (flash_ == nullptr) {
    return 0;
  }
  Cursor cursor;
  seek(cursor, 0);
  uint32_t count = 0;
  uint8_t record[MAX_RECORD_SIZE];
  flash_->acquire();
  while (next(cursor, record)) {
    visit(record, context);
    ++count;
  }
  flash_->release();
  return count;
}

void WatchFlashRing::hold() {
  if (flash_ != nullptr) {
    flash_->acquire();
  }
}

void WatchFlashRing::unhold() {
  if (flash_ != nullptr) {
    flash_->release();
  }
}

uint32_t WatchFlashRing::clear() {
  if (flash_ == nullptr) {
    return 0;
  }
  flash_->acquire();
  uint32_t erased = 0;
  for (uint32_t sector = 0; sector < sectors_; ++sector) {
    WatchWatchdog::feed();
    if (firstSeq(sector) != ERASED &&
        flash_->eraseSector(slotAddress(sector * per_sector_))) {
      ++erased;
    }
  }
  flash_->release();
  next_slot_ = 0;
  next_seq_ = 1;
  records_ = 0;
  return erased;
}
