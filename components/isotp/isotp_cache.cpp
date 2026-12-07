#include "isotp_cache.h"

namespace isotp_tp {

const CacheSlot *ResponseCache::find(uint32_t tx_id, uint32_t rx_id, const std::vector<uint8_t> &request,
                                     uint32_t now_ms, uint32_t max_age_ms) const {
  if (max_age_ms == 0) {
    return nullptr;
  }
  for (const auto &slot : this->slots_) {
    if (!slot.used || slot.tx_id != tx_id || slot.rx_id != rx_id || slot.request != request) {
      continue;
    }
    if (static_cast<uint32_t>(now_ms - slot.stored_at_ms) < max_age_ms) {
      return &slot;
    }
    return nullptr;  // the only matching entry is stale
  }
  return nullptr;
}

void ResponseCache::store(uint32_t tx_id, uint32_t rx_id, const std::vector<uint8_t> &request, bool ok,
                          const std::vector<uint8_t> &payload, uint32_t now_ms) {
  CacheSlot *target = nullptr;
  for (auto &slot : this->slots_) {
    if (!slot.used) {
      target = &slot;
      break;
    }
    if (slot.tx_id == tx_id && slot.rx_id == rx_id && slot.request == request) {
      target = &slot;
      break;
    }
  }
  if (target == nullptr) {
    // All slots taken: drop the entry that has been sitting there longest.
    target = &this->slots_[0];
    for (auto &slot : this->slots_) {
      if (static_cast<int32_t>(now_ms - slot.stored_at_ms) > static_cast<int32_t>(now_ms - target->stored_at_ms)) {
        target = &slot;
      }
    }
  }
  target->used = true;
  target->ok = ok;
  target->tx_id = tx_id;
  target->rx_id = rx_id;
  target->request = request;
  target->payload = payload;
  target->stored_at_ms = now_ms;
}

}  // namespace isotp_tp
