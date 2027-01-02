// Checks of the core. Each one stands for a promise in the documents.
#include "core/nuance.h"
#include "piece.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <map>
#include <set>

using namespace nuance;
using std::size_t;

namespace {
int failures = 0;
std::string current;

#define CHECK(condition) check(condition, #condition, __LINE__)
bool check(bool ok, const char *what, int line) {
    if (!ok) {
        ++failures;
        std::cerr << current << ": line " << line << ": " << what << "\n";
    }
    return ok;
}
template <class F> std::string problemOf(F f) {
    try {
        f();
    } catch (const Problem &p) {
        return p.what();
    }
    return {};
}

Bar whole(int pitch, std::string frame = {}) {
    return {{std::to_string(pitch) + "/1"}, std::move(frame), {}};
}
Performance load(const Recording &r) { return readMidi(buildMidi(r.notes, r.pedal)); }

std::string orderOf(const std::vector<Bar> &bars) {
    std::string out;
    for (int m : playOrder(Score(buildScore(bars))))
        out += (out.empty() ? "" : " ") + std::to_string(m + 1);
    return out;
}

std::string volta(const std::string &endings, int length = 1, bool open = false) {
    return "<Spanner type=\"Volta\"><Volta>" + std::string(open ? "" : "<endHookType>1</endHookType>") + "<endings>" +
           endings + "</endings></Volta><next><location><measures>" + std::to_string(length) +
           "</measures></location></next></Spanner> ";
}
std::string jump(const std::string &to, const std::string &until, const std::string &then) {
    return "<Jump><jumpTo>" + to + "</jumpTo><playUntil>" + until + "</playUntil><continueAt>" + then +
           "</continueAt></Jump>";
}
std::string label(const std::string &name) { return "<Marker><label>" + name + "</label></Marker>"; }

void fractions() {
    CHECK((Fraction{1, 3} + Fraction{1, 6} == Fraction{1, 2}));
    CHECK((Fraction{-2, -4} == Fraction{1, 2}));
    CHECK((Fraction{1, 3} < Fraction{1, 2}));
    CHECK((Fraction::parse("-3/8") == Fraction{-3, 8}));
    CHECK((Fraction{3, 4} * Fraction{2, 3} == Fraction{1, 2}));
    CHECK((Fraction{3, 8}.beats() == 1.5));
}

void xml() {
    const Document d("<?xml version=\"1.0\"?><!-- <x> --><a k=\"1 &gt; 0\"><b/> <c>t &amp; u</c><b>2</b></a>");
    CHECK(d[0].name == "a");
    CHECK(d.attribute(0, "k") == "1 > 0");
    CHECK(d.content(0, "c") == "t & u");
    int count = 0;
    for ([[maybe_unused]] int c : d.children(0))
        ++count;
    CHECK(count == 3);
    CHECK(!problemOf([] { Document("<a><b></a>"); }).empty());
    CHECK(!problemOf([] { Document("no xml"); }).empty());
    CHECK(!problemOf([] { Document("<a"); }).empty());
    Edits e;
    e.replace(2, 3, "X");
    e.insert(0, "1");
    e.insert(0, "2");
    CHECK(e.apply("abcd") == "12abXd");
}

void midi() {
    // Running status, a tempo change, a system message and a note without its end.
    const std::vector<std::uint8_t> file{
        'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 1, 0, 96, 'M', 'T', 'r', 'k', 0, 0, 0, 41,
        0, 0xf0, 2, 1, 0xf7, 0, 0x90, 60, 100, 96, 60, 0, 0, 0xff, 0x51, 3, 0x0f, 0x42, 0x40, 96, 0x90, 62, 90,
        0, 0xb0, 64, 127, 96, 64, 0, 0, 0x99, 36, 100, 0, 0xff, 0x2f, 0, 0, 0, 0};
    const auto p = readMidi(file);
    CHECK(p.sounds.size() == 2); // percussion does not count
    CHECK(p.sounds[0].start == 0 && std::abs(p.sounds[0].stop - .5) < 1e-9);
    CHECK(std::abs(p.sounds[1].start - 1.5) < 1e-9); // half a second, then one second a beat
    CHECK(p.hasPedal && p.pedal.size() == 1 && std::abs(p.pedal[0].stop - 2.5) < 1e-9);
    CHECK(!problemOf([] { readMidi(std::vector<std::uint8_t>{1, 2, 3}); }).empty());
    // Running status behind a tempo change, and stray bytes at the end.
    const std::vector<std::uint8_t> loose{
        'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96, 'M', 'T', 'r', 'k', 0, 0, 0, 18,
        0, 0x90, 60, 100, 0, 0xff, 0x51, 3, 7, 0xa1, 0x20, 96, 60, 0, 0, 0xff, 0x2f, 0, 0, 0, 0};
    CHECK(problemOf([&] { CHECK(readMidi(loose).sounds.size() == 1); }).empty());
    auto broken = file;
    broken.resize(30);
    CHECK(!problemOf([&] { readMidi(broken); }).empty());
    for (int offset : {13, 29, 30, 38}) {
        auto invalid = file;
        if (offset == 38) // tempo of zero would collapse the remaining events onto one tick
            std::fill_n(invalid.begin() + offset, 3, std::uint8_t{0});
        else
            invalid[offset] = offset == 13 ? 0 : 0xff;
        CHECK(!problemOf([&] { readMidi(invalid); }).empty());
    }
    CHECK(!load({{{0, 1, 60, 80}}, {}, {}}).hasPedal);
}

void reading() {
    const Score s(buildScore(
        {{{"g74/8 72/4 3:2[ 60/8 62/8 64/8 ] 67/2~", "48,52,55/1a"}, "", ""},
         {{"~67/4 r/4 <Spanner type=\"Ottava\"><Ottava><subtype>8va</subtype></Ottava><next><location><fractions>1/4"
           "</fractions></location></next></Spanner> 72/4 72/4 | <location><fractions>1/2</fractions></location> 50/8",
           "r/1"}, "", ""}}));
    const auto find = [&](int pitch, Fraction tick) {
        return std::ranges::find_if(s.notes, [&](const Note &n) { return n.pitch == pitch && n.tick == tick; });
    };
    CHECK(s.measures.size() == 2 && s.parts.size() == 1);
    CHECK(find(74, {0})->attack == Attack::GraceBefore);
    CHECK(find(72, {0})->attack == Attack::Delayed);
    CHECK((find(62, {1, 3}) != s.notes.end())); // the middle of the triplet
    CHECK((find(67, {1, 2})->length == Fraction{3, 4}));
    CHECK((find(67, {1})->tied));
    CHECK((find(84, {3, 2}) != s.notes.end())); // sounds an octave higher
    CHECK((find(72, {7, 4}) != s.notes.end())); // behind the line
    CHECK((find(62, {3, 2}) != s.notes.end())); // second voice behind a location, same line
    CHECK((find(55, {0})->attack == Attack::Rolled && find(55, {0})->rank == 2));
    CHECK(!problemOf([] { Score(buildScore({whole(60)}, "4.40")); }).empty());
    CHECK(!problemOf([] { Score(buildScore({whole(60)}, "3.02")); }).empty());
    CHECK(!problemOf([] { Score("<score/>"); }).empty());
    CHECK(problemOf([] { Score(buildScore({whole(60)}, "4.50")); }).empty());
}

// The expected orders were compared with the MIDI export of MuseScore Studio 4.7.8.
void numbers() {
    Bar pickup = whole(60, "<irregular>1</irregular>");
    const Score s(buildScore({pickup, whole(61), whole(62, "<LayoutBreak><subtype>section</subtype></LayoutBreak>"),
                              whole(63), whole(64, "<noOffset>4</noOffset>")}));
    std::string found;
    for (const auto &m : s.measures)
        found += std::to_string(m.number) + " ";
    CHECK(found == "1 1 2 1 6 ");
}

// 9/8 in the left hand against 3/4 in the right one: three eighths take one quarter.
void metres() {
    const std::string sign = "<TimeSig><sigN>9</sigN><sigD>8</sigD><stretchN>3</stretchN><stretchD>2</stretchD></TimeSig> ";
    const std::string left = "48/8 50/8 52/8 53/8 55/8 57/8 59/8 60/8 62/8";
    const Score s(buildScore({{{"72/4 74/4 76/4", sign + left}, "", "3/4"}, {{"72/4 74/4 76/4", left}, "", "3/4"},
                              {{"72/2.", "<TimeSig><sigN>3</sigN><sigD>4</sigD></TimeSig> 48/2."}, "", "3/4"}}));
    std::vector<Fraction> ticks;
    for (const auto &note : s.notes)
        if (note.staff == 1)
            ticks.push_back(note.tick);
    CHECK(ticks.size() == 19);
    for (int i = 0; i < 19; ++i)
        CHECK((ticks[static_cast<size_t>(i)] == Fraction{i, 12}));
    CHECK((s.notes.back().length == Fraction{3, 4}));
    // The metre of the first staff gives the length of the measures.
    const Score turned(buildScore({{{sign + left}, "", ""}, {{left}, "", ""}}));
    CHECK((turned.measures[1].tick == Fraction{3, 4}));
}

// Drums keep their marks, and the pedal goes to the piano.
void ensemble() {
    auto text = buildScore({{{"72/1", "<Dynamic><subtype>f</subtype></Dynamic> 48/1"}, "", ""}, {{"74/1", "50/1"}, "", ""}});
    // Two parts of one staff each: the first one is a set of drums.
    const std::string piano = "<Part id=\"1\"><Staff></Staff><trackName>Drums</trackName><Instrument id=\"d\">"
                              "<useDrumset>1</useDrumset></Instrument></Part><Part id=\"2\"><Staff></Staff>"
                              "<trackName>Piano</trackName></Part>";
    const auto from = text.find("<Part "), to = text.find("</Part>") + 7;
    text.replace(from, to - from, piano);
    const auto dynamic = std::string("<Dynamic><subtype>p</subtype></Dynamic>");
    text.insert(text.find("<Chord>"), dynamic);
    const Score s(text);
    const auto p = load({{{0, 1.9, 48, 70}, {2, 4, 50, 80}}, {{0, 1.8}, {2, 4}}, {}});
    const auto r = analyse(s, p, {});
    CHECK(!r.pedals.empty() && std::ranges::all_of(r.pedals, [](const PedalMark &m) { return m.part == 1; }));
    const Score made(write(s, r, {}));
    for (const auto &symbol : made.symbols)
        if (symbol.kind == Symbol::Dynamics)
            CHECK((made.document.content(symbol.element, "play") == "0") == (symbol.part == 1));
    CHECK(!problemOf([&] {
        Score("<museScore version=\"4.70\"><Score><Staff><Measure><voice/></Measure></Staff></Score></museScore>");
    }).empty());
}

void repeats() {
    CHECK(orderOf({whole(60), whole(61)}) == "1 2");
    CHECK(orderOf({whole(60), whole(61, "<endRepeat>2</endRepeat>"), whole(62)}) == "1 2 1 2 3");
    CHECK(orderOf({whole(60), whole(61, "<startRepeat/>"), whole(62, "<endRepeat>3</endRepeat>")}) ==
          "1 2 3 2 3 2 3");
    CHECK(orderOf({whole(60, "<startRepeat/>"), {{volta("1") + "61/1"}, "<endRepeat>2</endRepeat>", ""},
                   {{volta("2", 1, true) + "62/1"}, "", ""}, whole(63)}) == "1 2 1 3 4");
    CHECK(orderOf({whole(60), {{volta("1,2") + "61/1"}, "<endRepeat>3</endRepeat>", ""},
                   {{volta("3") + "62/1"}, "", ""}, whole(63)}) == "1 2 1 2 1 3 4");
    // Da capo al fine
    CHECK(orderOf({whole(60), whole(61, label("fine")), whole(62, jump("start", "fine", ""))}) == "1 2 3 1 2");
    // Dal segno al coda
    CHECK(orderOf({whole(60), whole(61, label("segno")), whole(62, label("coda")),
                   whole(63, jump("segno", "coda", "codab")), whole(64, label("codab"))}) == "1 2 3 4 2 3 5");
    // Da capo plays the repeats inside again, dal segno does not.
    CHECK(orderOf({whole(60), whole(61, "<endRepeat>2</endRepeat>"), whole(62, jump("start", "end", ""))}) ==
          "1 2 1 2 3 1 2 1 2 3");
    CHECK(orderOf({whole(60, label("segno")), whole(61, "<endRepeat>2</endRepeat>"),
                   whole(62, jump("segno", "end", ""))}) == "1 2 1 2 3 1 2 3");
    // A jump into the first volta goes round once more.
    CHECK(orderOf({whole(60, "<startRepeat/>"), {{volta("1") + "61/1"}, label("segno") + "<endRepeat>2</endRepeat>", ""},
                   {{volta("2") + "62/1"}, "", ""}, whole(63, label("coda")), whole(64, jump("segno", "coda", "codab")),
                   whole(65, label("codab"))}) == "1 2 1 3 4 5 2 1 3 4 6");
    // Two sections, each with a repeat from its own beginning.
    CHECK(orderOf({whole(60, "<LayoutBreak><subtype>section</subtype></LayoutBreak>"), whole(61),
                   whole(62, "<endRepeat>2</endRepeat>")}) == "1 2 3 2 3");
}

// The heart of it: does every sound find its note again?
// The share of the played notes that find their own sound.
double matchedShare(const Score &score, const Recording &recording) {
    const auto performance = load(recording);
    const auto a = align(score, performance);
    // Sorting in the file can swap keys that fall on one tick, so compare key and time.
    std::map<int, int> expected;
    for (size_t i = 0; i < recording.notes.size(); ++i)
        if (recording.strikeOf[i] >= 0)
            expected[recording.strikeOf[i]] = static_cast<int>(i);
    int right = 0;
    for (const auto &[strike, note] : expected) {
        const int sound = a.strikes[static_cast<size_t>(strike)].sound;
        right += sound >= 0 && std::abs(performance.sounds[static_cast<size_t>(sound)].start -
                                        recording.notes[static_cast<size_t>(note)].start) < .002;
    }
    return static_cast<double>(right) / static_cast<double>(expected.size());
}
void matching(const Player &player, double share) {
    const Score score(buildScore(samplePiece()));
    const double reached = matchedShare(score, perform(score, planOf(score), player));
    if (!CHECK(reached >= share))
        std::cerr << "  only " << 100 * reached << "%\n";
}

void matchingClean() {
    for (unsigned seed = 1; seed <= 5; ++seed)
        matching({.seed = seed}, .995);
}
void matchingRough() {
    for (unsigned seed = 1; seed <= 5; ++seed)
        matching({.seed = seed, .rubato = .3, .spread = .03, .missing = .1, .wrong = .05}, .97);
}
void matchingSpeed() {
    matching({.beat = .3}, .99);
    matching({.beat = 1.1}, .99);
}

// The player stops for a moment, leaves out a passage or plays something of their own.
// The notes around it are found all the same.
void breaks() {
    const Score score(buildScore(samplePiece()));
    const auto plan = planOf(score);
    for (unsigned seed = 1; seed <= 6; ++seed) {
        const auto whole = perform(score, plan, {.seed = seed, .rubato = .15, .missing = .02, .wrong = .02});
        auto edge = [&](size_t i) { // not in the middle of a chord
            while (whole.notes[i].start - whole.notes[i - 1].start < .07)
                --i;
            return i;
        };
        const size_t from = edge(60 + 40 * seed), to = edge(from + 60);
        const auto later = [&](double seconds, size_t first, size_t start) {
            Recording r;
            for (size_t i = 0; i < whole.notes.size(); ++i) {
                if (i >= start && i < first)
                    continue;
                auto note = whole.notes[i];
                if (i >= start)
                    note.start += seconds, note.stop += seconds;
                r.notes.push_back(note);
                r.strikeOf.push_back(whole.strikeOf[i]);
            }
            return r;
        };
        const auto own = [&](size_t place) { // eight seconds that are not in the score
            auto r = later(8, place, place);
            for (int i = 0; i < 24; ++i) {
                const double start = whole.notes[place].start + .3 + .3 * i;
                r.notes.push_back({start, start + .2, 50 + i * 7 % 31, 70});
                r.strikeOf.push_back(-1);
            }
            return r;
        };
        const auto paused = later(3, from, from);
        const auto cut = later(whole.notes[from].start - whole.notes[to].start, to, from);
        CHECK(matchedShare(score, paused) > .99);
        CHECK(matchedShare(score, cut) > .98);
        CHECK(matchedShare(score, own(from)) > .98);
        CHECK(matchedShare(score, own(0)) > .98); // an introduction
    }
}

// The smallest pieces, and the same key over and over.
void smallAndEven() {
    const Score two(buildScore({{{"60/2 62/2"}, "", ""}}));
    const auto a = align(two, load({{{0, .5, 60, 80}, {1, 1.5, 62, 80}}, {}, {}}));
    CHECK(a.matched() == 2 && a.onsets.size() == 2);
    CHECK(!problemOf([&] { align(two, load({{{0, .5, 60, 80}}, {}, {}})); }).empty());

    const Score score(buildScore(std::vector<Bar>(120, {{"60/16 60/16 60/16 60/16 60/8 60/8 60/2"}, "", ""})));
    const auto plan = planOf(score);
    CHECK(matchedShare(score, perform(score, plan, {.rubato = .1})) == 1);
    CHECK(matchedShare(score, perform(score, plan, {.rubato = 0, .spread = 0})) == 1);
}

// A finger hits the key of the next note. The note itself comes later, and counts.
void slips() {
    const std::vector<int> tune{60, 64, 62, 65, 64, 67, 65, 69, 67, 71, 69, 72, 71, 74, 72, 76};
    std::vector<Bar> bars;
    for (size_t i = 0; i < tune.size(); i += 4) {
        std::string text;
        for (size_t k = i; k < i + 4; ++k)
            text += std::to_string(tune[k]) + "/4 ";
        bars.push_back({{text}, "", ""});
    }
    const Score score(buildScore(bars));
    for (size_t slip = 3; slip < 12; ++slip) {
        std::vector<Played> notes;
        for (size_t i = 0; i < tune.size(); ++i)
            notes.push_back({.8 * double(i), .8 * double(i) + .5, tune[i == slip ? i + 1 : i], 80});
        const auto a = align(score, load({notes, {}, {}}));
        CHECK(a.strikes[slip + 1].sound == static_cast<int>(slip) + 1);
        CHECK(std::abs(a.onsets[slip + 1].time - .8 * double(slip + 1)) < .01);
    }
}

void nothingInCommon() {
    const Score score(buildScore({whole(60), whole(61)}));
    CHECK(!problemOf([&] { align(score, load({{{0, 1, 90, 80}, {1, 2, 91, 80}}, {}, {}})); }).empty());
}

struct Case {
    Score score{buildScore(samplePiece())};
    Recording recording;
    Performance performance;
    Options options;
    explicit Case(bool pedal, Player player = {}) {
        player.pedal = pedal;
        recording = perform(score, planOf(score), player);
        performance = load(recording);
    }
};

void tempo() {
    Case c(false);
    size_t before = 100000;
    for (double tolerance : {.005, .01, .02, .05}) {
        c.options.tolerance = tolerance;
        const auto r = analyse(c.score, c.performance, c.options);
        CHECK(r.largestError <= tolerance * 1.5);
        CHECK(r.tempos.size() < before); // looser means fewer marks
        before = r.tempos.size();
        CHECK((r.tempos.front().tick == Fraction{}));
        CHECK(std::ranges::all_of(r.tempos, [](const TempoMark &t) { return t.bpm >= 5 && t.bpm <= 999; }));
    }
    // A steady player needs next to nothing.
    Player metronome{.rubato = 0, .spread = 0};
    Case steady(false, metronome);
    const auto r = analyse(steady.score, steady.performance, steady.options);
    CHECK(r.tempos.size() <= 3);
    CHECK(std::abs(r.tempos.front().bpm - 120) < 1);
}

// Several bars at another tempo and a held beat are deliberate. Neither
// should disappear when the player asks for a smoother tempo.
void tempoChanges() {
    const Score score(buildScore(std::vector<Bar>(12, {{"60/4 63/4 67/4 62/4"}, "", ""})));
    Recording recording;
    double time = .4;
    for (size_t i = 0; i < score.notes.size(); ++i) {
        const double beat = i == 7 ? 1.1 : (i >= 16 && i < 32) ? .75 : .5;
        recording.notes.push_back({time, time + beat - .02, score.notes[i].pitch, 70});
        time += beat;
    }
    const auto p = load(recording);
    for (double tolerance : {.01, .02, .05}) {
        const auto r = analyse(score, p, {.tolerance = tolerance});
        const auto pace = [&](double beat) {
            auto mark = std::ranges::upper_bound(r.tempos, beat, {}, [](auto m) { return m.tick.beats(); });
            return 60 / std::prev(mark)->bpm;
        };
        CHECK(r.matched == r.strikes);
        CHECK(std::abs(pace(6) - .5) < .04);
        CHECK(std::abs(pace(7) - 1.1) < .04);
        CHECK(std::abs(pace(8) - .5) < .04);
        CHECK(std::abs(pace(24) - .75) < .02);
        CHECK(std::abs(pace(40) - .5) < .02);
        CHECK(std::abs(r.measures[1].bpm - 240 / 2.6) < 2);
        CHECK(r.measures[1].slow < 60 && r.measures[1].fast > 115);
        CHECK(std::abs(r.measures[6].bpm - 80) < 2);
        double total = 0;
        for (int beat = 0; beat < 47; ++beat)
            total += pace(beat);
        CHECK(std::abs(total - (time - .4 - .5)) < .04);
    }
}

// A steady pulse with early and late eighths. The time of one note must not
// dictate two opposite tempo changes, even if the player is off by over 50 ms.
void unevenNotes() {
    const Score score(buildScore(std::vector<Bar>(12, {{"60/8 62/8 65/8 64/8 67/8 69/8 71/8 72/8"}, "", ""})));
    Recording recording;
    for (size_t i = 0; i < score.notes.size(); ++i) {
        const auto &note = score.notes[i];
        const double offset = i >= 4 && i + 4 < score.notes.size() ? (i % 2 ? .060 : -.060) : 0;
        const double start = .3 + note.tick.beats() * .5 + offset;
        recording.notes.push_back({start, start + .10, note.pitch, 75});
    }
    const auto p = load(recording);
    for (double tolerance : {.01, .02, .05}) {
        const auto r = analyse(score, p, {.tolerance = tolerance});
        double lo = 120, hi = 120, jump = 0, previous = 120;
        for (const auto &mark : r.tempos) {
            lo = std::min(lo, mark.bpm);
            hi = std::max(hi, mark.bpm);
            jump = std::max(jump, std::abs(mark.bpm - previous));
            previous = mark.bpm;
        }
        std::cout << tolerance << " matched " << r.matched << "/" << r.strikes << " marks " << r.tempos.size()
                  << " bpm " << lo << ".." << hi << " max change " << jump << " errors (ms) "
                  << r.typicalError * 1000 << "/" << r.largestError * 1000 << "\n";
        CHECK(r.matched == r.strikes);
        CHECK(jump < (tolerance == .01 ? 12 : 5));
        CHECK(lo > 110 && hi < 130);
        CHECK(r.largestError >= .04); // compare against the original notes, not the smoothed curve
        if (tolerance == .05)
            CHECK(r.tempos.size() <= 3);
    }
}

// Sixteenths with independent timing noise on top of a slow rubato. Keep
// the swell, reject fast reversals, and do not drift on a long passage.
void denseTempo() {
    std::vector<Bar> bars;
    std::vector<Played> notes;
    std::mt19937 random(73);
    std::normal_distribution<double> noise(0, .020);
    for (int i = 0; i < 9008; ++i) {
        if (i % 16 == 0)
            bars.push_back({{""}, "", ""});
        const int pitch = 43 + int(random() % 38);
        bars.back().staves[0] += std::to_string(pitch) + "/16 ";
        const double time = .45 + .125 * i + .08 * std::sin(i / 12.) + noise(random);
        notes.push_back({time, time + .10, pitch, 70});
    }
    const Score score(buildScore(bars));
    const auto performance = readMidi(buildMidi(notes));
    const auto match = align(score, performance);
    CHECK(match.matched() >= 9000);
    size_t before = notes.size();
    for (double tolerance : {.02, .05}) {
        const auto r = interpret(score, performance, {.tolerance = tolerance}, match);
        CHECK(r.tempos.size() < before);
        before = r.tempos.size();
        const auto [low, high] = std::ranges::minmax_element(r.tempos, {}, &TempoMark::bpm);
        CHECK(low->bpm < 118 && high->bpm > 122);
        CHECK(low->bpm > 100 && high->bpm < 140);
        CHECK(r.typicalError < .025);
        CHECK(r.largestError < .130);
        for (size_t i = 1; i < r.tempos.size(); ++i) {
            CHECK(r.tempos[i - 1].tick < r.tempos[i].tick);
            CHECK(std::abs(r.tempos[i].bpm / r.tempos[i - 1].bpm - 1) < .2);
        }
    }
}

// The last bars get slower and slower until a beat takes three seconds. What is too
// much between two quick notes is a part of the music here.
void broadEnding() {
    const Score score(buildScore(std::vector<Bar>(12, {{"60/8 62/8 65/8 64/8 67/8 69/8 71/8 72/8"}, "", ""})));
    Recording recording;
    double time = .3;
    const auto paceAt = [](double beat) { return .5 + 2.5 * std::pow(std::max(0., beat - 38) / 10, 2); };
    for (const auto &note : score.notes) {
        const double length = paceAt(note.tick.beats()) / 2;
        recording.notes.push_back({time, time + length * .9, note.pitch, 70});
        time += length;
    }
    const auto p = load(recording);
    for (double tolerance : {.01, .02, .05}) {
        const auto r = analyse(score, p, {.tolerance = tolerance});
        CHECK(r.matched == r.strikes);
        CHECK(r.largestError < .06);
        CHECK(r.measures.back().slow < 26 && r.measures[5].slow > 115);
    }
}

void repeatedEnding() {
    const Score score(buildScore({{{"60/4 65/4 67/4 62/4"}, "<startRepeat/>", ""},
                                  {{"69/4 67/4 65/4 64/4"}, "<endRepeat>2</endRepeat>", ""}}));
    Recording recording;
    double time = .3;
    for (int visit = 0; visit < 2; ++visit) {
        for (const auto &note : score.notes) {
            const auto pace = visit == 0 ? .5 : .75;
            recording.notes.push_back({time, time + pace - .02, note.pitch, 70});
            time += pace;
        }
    }
    const auto p = load(recording);
    const auto a = align(score, p);
    CHECK(a.matched() == 16);
    for (double tolerance : {.01, .02, .05}) {
        const auto first = interpret(score, p, {.tolerance = tolerance, .firstTimeOnly = true}, a);
        const auto average = interpret(score, p, {.tolerance = tolerance}, a);
        CHECK(first.tempos.size() == 1 && std::abs(first.tempos[0].bpm - 120) < .1);
        CHECK(average.tempos.size() == 1 && std::abs(average.tempos[0].bpm - 96) < .1);
        CHECK(first.largestError < .001 && average.largestError < .001);
    }
    // Holding only the second ending adds half of that extra time to the average.
    auto held = p;
    held.sounds.back().stop = held.sounds.back().start + 1.25;
    const auto first = interpret(score, held, {.firstTimeOnly = true}, a);
    const auto average = interpret(score, held, {}, a);
    CHECK(std::abs(first.tempos.back().bpm - 120) < .1);
    CHECK(std::abs(60 / average.tempos.back().bpm - .875) < .001);
}

void velocities() {
    Case c(false);
    c.options.firstTimeOnly = true;
    const auto r = analyse(c.score, c.performance, c.options);
    std::set<int> seen;
    for (const auto &strike : r.alignment.strikes) {
        const int note = strike.notes.front();
        if (strike.sound >= 0 && seen.insert(note).second)
            CHECK(r.velocities[static_cast<size_t>(note)] ==
                  c.performance.sounds[static_cast<size_t>(strike.sound)].velocity);
    }
    // Missing notes get a value close to what would have been played.
    Case holes(false, {.missing = .15});
    const auto whole = analyse(c.score, c.performance, c.options), some = analyse(holes.score, holes.performance, holes.options);
    double off = 0;
    int count = 0;
    for (size_t i = 0; i < some.velocities.size(); ++i) {
        CHECK(some.velocities[i] >= 1 && some.velocities[i] <= 127);
        off += std::abs(some.velocities[i] - whole.velocities[i]);
        ++count;
    }
    CHECK(off / count < 8);
}

// A performance of these velocities, one key after the other, and all of them in the score
struct Keys {
    Performance performance;
    Alignment alignment;
    void add(int velocity, bool written = true) {
        const int i = static_cast<int>(performance.sounds.size());
        if (written)
            alignment.strikes.push_back({.sound = i});
        performance.sounds.push_back({i * .25, i * .25 + .2, 60 + i * 5 % 7, velocity});
    }
    std::vector<double> after(int steps) const { return widen(performance, alignment, steps).velocities; }
};
double averageOf(const std::vector<double> &all, size_t from, size_t to, size_t every = 1) {
    double sum = 0, count = 0;
    for (size_t i = from; i < to; i += every, ++count)
        sum += all[i];
    return sum / count;
}
double rangeOf(const std::vector<double> &all, size_t from, size_t to) {
    const auto [low, high] = std::minmax_element(all.begin() + static_cast<std::ptrdiff_t>(from),
                                                 all.begin() + static_cast<std::ptrdiff_t>(to));
    return *high - *low;
}

void widening() {
    // A soft and a loud passage. Every key lands up to 3 off, and the loud one has accents.
    Keys song;
    const int slips[] = {0, 3, -2, 1, -3, 2, -1};
    for (int i = 0; i < 160; ++i)
        song.add((i < 80 ? 50 : 76) + (i >= 120 && i % 8 == 0 ? 20 : 0) + slips[i % 7]);
    const auto before = song.after(0);
    for (size_t i = 0; i < before.size(); ++i)
        CHECK(before[i] == song.performance.sounds[i].velocity);
    double contrast = averageOf(before, 90, 115) - averageOf(before, 10, 70);
    double accent = averageOf(before, 120, 160, 8) - averageOf(before, 121, 160, 8);
    for (int steps = 1; steps <= 3; ++steps) {
        const auto after = song.after(steps);
        const double wider = averageOf(after, 90, 115) - averageOf(after, 10, 70),
                     sharper = averageOf(after, 120, 160, 8) - averageOf(after, 121, 160, 8);
        CHECK(wider > contrast + 2); // each step says more than the one before
        CHECK(sharper > accent + 1);
        contrast = wider;
        accent = sharper;
        CHECK(rangeOf(after, 10, 70) < 6 + 2); // but hardly more about the slips inside a passage
        CHECK(rangeOf(after, 95, 115) < 6 + 2);
        CHECK(std::ranges::min(after) >= 16 && std::ranges::max(after) <= 126);
    }
    CHECK(contrast > 1.4 * (averageOf(before, 90, 115) - averageOf(before, 10, 70)));

    // There is nothing to widen in a performance without dynamics.
    Keys even, still;
    for (int i = 0; i < 60; ++i) {
        even.add(80 + slips[i % 7]);
        still.add(80);
    }
    CHECK(rangeOf(even.after(3), 0, 60) < 7);
    CHECK(std::abs(averageOf(still.after(3), 0, 60) - 80) < 1e-6 && rangeOf(still.after(3), 0, 60) < 1e-6);
    Keys one;
    CHECK(one.after(3).empty());
    one.add(64);
    CHECK(one.after(3) == one.after(0));

    // Who already uses the whole scale keeps it, and nobody is pushed over its ends.
    Keys full;
    for (int i = 0; i < 90; ++i)
        full.add(i / 10 % 3 == 0 ? 10 : i / 10 % 3 == 1 ? 64 : 127);
    CHECK(full.after(3) == full.after(0));

    // A single ghost note and a single bang do not decide for the others.
    Keys odd = song;
    for (const int velocity : {3, 127})
        for (auto *keys : {&song, &odd})
            keys->add(keys == &odd ? velocity : 76);
    const auto usual = song.after(2), strange = odd.after(2);
    for (size_t i = 0; i < 120; ++i)
        CHECK(std::abs(usual[i] - strange[i]) < 2);
    CHECK(strange[160] == 3 && strange[161] == 127);

    // Wrong notes have no say and stay as they are.
    Keys wrong;
    for (int i = 0; i < 160; ++i) {
        wrong.add(song.performance.sounds[static_cast<size_t>(i)].velocity);
        wrong.add(120, false);
    }
    const auto right = wrong.after(2);
    CHECK(right[1] == 120 && right[0] < 50);

    // The way into the score
    Case c(false);
    const auto plain = analyse(c.score, c.performance, c.options);
    c.options.widen = 2;
    const auto wide = analyse(c.score, c.performance, c.options);
    const auto spread = [](const std::vector<int> &all) { return std::ranges::max(all) - std::ranges::min(all); };
    CHECK(spread(wide.velocities) > spread(plain.velocities) + 10);
    CHECK(wide.touch.played.soft == plain.touch.played.soft && wide.touch.played.loud == plain.touch.played.loud);
    CHECK(wide.touch.written.soft < wide.touch.played.soft && wide.touch.written.loud > wide.touch.played.loud);
    CHECK(wide.measures[0].velocity != plain.measures[0].velocity); // the chart shows what is written
    CHECK(wide.tempos.size() == plain.tempos.size());
    c.options.velocity = false; // the marks of the score sound, and nothing is widened
    CHECK(analyse(c.score, c.performance, c.options).velocities == plain.velocities);
}

void pedal() {
    Case c(true);
    const auto r = analyse(c.score, c.performance, c.options);
    CHECK(r.writesPedal);
    // One change in every bar, at the bar line.
    CHECK(r.pedals.size() == c.score.measures.size());
    for (size_t i = 0; i < std::min(r.pedals.size(), c.score.measures.size()); ++i)
        CHECK(r.pedals[i].from == c.score.measures[i].tick);
    CHECK(r.pedals.back().to == c.score.end());
    Case none(false);
    CHECK(!analyse(none.score, none.performance, none.options).writesPedal);
    none.options.pedal = Options::Pedals::Always;
    CHECK(analyse(none.score, none.performance, none.options).writesPedal);
}

int countOf(const std::string &text, const std::string &part) {
    int n = 0;
    for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + 1))
        ++n;
    return n;
}

