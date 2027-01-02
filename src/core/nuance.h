// The whole way from a score and a performance to a new score.
#pragma once
#include "align.h"
#include <functional>
#include <string>
#include <vector>

namespace nuance {
struct Options {
    enum class Pedals {
        WhenPlayed, // write the pedal of the performance, keep the score's if there is none
        Always,     // switch off the score's pedal in any case
        Never       // do not touch the pedal
    };
    bool velocity = true;
    int widen = 0; // more between soft and loud, in steps up to 3
    bool tempo = true;
    Pedals pedal = Pedals::WhenPlayed;
    double tolerance = .02;     // timing scale in seconds for smoothing and placing marks, not an error bound
    bool firstTimeOnly = false; // repeats: take the first time instead of the average
    int part = -1;              // -1 for all but percussion
};

struct TempoMark {
    Fraction tick;
    double bpm = 120; // quarter notes
};

struct PedalMark {
    Fraction from, to;
    int part = 0;
};

struct MeasureReport {
    int strikes = 0, matched = 0;
    double bpm = 0, slow = 0, fast = 0;     // written tempo, 0 if never played
    double velocity = 0, soft = 0, loud = 0; // average and range
};

struct Range {
    double soft = 0, loud = 0;
};

struct Touch {
    std::vector<double> velocities; // for each sound of the performance
    Range played, written;          // without the rare extremes
};

struct Result {
    Alignment alignment;
    Touch touch;
    std::vector<int> velocities; // for each note of the score, 0 to leave it alone
    std::vector<char> spare;     // whether another voice sounds in its place
    std::vector<TempoMark> tempos;
    std::vector<PedalMark> pedals;
    bool writesPedal = false; // whether the score's pedal is switched off

    std::vector<MeasureReport> measures;
    int strikes = 0, matched = 0;
    double typicalError = 0, largestError = 0; // seconds between written and played chords
};

// Each step in a file of its own.
std::vector<char> findSpare(const Score &score, const Alignment &alignment);
Touch widen(const Performance &performance, const Alignment &alignment, int steps);
std::vector<int> fitVelocities(const Score &score, const Touch &touch, const Alignment &alignment,
                               const std::vector<char> &spare, bool firstTimeOnly);
struct TempoFit {
    std::vector<TempoMark> marks;
    std::vector<Fraction> places; // every chord ...
    std::vector<double> errors;   // ... and how far its new time is from the performance
};
TempoFit fitTempo(const Score &score, const Performance &performance, const Alignment &alignment,
                  double tolerance, bool firstTimeOnly);
std::vector<PedalMark> fitPedal(const Score &score, const Performance &performance, const Alignment &alignment,
                                int part);

Result analyse(const Score &score, const Performance &performance, const Options &options);
// Reuse a match only for the same score, performance and part.
Result interpret(const Score &score, const Performance &performance, const Options &options, Alignment alignment);
std::string write(const Score &score, const Result &result, const Options &options);
} // namespace nuance
