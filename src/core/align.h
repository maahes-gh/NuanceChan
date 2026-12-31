// Finds for every note of the score the sound of the performance that belongs to it.
#pragma once
#include "midi.h"
#include "score.h"
#include <vector>

namespace nuance {
// One key that goes down at one moment while the score is played through.
struct Strike {
    Fraction at;            // from the start of the playback, with repeats
    int pitch = 0;
    int turn = 0;           // index into Alignment::order
    Attack attack = Attack::Plain;
    int rank = 0;
    std::vector<int> notes; // more than one when voices share a key
    int sound = -1;         // index into Performance::sounds
};

// All that starts together at one place of the score.
struct Onset {
    Fraction at;
    int turn = 0;
    int first = 0, last = 0; // strikes [first, last)
    double time = 0;         // seconds in the performance
    double early = 0, late = 0; // the first and the last note of the chord
    int support = 0;         // how many notes speak for the time
    bool heard = false;      // time comes from matched notes
    bool apart = false;      // a rest, a cut or other music lies between this and the heard place before
};

struct Alignment {
    std::vector<int> order;       // measures as they are played
    std::vector<Fraction> starts; // where each of them begins, and the end of the last
    std::vector<Strike> strikes;  // sorted by place, then pitch
    std::vector<Onset> onsets;

    // Seconds in the performance for a place in the playback.
    double timeAt(Fraction at) const;
    int matched() const;
};

// part: only this part of the score, or -1 for all but percussion.
Alignment align(const Score &score, const Performance &performance, int part = -1);
} // namespace nuance
