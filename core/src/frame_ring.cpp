#include "frame_ring.h"

#include <algorithm>
#include <cstring>

namespace core {

void FrameRing::put(size_t at, const void *src, size_t n)
{
    at %= buf_.size();
    size_t first = std::min(n, buf_.size() - at);
    memcpy(&buf_[at], src, first);
    memcpy(&buf_[0], static_cast<const char *>(src) + first, n - first);
}

void FrameRing::get(size_t at, void *dst, size_t n) const
{
    at %= buf_.size();
    size_t first = std::min(n, buf_.size() - at);
    memcpy(dst, &buf_[at], first);
    memcpy(static_cast<char *>(dst) + first, &buf_[0], n - first);
}

size_t FrameRing::len_at(size_t at) const
{
    uint16_t len;
    get(at, &len, sizeof(len));
    return len;
}

bool FrameRing::next(Cursor &c, Bytes &frame, uint32_t &mask) const
{
    if (!c.left) return false;
    size_t len = len_at(c.at);
    get(c.at + 2, &mask, sizeof(mask));
    frame.resize(len);
    if (len) get(c.at + kHeader, &frame[0], len);
    c.cur = c.at;
    c.at = (c.at + kHeader + len) % buf_.size();
    c.left--;
    return true;
}

size_t FrameRing::push(const Bytes &frame, uint32_t mask)
{
    size_t need = kHeader + frame.size();
    if (need > buf_.size() || frame.size() > 0xffff) return 1;
    size_t dropped = 0;
    while (buf_.size() - used_ < need) {
        pop();
        dropped++;
    }
    size_t tail = head_ + used_;
    uint16_t len = static_cast<uint16_t>(frame.size());
    put(tail, &len, sizeof(len));
    put(tail + 2, &mask, sizeof(mask));
    put(tail + kHeader, frame.data(), frame.size());
    used_ += need;
    count_++;
    return dropped;
}

void FrameRing::front(Bytes &frame, uint32_t &mask) const
{
    size_t len = front_len();
    get(head_ + 2, &mask, sizeof(mask));
    frame.resize(len);
    get(head_ + kHeader, &frame[0], len);
}

void FrameRing::set_front_mask(uint32_t mask) { put(head_ + 2, &mask, sizeof(mask)); }

void FrameRing::pop()
{
    if (!count_) return;
    size_t n = kHeader + front_len();
    head_ = (head_ + n) % buf_.size();
    used_ -= n;
    if (--count_ == 0) head_ = used_ = 0;
}

}  // namespace core