void writing() {
    Case c(true);
    const auto &before = c.score.document.text();
    const auto r = analyse(c.score, c.performance, c.options);
    const auto after = write(c.score, r, c.options);
    const Score again(after);
    // Everything that shaped the playback is still there, but silent.
    for (const auto &symbol : again.symbols)
        CHECK(again.document.content(symbol.element, "play") == "0" || symbol.kind == Symbol::Pause);
    CHECK(again.symbols.size() == c.score.symbols.size());
    CHECK(again.notes.size() == c.score.notes.size());
    for (size_t i = 0; i < again.notes.size(); ++i)
        CHECK(again.document.number(again.notes[i].element, "velocity", 0) == r.velocities[i]);
    CHECK(again.leftovers.size() == r.tempos.size() + 2 * r.pedals.size());
    // Without the additions the old file comes out again.
    auto rest = after;
    Edits undo;
    for (const auto &mark : again.leftovers)
        undo.replace(mark.begin, mark.end, "");
    rest = undo.apply(rest);
    for (const std::string gone : {"<play>0</play>"})
        for (auto at = rest.find(gone); at != std::string::npos; at = rest.find(gone))
            rest.erase(at, gone.size());
    for (auto at = rest.find("<velocity>"); at != std::string::npos; at = rest.find("<velocity>", at + 1))
        if (rest.compare(at - 6, 6, "</tpc>") == 0) {
            rest.erase(at, rest.find("</velocity>", at) + 11 - at);
            --at;
        }
    CHECK(rest == before);
    // A second run replaces the first instead of piling up.
    const auto r2 = analyse(again, c.performance, c.options);
    CHECK(write(again, r2, c.options) == after);
    auto annotated = after;
    annotated.insert(again.leftovers.front().end, "<!--keep-->");
    const Score withComment(annotated);
    CHECK(countOf(write(withComment, analyse(withComment, c.performance, c.options), c.options),
                  "<!--keep-->") == 1);
}

