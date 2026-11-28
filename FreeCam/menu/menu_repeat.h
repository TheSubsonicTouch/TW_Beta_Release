#pragma once
#include <cstdint>

namespace tw {
// One event on the press, then bounded repeat based on monotonic milliseconds.
// It emits at most one event per frame, even after a hitch; never repeats actions.
class MenuKeyRepeat {
public:
    bool update(bool down, std::uint64_t now) {
        if (!down) { reset(); return false; }
        if (!held_) { held_ = true; next_ = now + 350; return true; }
        if (now < next_) return false;
        next_ = now + 70;
        return true;
    }
    void reset() { held_ = false; next_ = 0; }
private:
    bool held_ = false;
    std::uint64_t next_ = 0;
};
}
