// The program speaks Japanese and English. Every text for the user is written in both
// languages at the place where it is used.
#pragma once
#include <atomic>
#include <stdexcept>

namespace nuance {
inline std::atomic<bool> english = false; // threads read it while the window may change it

inline const char *say(const char *japanese, const char *inEnglish) { return english ? inEnglish : japanese; }

// A message for the person using the program.
struct Problem : std::runtime_error {
    using std::runtime_error::runtime_error;
};
} // namespace nuance