// Where voices share a key, only the longest note sounds.
void sharedKeys() {
    const auto text = buildScore({
        {{"60/4 62/4 64/4 65/4|60/2 64/2", "48/1"}, "", ""},
        {{"67/4 69/4 71/2|67/4 r/4 71/4 r/4", "67/2 50/2"}, "", ""}, // the longest is in the other staff
        {{"72/4 70/4 74/2~|72/2 74/2", "52/1"}, "", ""},             // a tie makes a note longer than it looks
        {{"~74/4 76/4 77/4 r/4|79/4~ ~79/4 r/2|79/1", "53/1"}, "", ""},
        {{"84/1|84/1", "55/1"}, "", ""},          // of equal ones the first
        {{"g81/16 81/2 83/2", "57/1"}, "", ""}}); // the small note sounds before the other
    const Score score(text);
    const auto performance = load(perform(score, planOf(score), {}));
    const auto after = write(score, analyse(score, performance, {}), {});
    // Measure, pitch, staff and voice. The rest of a silent tie is silent, too.
    const auto silent = [](const std::string &file) {
        const Score s(file);
        std::string out;
        for (const auto &note : s.notes)
            if (note.silent)
                out += std::to_string(note.measure + 1) + ":" + std::to_string(note.pitch) + "/" +
                       std::to_string(note.staff) + std::to_string(note.voice) + (note.tied ? "~ " : " ");
        return out;
    };
    CHECK(silent(text).empty());
    CHECK(silent(after) == "1:60/00 1:64/00 2:67/00 2:67/01 2:71/01 3:72/00 3:74/01 4:79/01 4:79/01~ 5:84/01 ");
    // A second time nothing changes, not even where keys are missing: a silent note says
    // nothing about its surroundings.
    for (const double missing : {0., .3}) {
        const auto some = load(perform(score, planOf(score), {.missing = missing}));
        const auto once = write(score, analyse(score, some, {}), {});
        const Score again(once);
        CHECK(write(again, analyse(again, some, {}), {}) == once);
    }
    // Another instrument has a key of its own.
    auto duo = text;
    duo.insert(duo.find("<Staff>", duo.find("</Staff>")), "</Part><Part id=\"2\">");
    const Score two(duo);
    CHECK(two.parts.size() == 2);
    CHECK(silent(write(two, analyse(two, performance, {}), {})).starts_with("1:60/00 1:64/00 2:67/01 2:71/01 "));
    // The velocities would make it too loud. Without them nothing is switched off.
    const Options without{.velocity = false};
    CHECK(silent(write(score, analyse(score, performance, without), without)).empty());
}

