// NimBLE's small packet buffers (msys_1): every frame the unit sends fits
// one, and NimBLE doesn't fall back to the larger pool when they run out, so
// this count, not os_msys_num_free(), says whether a send can succeed.
#pragma once

namespace radio {

int small_bufs_free();

}  // namespace radio
