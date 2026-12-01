#include "watch_flash_ring.h"

#include "watch_crc32.h"
#include "watch_flash.h"
#include "watch_watchdog.h"

namespace {

constexpr uint32_t ERASED = 0xFFFFFFFFUL;

uint32_t nextSequence(uint32_t seq) {
  ++seq;
  return (seq == 0 || seq == ERASED) ? 1U : seq;
}

}  // namespace

bool WatchFlashRing::valid(const uint8_t* record) const {
  const uint32_t seq = watchReadLe32(record);
  return seq != 0 && seq != ERASED &&
         watchReadLe32(record + record_size_ - 4) ==
             watchCrc32(record, record_size_ - 4U);
}

bool WatchFlashRing::firstSeq(uint32_t sector, uint32_t& seq) const {
  uint8_t record[MAX_RECORD_SIZE];
  // append() programs slot 0 first after an erase, and older firmware left
  // at most a one-slot gap where a write failed, so two blank slots at the
  // start mean an empty sector. Reading every slot of every empty sector
  // (about 57,000 reads for the two logs) made a start-up take seconds, and
  // with a slow clock long enough for the watchdog (2026-12-01). Only a torn
  // record sends the scan through the rest of the sector.
  bool torn = false;
  for (uint32_t i = 0; i < per_sector_; ++i) {
    // Bounded, so feeding cannot turn a fault into an endless boot.
    WatchWatchdog::feed();
    const uint32_t address = slotAddress(sector * per_sector_ + i);
    constexpr size_t prefix = sizeof(uint32_t);
    if (!flash_->read(address, record, prefix)) {
      return false;
    }
    const uint32_t candidate = watchReadLe32(record);
    if (candidate == 0 || candidate == ERASED) {
      if (i >= 1 && !torn) {
        break;
      }
      continue;
    }
    if (!flash_->read(address + prefix, record + prefix,
                      record_size_ - prefix)) {
      return false;
    }
    if (valid(record)) {
      seq = candidate;
      return true;
    }
    torn = true;
  }
  seq = ERASED;
  return true;
}

void WatchFlashRing::begin(WatchFlash& flash) {
  flash_ = nullptr;
  next_slot_ = 0;
  next_seq_ = 1;
  records_ = 0;
  sector_end_ = 0;
  if (!flash.present()) {
    return;
  }
  flash_ = &flash;
  flash.acquire();
  const bool ok = recover();
  flash.release();
  if (!ok) {
    flash_ = nullptr;  // an unknown tail must never be overwritten
  }
}

bool WatchFlashRing::recover() {
  // Old writers could leave blank sectors before live records, so check
  // every sector; an empty one costs two sequence words (see firstSeq()).
  uint32_t best_seq = 0;
  uint32_t best_sector = 0;
  uint32_t used_sectors = 0;
  for (uint32_t sector = 0; sector < sectors_; ++sector) {
    uint32_t seq;
    if (!firstSeq(sector, seq)) {
      return false;
    }
    if (seq != ERASED) {
      ++used_sectors;
      sector_end_ = sector + 1;
      if (seq > best_seq) {
        best_seq = seq;
        best_sector = sector;
      }
    }
    WatchWatchdog::feed();
  }
  return best_seq == 0 || recoverTail(best_sector, used_sectors);
}

bool WatchFlashRing::recoverTail(uint32_t sector, uint32_t used_sectors) {
  uint8_t record[MAX_RECORD_SIZE];
  uint32_t last_slot = sector * per_sector_;
  uint32_t last_seq = 0;
  uint32_t valid_slots = 0;
  for (uint32_t i = 0; i < per_sector_; ++i) {
    WatchWatchdog::feed();  // see firstSeq()
    const uint32_t slot = sector * per_sector_ + i;
    if (!flash_->read(slotAddress(slot), record, record_size_)) {
      return false;
    }
    if (valid(record)) {
      ++valid_slots;
      if (watchReadLe32(record) > last_seq) {
        last_seq = watchReadLe32(record);
      }
    }
    // A torn record can contain programmed data after an erased sequence.
    for (uint16_t j = 0; j < record_size_; ++j) {
      if (record[j] != 0xFF) {
        last_slot = slot;
        break;
      }
    }
  }
  next_slot_ = (last_slot + 1) % slots();
  next_seq_ = nextSequence(last_seq);
  records_ = (used_sectors - 1) * per_sector_ + valid_slots;
  return true;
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
  const uint32_t sector = next_slot_ / per_sector_;
  if (next_slot_ % per_sector_ == 0) {
    // Starting a sector: check whether it currently holds records before
    // erasing it so records_ stays accurate on wrap and on retry after a
    // failed slot-0 program.
    bool had_records = false;
    if (sector < sector_end_) {
      uint32_t old_seq = ERASED;
      ok = firstSeq(sector, old_seq);
      had_records = ok && old_seq != ERASED;
    }
    ok = ok && flash_->eraseSector(address);
    if (ok && had_records) {
      records_ = records_ > per_sector_ ? records_ - per_sector_ : 0;
    }
  }
  ok = ok && flash_->program(address, record, record_size_);
  flash_->release();
  if (ok) {
    if (sector >= sector_end_) {
      sector_end_ = sector + 1;
    }
    ++records_;
    next_seq_ = nextSequence(next_seq_);
    next_slot_ = (next_slot_ + 1) % slots();
  } else {
    ++write_failures_;
    // Retry the erase at a sector boundary: later slots must never be
    // written behind a missing sector header. Else skip the possibly torn
    // slot; readers and recovery tolerate the hole.
    if (next_slot_ % per_sector_ != 0) {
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
  cursor.sector = sector_end_ == sectors_ ? oldestSector() : 0;
  cursor.sectors_left = sector_end_;
  flash_->acquire();
  // Going round once, oldest first. An empty sector is skipped, and so is a
  // sector whose successor starts at or below after_seq + 1: everything in
  // it is older. The last sector of the lap is always read.
  while (cursor.sectors_left > 1) {
    uint32_t seq;
    if (!firstSeq(cursor.sector, seq)) {
      break;  // let next() read the sector from the start
    }
    bool skip = seq == ERASED;
    if (!skip) {
      uint32_t following;
      skip = firstSeq((cursor.sector + 1) % sectors_, following) &&
             following != ERASED && following > seq &&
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
    ++cursor.index;
    if (!flash_->read(slotAddress(slot), record, record_size_)) {
      continue;
    }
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
  for (uint32_t sector = 0; sector < sector_end_; ++sector) {
    WatchWatchdog::feed();
    if (!flash_->eraseSector(slotAddress(sector * per_sector_))) {
      ++write_failures_;
      flash_->release();
      begin(*flash_);  // preserve surviving records and their sequence numbers
      return erased;
    }
    ++erased;
  }
  flash_->release();
  next_slot_ = 0;
  next_seq_ = 1;
  records_ = 0;
  sector_end_ = 0;
  return erased;
}