// One pedal ends where the next begins, in the middle of a long chord.
void pedalsInARow() {
    const Score score(buildScore(std::vector<Bar>(2, {{"60/1"}, "", ""})));
    Result r;
    r.writesPedal = true;
    r.velocities.assign(score.notes.size(), 0);
    r.spare.assign(score.notes.size(), 0);
    r.pedals = {{{0, 1}, {3, 8}, 0}, {{3, 8}, {5, 8}, 0}, {{5, 8}, {2, 1}, 0}};
    const auto once = write(score, r, {});
    const Score again(once);
    CHECK(again.leftovers.size() == 6);
    CHECK(write(again, r, {}) == once);
}

void choices() {
    Case c(true);
    c.options.velocity = c.options.tempo = false;
    c.options.pedal = Options::Pedals::Never;
    const auto r = analyse(c.score, c.performance, c.options);
    CHECK(write(c.score, r, c.options) == c.score.document.text());
    c.options.velocity = true;
    const auto text = write(c.score, analyse(c.score, c.performance, c.options), c.options);
    CHECK(countOf(text, "<Tempo>") == countOf(c.score.document.text(), "<Tempo>"));
    const Score only(text);
    for (const auto &symbol : only.symbols)
        CHECK((only.document.content(symbol.element, "play") == "0") == (symbol.kind == Symbol::Dynamics));
}

