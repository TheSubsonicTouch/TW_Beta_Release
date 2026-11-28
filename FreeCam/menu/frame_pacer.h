#pragma once
#include <cstdint>

namespace tw {
// Schedule from the last completed Present, never catch up after a stall. Integer
// counter ticks keep the policy testable independently of Windows timer behavior.
class FramePacer {
public:
    std::uint64_t delay(std::uint64_t now, std::uint64_t frequency, unsigned fps) {
        if (!frequency || !fps || fps > frequency) { reset(); return 0; }
        const std::uint64_t period = (frequency + fps - 1) / fps;
        if (!last_ || now < last_ || now - last_ >= period) { last_ = now; return 0; }
        return period - (now - last_);
    }
    void completed(std::uint64_t now) { last_ = now; }
    void reset() { last_ = 0; }
private:
    std::uint64_t last_ = 0;
};
}
