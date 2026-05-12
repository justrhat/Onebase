#include "onebase/buffer/lru_k_replacer.h"
#include "onebase/common/exception.h"

#include <optional>

namespace onebase {

LRUKReplacer::LRUKReplacer(size_t num_frames, size_t k)
    : max_frames_(num_frames), k_(k) {}

auto LRUKReplacer::Evict(frame_id_t *frame_id) -> bool {
  std::scoped_lock lock(latch_);

  bool have_inf = false;
  for (const auto &kv : entries_) {
    const auto &ent = kv.second;
    if (!ent.is_evictable_) {
      continue;
    }
    if (ent.history_.size() < k_) {
      have_inf = true;
      break;
    }
  }

  std::optional<frame_id_t> best;
  if (have_inf) {
    size_t best_first = 0;
    for (const auto &[fid, ent] : entries_) {
      if (!ent.is_evictable_) {
        continue;
      }
      if (ent.history_.size() >= k_) {
        continue;
      }
      const size_t first = ent.history_.front();
      if (!best.has_value() || first < best_first || (first == best_first && fid < *best)) {
        best = fid;
        best_first = first;
      }
    }
  } else {
    size_t best_kdist = 0;
    for (const auto &[fid, ent] : entries_) {
      if (!ent.is_evictable_) {
        continue;
      }
      if (ent.history_.size() < k_) {
        continue;
      }
      const size_t kdist = current_timestamp_ - ent.history_.front();
      if (!best.has_value() || kdist > best_kdist || (kdist == best_kdist && fid < *best)) {
        best = fid;
        best_kdist = kdist;
      }
    }
  }

  if (!best.has_value()) {
    return false;
  }

  *frame_id = *best;
  entries_.erase(*best);
  curr_size_--;
  return true;
}

void LRUKReplacer::RecordAccess(frame_id_t frame_id) {
  std::scoped_lock lock(latch_);

  auto &entry = entries_[frame_id];
  entry.history_.push_back(current_timestamp_);
  if (entry.history_.size() > k_) {
    entry.history_.pop_front();
  }
  current_timestamp_++;
}

void LRUKReplacer::SetEvictable(frame_id_t frame_id, bool set_evictable) {
  std::scoped_lock lock(latch_);

  const auto it = entries_.find(frame_id);
  if (it == entries_.end()) {
    return;
  }

  auto &entry = it->second;
  if (entry.is_evictable_ == set_evictable) {
    return;
  }
  entry.is_evictable_ = set_evictable;
  if (set_evictable) {
    curr_size_++;
  } else {
    curr_size_--;
  }
}

void LRUKReplacer::Remove(frame_id_t frame_id) {
  std::scoped_lock lock(latch_);

  const auto it = entries_.find(frame_id);
  if (it == entries_.end()) {
    return;
  }
  if (!it->second.is_evictable_) {
    throw OneBaseException("LRUKReplacer::Remove called on a non-evictable frame", ExceptionType::INVALID);
  }
  curr_size_--;
  entries_.erase(it);
}

auto LRUKReplacer::Size() const -> size_t {
  return curr_size_;
}

}  // namespace onebase