void pauses() {
    const Score s(buildScore({{{"60/2 <Breath><symbol>breathMarkComma</symbol><pause>2</pause></Breath> 62/2"}, "", ""},
                              whole(64, "<LayoutBreak><subtype>section</subtype></LayoutBreak>"), whole(65)}));
    const auto p = load({{{0, 1, 60, 70}, {1, 2, 62, 71}, {2, 4, 64, 72}, {4, 6, 65, 73}}, {}, {}});
    const auto text = write(s, analyse(s, p, {}), {});
    CHECK(countOf(text, "<pause>0</pause>") == 2);
    CHECK(countOf(text, "<pause>2</pause>") == 0);
    auto original = s.document.text();
    original.insert(original.find("<Chord>"), "<Fermata id=\"7\"/>");
    const Score abbreviated(original);
    const auto made = write(abbreviated, analyse(abbreviated, p, {}), {});
    CHECK(made.find("<Fermata id=\"7\"><play>0</play></Fermata>") != std::string::npos);
    const Score again(made);
    CHECK(write(again, analyse(again, p, {}), {}) == made);
}
} // namespace

int main(int argc, char **argv) {
    const std::pair<const char *, std::function<void()>> all[] = {
        {"fractions", fractions},         {"xml", xml},
        {"midi", midi},                   {"reading", reading},
        {"numbers", numbers},             {"metres", metres},
        {"ensemble", ensemble},
        {"repeats", repeats},             {"matching-clean", matchingClean},
        {"matching-rough", matchingRough}, {"matching-speed", matchingSpeed},
        {"breaks", breaks}, {"small-and-even", smallAndEven},
        {"slips", slips}, {"nothing-in-common", nothingInCommon}, {"tempo", tempo}, {"uneven-notes", unevenNotes},
        {"tempo-changes", tempoChanges},
        {"dense-tempo", denseTempo}, {"repeated-ending", repeatedEnding}, {"broad-ending", broadEnding},
        {"velocities", velocities}, {"widening", widening}, {"pedal", pedal},
        {"writing", writing}, {"shared-keys", sharedKeys}, {"pedals-in-a-row", pedalsInARow},            {"choices", choices},
        {"pauses", pauses}};
    for (const auto &[name, run] : all) {
        if (argc > 1 && std::string(argv[1]) != name)
            continue;
        current = name;
        try {
            run();
        } catch (const std::exception &e) {
            ++failures;
            std::cerr << name << ": " << e.what() << "\n";
        }
    }
    std::cout << (failures ? "failed\n" : "ok\n");
    return failures ? 1 : 0;
}
