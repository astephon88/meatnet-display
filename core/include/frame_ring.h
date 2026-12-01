// A queue of frames in one fixed block of memory, for the notify queue to the
// phones: a burst (a node reconnecting, a log read) can't take more heap than
// the block, and when it is full the oldest frames go. Each frame carries a
// bit mask of the connections still to receive it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "protocol.h"

namespace core {

using protocol::Bytes;

class FrameRing {
public:
    explicit FrameRing(size_t bytes) : buf_(bytes) {}

    // Queues a copy; drops the oldest frames to make room. Returns how many
    // were dropped. A frame bigger than the whole block is dropped itself.
    size_t push(const Bytes &frame, uint32_t mask);
    bool empty() const { return count_ == 0; }
    size_t size() const { return count_; }
    // The oldest frame and its mask (empty() must be false).
    void front(Bytes &frame, uint32_t &mask) const;
    void set_front_mask(uint32_t mask);
    void pop();

    // Walking the queue from the oldest frame, e.g. to pack several frames
    // for one connection into one notification:
    //     for (auto c = ring.walk(); ring.next(c, frame, mask);) ... ring.set_mask(c, m);
    struct Cursor {
        size_t at, left, cur = 0;
    };
    Cursor walk() const { return {head_, count_}; }
    bool next(Cursor &c, Bytes &frame, uint32_t &mask) const;
    void set_mask(const Cursor &c, uint32_t mask) { put(c.cur + 2, &mask, sizeof(mask)); }
    void clear() { head_ = used_ = count_ = 0; }

private:
    static constexpr size_t kHeader = 6;    // 2-byte length, 4-byte mask
    void put(size_t at, const void *src, size_t n);
    void get(size_t at, void *dst, size_t n) const;
    size_t front_len() const { return len_at(head_); }
    size_t len_at(size_t at) const;

    std::vector<char> buf_;
    size_t head_ = 0, used_ = 0, count_ = 0;
};

}  // namespace core
