// Builds scores and performances for the tests and the pictures of the README.
// The music is made up here and belongs to nobody else.
#pragma once
#include "core/align.h"
#include <cstdint>
#include <random>
#include <string>
#include <vector>

// A measure is written as one text for each voice, the staves one after the other:
//   "60,64,67/4 r/8 62/8. 64/16"   chords, rests, a dotted eighth
//   "60/2~ ~60/2"                  a tie
//   "3:2[ 60/8 62/8 64/8 ]"        a triplet
//   "<Dynamic>...</Dynamic>"       anything else goes straight into the file
struct Bar {
    std::vector<std::string> staves; // voices of one staff are separated by '|'
    std::string frame;               // <startRepeat/>, <endRepeat>, <Jump>, <Marker>, ...
    std::string length;              // only for a measure with a length of its own
};

std::string buildScore(const std::vector<Bar> &bars, const std::string &version = "4.70",
                       const std::string &title = "Test");

struct Played {
    double start, stop;
    int pitch, velocity;
};
std::vector<std::uint8_t> buildMidi(std::vector<Played> notes, const std::vector<nuance::Press> &pedal = {});

// The piece in the pictures: 32 bars with everything that this program deals with.
std::vector<Bar> samplePiece();

// The score played by a machine: every note exactly where it is written.
nuance::Alignment planOf(const nuance::Score &score);

// A player who breathes, spreads chords, misses keys and hits wrong ones.
struct Player {
    unsigned seed = 1;
    double beat = .5;      // seconds
    double rubato = .12;   // share of the tempo
    double spread = .012;  // seconds between the keys of a chord
    double missing = 0, wrong = 0;
    bool pedal = false;
};
struct Recording {
    std::vector<Played> notes;
    std::vector<nuance::Press> pedal;
    std::vector<int> strikeOf; // for each note: the strike it belongs to, or -1
};
Recording perform(const nuance::Score &score, const nuance::Alignment &plan, const Player &player);
