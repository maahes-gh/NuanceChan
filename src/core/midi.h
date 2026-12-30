// The performance: notes and pedal in seconds.
#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace nuance {
struct Sound {
    double start = 0, stop = 0; // seconds
    int pitch = 0, velocity = 0;
};

// The sustain pedal is down from start to stop.
struct Press {
    double start = 0, stop = 0;
};

struct Performance {
    std::vector<Sound> sounds; // sorted by start
    std::vector<Press> pedal;
    bool hasPedal = false; // the file speaks about the pedal at all

    double length() const { return sounds.empty() ? 0 : sounds.back().start; }
};

Performance readMidi(std::span<const std::uint8_t> file);
} // namespace nuance
