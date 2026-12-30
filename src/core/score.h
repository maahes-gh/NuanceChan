// What the matching needs to know about a MuseScore file.
#pragma once
#include "fraction.h"
#include "xml.h"
#include <array>
#include <set>
#include <string>
#include <vector>

namespace nuance {
// How a chord sounds relative to the place where it is written.
enum class Attack {
    Plain,
    Rolled,      // an arpeggio starts on the beat and then climbs
    GraceBefore, // small notes on the beat, in front of the main chord
    Delayed,     // the main chord that waits for its small notes
    GraceAfter   // small notes at the end of the main chord
};

struct Note {
    int element = -1;  // <Note> in the document
    int pitch = 0;     // as it sounds, with ottavas
    int part = 0, staff = 0, voice = 0;
    int measure = 0;
    Fraction tick;     // written position, from the start of the score
    Fraction length;   // written length including ties
    Attack attack = Attack::Plain;
    int rank = 0;      // order inside an arpeggio or a group of small notes
    bool tied = false; // continues the note before it and does not sound again
    bool silent = false;
    int tieStart = -1; // for a tied note: the note that sounds
};

// A place in the file in front of a chord or rest where a symbol can be written.
struct Anchor {
    Fraction tick;
    std::size_t offset = 0;
};

struct Volta {
    int first = 0, last = 0; // measures
    std::set<int> endings;
    bool open = false;
};

struct Jump {
    std::string to, until, continueAt;
    bool playRepeats = false;
};

struct Marker {
    std::string label;
    bool right = false;
};

struct Measure {
    int number = 1; // as it is printed: pickups and new sections change the count
    Fraction tick, length;
    Fraction beat{1, 4};
    bool repeatStart = false;
    int repeatEnd = 0; // how often the passage is played, 0 without a repeat
    bool sectionEnd = false;
    std::vector<Jump> jumps;
    std::vector<Marker> markers;
    std::vector<std::vector<Anchor>> anchors; // for each part, first staff and voice
};

struct Part {
    std::string name;
    int firstStaff = 0, staves = 0;
    bool drums = false;
};

// Something that shapes the playback and can be switched off.
struct Symbol {
    enum Kind { Dynamics, Tempo, Fermata, Pedal, Pause } kind;
    int element = -1;
    int part = 0;
};

// Marks of an earlier run, to be taken out again: [begin, end) in the file.
struct Leftover {
    std::size_t begin = 0, end = 0;
    bool pedal = false;
};

struct Score {
    explicit Score(std::string mscx);

    Document document;
    std::vector<Part> parts;
    std::vector<Measure> measures;
    std::vector<Volta> voltas;
    std::vector<Note> notes;
    std::vector<Symbol> symbols;
    std::vector<Leftover> leftovers;
    bool swing = false; // the score shifts notes by itself

    Fraction end() const { return measures.back().tick + measures.back().length; }
    int measureAt(Fraction tick) const;
};

// The colour that marks what this program has written. The marks are invisible.
inline constexpr std::array<int, 3> markColor{223, 183, 102};

// The measures in the order in which MuseScore plays them.
std::vector<int> playOrder(const Score &score);
} // namespace nuance
