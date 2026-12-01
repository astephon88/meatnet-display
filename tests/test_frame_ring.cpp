#include "doctest.h"
#include "frame_ring.h"

using core::Bytes;
using core::FrameRing;

TEST_CASE("frame ring: order, masks, wrap-around and dropping the oldest")
{
    FrameRing q(40);                            // room for 2 frames of 12 (6 + 12 bytes each)
    Bytes f;
    uint32_t mask = 0;
    CHECK(q.empty());
    CHECK(q.push("aaaaaaaaaaaa", 0x4) == 0);
    CHECK(q.push("bbbbbbbbbbbb", 0x6) == 0);
    CHECK(q.size() == 2);
    CHECK(q.push("cccccccccccc", 0x1) == 1);    // full: "a" goes
    q.front(f, mask);
    CHECK(f == "bbbbbbbbbbbb");
    CHECK(mask == 0x6);
    q.set_front_mask(0x2);
    q.front(f, mask);
    CHECK(mask == 0x2);
    q.pop();
    q.front(f, mask);                           // "c" was written across the end of the block
    CHECK(f == "cccccccccccc");
    CHECK(mask == 0x1);
    CHECK(q.push("dd", 0x8) == 0);
    q.pop();
    q.front(f, mask);
    CHECK(f == "dd");
    q.pop();
    CHECK(q.empty());

    CHECK(q.push(Bytes(64, 'x'), 1) == 1);      // bigger than the block: dropped itself
    CHECK(q.empty());
    for (int i = 0; i < 100; i++) q.push(Bytes(1 + i % 20, char('a' + i % 26)), 1);
    while (!q.empty()) {                        // still whole frames after many wraps
        q.front(f, mask);
        CHECK(f == Bytes(f.size(), f[0]));
        q.pop();
    }
}

TEST_CASE("frame ring: walking the queue and changing masks on the way")
{
    FrameRing q(48);
    Bytes f;
    uint32_t mask = 0;
    q.push("aaaa", 0x3);
    q.push("bbbbbbbbbbbb", 0x1);
    q.pop();                                    // move the head so the walk wraps
    q.push("cccccccc", 0x2);
    q.push("dddd", 0x3);
    std::string seen;
    for (auto c = q.walk(); q.next(c, f, mask);) {
        seen += f.substr(0, 1);
        if (mask & 0x1) q.set_mask(c, mask & ~0x1u);
    }
    CHECK(seen == "bcd");
    q.front(f, mask);
    CHECK(f == "bbbbbbbbbbbb");
    CHECK(mask == 0);
    q.pop();
    q.front(f, mask);
    CHECK(mask == 0x2);
    q.pop();
    q.front(f, mask);
    CHECK(f == "dddd");
    CHECK(mask == 0x2);
    q.pop();
    CHECK(q.empty());
}
