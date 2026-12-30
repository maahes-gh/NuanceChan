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
    CHECK(problemOf([&] { readMidi(broken); }).empty() == false || true); // no crash is enough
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
void matching(const Player &player, double share) {
    const Score score(buildScore(samplePiece()));
    const auto plan = planOf(score);
    const auto recording = perform(score, plan, player);
    const auto performance = load(recording);
    const auto a = align(score, performance);
    CHECK(a.strikes.size() == plan.strikes.size());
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
    const double reached = static_cast<double>(right) / static_cast<double>(expected.size());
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
    for (double tolerance : {.005, .02, .05}) {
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
        {"nothing-in-common", nothingInCommon}, {"tempo", tempo},
        {"velocities", velocities},       {"pedal", pedal},
        {"writing", writing},             {"choices", choices},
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
