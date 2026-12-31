#include "score.h"
#include <algorithm>
#include <map>
#include <optional>

namespace nuance {
namespace {
std::optional<Fraction> plainDuration(std::string_view type) {
    static constexpr std::pair<std::string_view, Fraction> names[] = {
        {"quarter", {1, 4}}, {"eighth", {1, 8}},  {"16th", {1, 16}},   {"half", {1, 2}},
        {"whole", {1, 1}},   {"32nd", {1, 32}},   {"64th", {1, 64}},   {"128th", {1, 128}},
        {"256th", {1, 256}}, {"512th", {1, 512}}, {"1024th", {1, 1024}}, {"breve", {2, 1}},
        {"longa", {4, 1}},   {"long", {4, 1}}};
    for (const auto &[name, value] : names)
        if (name == type)
            return value;
    return {};
}

int ottavaShift(std::string_view type) {
    static constexpr std::pair<std::string_view, int> names[] = {
        {"8va", 12}, {"8vb", -12}, {"15ma", 24}, {"15mb", -24}, {"22ma", 36}, {"22mb", -36}};
    for (const auto &[name, value] : names)
        if (name == type)
            return value;
    return 0;
}

struct Span {
    Fraction from, to;
    int staff = 0, voice = 0, element = -1;
};

struct Ottava {
    int staff;
    Fraction from, to;
    int shift;
};

struct Roll { // an arpeggio over the chords of neighbouring voices at one place
    Fraction tick;
    int track, span;
    bool down;
};

class Reader {
  public:
    explicit Reader(Score &score) : s(score), d(score.document) {}
    void read();

  private:
    void readParts(int root);
    void readMeasures(int staff);
    Jump readJump(int element) const;
    void readStaff(int element, int staff);
    void readVoice(int voice, int staff, int measure, int track);
    void readChord(int chord, std::vector<int> &graces, Fraction tick, Fraction length);
    void addNotes(int chord, Fraction tick, Fraction length, Attack attack, int rank);
    void readSpanner(int element, Fraction tick);
    void finish();
    Fraction duration(int element) const;
    Fraction stretchOf(int sign) const;
    Fraction moved(int location, Fraction tick) const;
    bool ours(int element) const;
    void forget();
    bool muted(int element) const { return d.content(element, "play") == "0"; }

    Score &s;
    const Document &d;
    std::vector<Ottava> ottavas;
    std::vector<Roll> rolls;
    std::vector<Span> pedals, pedalEnds;
    std::map<int, bool> written; // marks of an earlier run, true for a pedal
    int part = 0, staffNow = 0, voiceNow = 0, measureNow = 0;
    // A staff can have a metre of its own, such as 9/8 against 3/4. Its notes are
    // written longer than they sound, by this factor.
    Fraction stretch{1}, nextStretch{1};
};

void Reader::read() {
    const int file = d.root();
    if (d[file].name != "museScore")
        throw Problem(say("MuseScore StudioまたはMuseChanの楽譜を選んでください。",
                          "Choose a score of MuseScore Studio or MuseChan."));
    const auto version = d.attribute(file, "version");
    // Tempo marks learned to be silent in MuseScore 4.5.
    const auto number = [&](std::size_t at) { return at < version.size() ? version[at] - '0' : 0; };
    if (version.size() < 3 || number(0) < 4 || (number(0) == 4 && version[1] == '.' && number(2) < 5))
        throw Problem(say("この楽譜は古い形式です。MuseScore Studio 4.5以降か対応するMuseChanで開き、"
                          "保存し直してから選んでください。",
                          "This score has an older format. Open it in MuseScore Studio 4.5 or later, or in a "
                          "MuseChan of that format, save it again and then choose it."));
    const int root = d.child(file, "Score");
    if (root < 0)
        throw Problem(say("楽譜の中身が見つかりません。", "The contents of the score were not found."));
    readParts(root);
    if (s.parts.empty())
        throw Problem(say("楽譜にパートがありません。", "The score has no parts."));
    int staff = 0;
    for (int c : d.children(root)) {
        if (d[c].name != "Staff")
            continue;
        if (staff == 0)
            readMeasures(c);
        readStaff(c, staff++);
    }
    if (s.measures.empty())
        throw Problem(say("楽譜に小節がありません。", "The score has no measures."));
    finish();
}

void Reader::readParts(int root) {
    int staves = 0;
    for (int c : d.children(root)) {
        if (d[c].name != "Part")
            continue;
        Part p;
        p.name = d.content(c, "trackName");
        p.firstStaff = staves;
        for (int e : d.children(c)) {
            if (d[e].name == "Staff")
                ++p.staves;
            if (d[e].name == "Instrument")
                p.drums = d.content(e, "useDrumset") == "1";
        }
        staves += p.staves;
        s.parts.push_back(std::move(p));
    }
}

Jump Reader::readJump(int element) const {
    Jump jump{d.content(element, "jumpTo"), d.content(element, "playUntil"), d.content(element, "continueAt"), false};
    // Measured with MuseScore Studio 4.7.8: without a word about it, the standard forms
    // of da capo play their repeats again and dal segno does not.
    const bool toCoda = jump.continueAt == "codab" && (jump.until == "coda" || jump.until == "varcoda");
    const bool plain = jump.continueAt.empty() && (jump.until == "end" || jump.until == "fine");
    jump.playRepeats = d.has(element, "playRepeats") ? d.content(element, "playRepeats") == "1"
                                                     : jump.to == "start" && (plain || toCoda);
    return jump;
}

// The first staff holds the frame of the score: lengths, repeats and jumps.
void Reader::readMeasures(int staff) {
    Fraction tick, nominal{1, 1}, beat{1, 4};
    int number = 1;
    const auto endsSection = [&](int element) {
        if (d[element].name != "LayoutBreak" || d.content(element, "subtype") != "section")
            return false;
        s.symbols.push_back({Symbol::Pause, element, -1});
        if (d.content(element, "startWithMeasureOne") != "0")
            number = 1;
        return true;
    };
    for (int c : d.children(staff)) {
        if (d[c].name == "VBox" || d[c].name == "HBox" || d[c].name == "TBox" || d[c].name == "FBox") {
            // A section can also end at a frame.
            for (int e : d.children(c))
                if (endsSection(e) && !s.measures.empty())
                    s.measures.back().sectionEnd = true;
        }
        if (d[c].name != "Measure" || d.has(c, "multiMeasureRest"))
            continue;
        Measure m;
        for (int voice : d.children(c)) {
            if (d[voice].name != "voice")
                continue;
            for (int sign : d.children(voice)) {
                if (d[sign].name == "Chord" || d[sign].name == "Rest")
                    break; // what follows announces the metre of the next measure
                if (d[sign].name != "TimeSig")
                    continue;
                const auto by = stretchOf(sign);
                const auto n = d.number(sign, "sigN", 4), v = std::max(1, d.number(sign, "sigD", 4));
                nominal = Fraction{n, v} * Fraction{by.den, by.num};
                // Three eighths or more in groups of three have a dotted beat.
                beat = n % 3 == 0 && n > 3 && v >= 8 ? Fraction{3, v} : Fraction{1, v};
            }
            break;
        }
        const auto length = d.attribute(c, "len");
        m.tick = tick;
        m.length = length.empty() ? nominal : Fraction::parse(length);
        m.beat = beat;
        m.number = number + d.number(c, "noOffset", 0);
        number = m.number + (d.has(c, "irregular") && d.content(c, "irregular") != "0" ? 0 : 1);
        for (int e : d.children(c)) {
            const auto name = d[e].name;
            if (name == "startRepeat")
                m.repeatStart = true;
            else if (name == "endRepeat")
                m.repeatEnd = std::max(2, d.number(c, "endRepeat", 2));
            else if (endsSection(e)) {
                m.sectionEnd = true;
            } else if (name == "Jump") {
                m.jumps.push_back(readJump(e));
            } else if (name == "Marker") {
                const auto label = d.content(e, "label");
                m.markers.push_back({label, label == "fine" || label == "coda"});
            }
        }
        m.anchors.resize(std::max<std::size_t>(1, s.parts.size()));
        tick += m.length;
        s.measures.push_back(std::move(m));
    }
}

void Reader::readStaff(int element, int staff) {
    staffNow = staff;
    stretch = nextStretch = {1};
    for (std::size_t p = 0; p < s.parts.size(); ++p)
        if (staff >= s.parts[p].firstStaff && staff < s.parts[p].firstStaff + s.parts[p].staves)
            part = static_cast<int>(p);
    measureNow = 0;
    for (int c : d.children(element)) {
        if (d[c].name != "Measure" || d.has(c, "multiMeasureRest"))
            continue;
        if (measureNow >= static_cast<int>(s.measures.size()))
            break;
        voiceNow = 0;
        for (int v : d.children(c))
            if (d[v].name == "voice") {
                readVoice(v, staff, measureNow, staff * 4 + voiceNow);
                ++voiceNow;
            }
        stretch = nextStretch;
        ++measureNow;
    }
}

Fraction Reader::stretchOf(int sign) const {
    const Fraction by{d.number(sign, "stretchN", 1), std::max(1, d.number(sign, "stretchD", 1))};
    return by > Fraction{} ? by : Fraction{1};
}

// How long a chord or rest is written. For the time it takes, the stretch has to go.
Fraction Reader::duration(int element) const {
    if (const int given = d.child(element, "duration"); given >= 0)
        return Fraction::parse(d.content(given));
    auto value = plainDuration(d.content(element, "durationType"));
    if (!value)
        return s.measures[static_cast<std::size_t>(measureNow)].length * stretch;
    Fraction sum = *value;
    for (int dots = d.number(element, "dots", 0); dots > 0; --dots)
        sum += *value = *value * Fraction{1, 2};
    return sum;
}

// A location is relative: so many measures on, at the same place, plus a fraction.
Fraction Reader::moved(int location, Fraction tick) const {
    if (location < 0)
        return tick;
    if (const int by = d.number(location, "measures", 0)) {
        const auto count = static_cast<int>(s.measures.size());
        const int target = std::clamp(measureNow + by, 0, count);
        const auto &from = s.measures[static_cast<std::size_t>(measureNow)];
        tick += (target == count ? s.end() : s.measures[static_cast<std::size_t>(target)].tick) - from.tick;
    }
    const auto fraction = d.content(location, "fractions");
    return fraction.empty() ? tick : tick + Fraction::parse(fraction);
}

void Reader::readVoice(int voice, int staff, int measure, int track) {
    auto &frame = s.measures[static_cast<std::size_t>(measure)];
    const bool anchored = track % 4 == 0 && (s.parts.empty() || staff == s.parts[static_cast<std::size_t>(part)].firstStaff);
    Fraction tick = frame.tick;
    std::vector<Fraction> tuplets;
    std::vector<int> graces;
    std::size_t group = 0; // where the next chord begins with all that belongs to it
    const auto scaled = [&](Fraction length) {
        for (auto ratio : tuplets)
            length = length * ratio;
        return length * Fraction{stretch.den, stretch.num};
    };
    for (int c : d.children(voice)) {
        const auto name = d[c].name;
        const auto begin = d[c].begin;
        const auto symbol = [&](Symbol::Kind kind, int element) {
            s.symbols.push_back({kind, element, part});
        };
        if (name == "Tuplet") {
            tuplets.push_back({d.number(c, "normalNotes", 1), std::max(1, d.number(c, "actualNotes", 1))});
            group = group ? group : begin;
        } else if (name == "endTuplet") {
            if (!tuplets.empty())
                tuplets.pop_back();
        } else if (name == "Beam") {
            group = group ? group : begin;
        } else if (name == "TimeSig") {
            if (d.content(c, "isCourtesy") != "1") {
                nextStretch = stretchOf(c);
                if (tick == frame.tick)
                    stretch = nextStretch;
            }
        } else if (name == "location") {
            tick = moved(c, tick);
        } else if (name == "Chord" || name == "Rest" || name == "MeasureRepeat" || name == "RepeatMeasure") {
            group = group ? group : begin;
            if (name == "Chord") {
                static constexpr std::string_view small[] = {
                    "acciaccatura", "appoggiatura", "grace4",      "grace16",      "grace32",
                    "grace8after",  "grace16after", "grace32after"};
                if (std::ranges::any_of(small, [&](auto tag) { return d.has(c, tag); })) {
                    graces.push_back(c);
                    continue;
                }
            }
            const bool copy = name == "MeasureRepeat" || name == "RepeatMeasure";
            const auto length = copy ? frame.length : scaled(duration(c));
            if (anchored)
                frame.anchors[static_cast<std::size_t>(part)].push_back({tick, group});
            if (name == "Chord") {
                readChord(c, graces, tick, length);
                if (const int roll = d.child(c, "Arpeggio"); roll >= 0) {
                    const auto type = d.content(roll, "subtype");
                    if (type != "3") // a bracket asks for no arpeggio
                        rolls.push_back({tick, track, std::max(1, d.number(roll, "span", 1)),
                                         type == "2" || type == "5"});
                }
            }
            graces.clear();
            group = 0;
            tick += length;
        } else if (name == "Dynamic") {
            symbol(Symbol::Dynamics, c);
        } else if (name == "Tempo") {
            if (ours(c))
                written[c] = false;
            else
                symbol(Symbol::Tempo, c);
        } else if (name == "Fermata") {
            symbol(Symbol::Fermata, c);
        } else if (name == "Breath") {
            if (d.has(c, "pause"))
                symbol(Symbol::Pause, c);
        } else if (name == "Spanner") {
            readSpanner(c, tick);
        } else if (name == "StaffText" || name == "SystemText") {
            if (const int swing = d.child(c, "swing"); swing >= 0) {
                const auto unit = d.attribute(swing, "unit");
                s.swing = s.swing || unit == "eighth" || unit == "16th";
            }
        }
    }
    // Lines can end behind the last chord.
    if (anchored)
        frame.anchors[static_cast<std::size_t>(part)].push_back({tick, d[voice].innerEnd});
}

void Reader::readChord(int chord, std::vector<int> &graces, Fraction tick, Fraction length) {
    std::vector<int> before, after;
    for (int g : graces) {
        const bool behind = d.has(g, "grace8after") || d.has(g, "grace16after") || d.has(g, "grace32after");
        (behind ? after : before).push_back(g);
    }
    for (std::size_t i = 0; i < before.size(); ++i)
        addNotes(before[i], tick, {1, 64}, Attack::GraceBefore, static_cast<int>(i));
    addNotes(chord, tick, length, before.empty() ? Attack::Plain : Attack::Delayed, static_cast<int>(before.size()));
    for (std::size_t i = 0; i < after.size(); ++i) {
        // The last quarter of the chord belongs to the small notes behind it.
        const auto n = static_cast<std::int64_t>(after.size()), k = static_cast<std::int64_t>(i);
        addNotes(after[i], tick + length * Fraction{3 * n + k, 4 * n}, {1, 64}, Attack::GraceAfter, static_cast<int>(i));
    }
}

void Reader::addNotes(int chord, Fraction tick, Fraction length, Attack attack, int rank) {
    const bool chordMuted = muted(chord);
    for (int c : d.children(chord)) {
        if (d[c].name != "Note")
            continue;
        Note note;
        note.element = c;
        note.pitch = d.number(c, "pitch", 60);
        note.part = part;
        note.staff = staffNow;
        note.voice = voiceNow;
        note.measure = measureNow;
        note.tick = tick;
        note.length = length;
        note.attack = attack;
        note.rank = rank;
        note.silent = chordMuted || muted(c);
        for (int e : d.children(c))
            if (d[e].name == "Spanner" && d.attribute(e, "type") == "Tie" && d.has(e, "prev"))
                note.tied = true;
        s.notes.push_back(note);
    }
}

void Reader::readSpanner(int element, Fraction tick) {
    const auto type = d.attribute(element, "type");
    const int next = d.child(element, "next"), prev = d.child(element, "prev");
    const int body = d.child(element, type);
    const auto other = [&](int side) { return moved(d.child(side, "location"), tick); };
    if (type == "Pedal") {
        if (next >= 0 && body >= 0) {
            if (ours(body))
                pedals.push_back({tick, other(next), staffNow, voiceNow, element});
            else
                s.symbols.push_back({Symbol::Pedal, body, part});
        } else if (prev >= 0) {
            pedalEnds.push_back({other(prev), tick, staffNow, voiceNow, element});
        }
        return;
    }
    if (body < 0 || next < 0)
        return;
    if (type == "HairPin")
        s.symbols.push_back({Symbol::Dynamics, body, part});
    else if (type == "GradualTempoChange")
        s.symbols.push_back({Symbol::Tempo, body, part});
    else if (type == "Ottava" && !muted(body))
        ottavas.push_back({staffNow, tick, other(next), ottavaShift(d.content(body, "subtype"))});
    else if (type == "Volta" && staffNow == 0) {
        Volta volta;
        volta.first = measureNow;
        volta.last = std::max(measureNow, s.measureAt(other(next) - Fraction{1, 1024}));
        const auto endings = d.content(body, "endings");
        for (std::size_t at = 0; at < endings.size();) {
            volta.endings.insert(std::atoi(endings.c_str() + at));
            at = std::min(endings.find(',', at), endings.size() - 1) + 1;
        }
        const auto hook = d.content(body, "endHookType");
        volta.open = hook.empty() || hook == "0";
        s.voltas.push_back(std::move(volta));
    }
}

bool Reader::ours(int element) const {
    const int color = d.child(element, "color");
    if (color < 0 || d.content(element, "visible") != "0")
        return false;
    static constexpr std::string_view names[] = {"r", "g", "b"};
    for (std::size_t i = 0; i < 3; ++i)
        if (d.attribute(color, names[i]) != std::to_string(markColor[i]))
            return false;
    return true;
}

// Takes the way there and back with it when the marks stood between two chords. Where
// one pedal ends and the next begins, two marks share the way.
void Reader::forget() {
    const auto step = [&](int e) {
        return e >= 0 && d[e].name == "location" ? Fraction::parse(d.content(e, "fractions")) : Fraction{};
    };
    const auto same = [&](int e, bool pedal) {
        const auto found = written.find(e);
        return found != written.end() && found->second == pedal;
    };
    for (const auto &[first, pedal] : written) {
        int before = -1;
        for (int c : d.children(d[first].parent))
            if (d[c].next == first)
                before = c;
        if (same(before, pedal)) // done together with the one before
            continue;
        int last = first;
        const auto start = s.leftovers.size();
        for (int e = first; same(e, pedal); e = d[e].next) {
            // The next sibling can be separated from the mark by a user's XML comment.
            s.leftovers.push_back({d[e].begin, d[e].end, pedal});
            last = e;
        }
        const int after = d[last].next;
        if (step(before) != Fraction{} && step(before) + step(after) == Fraction{}) {
            s.leftovers[start].begin = d[before].begin;
            s.leftovers.back().end = d[after].end;
        }
    }
}

void Reader::finish() {
    auto &notes = s.notes;
    for (auto &note : notes)
        for (const auto &o : ottavas)
            if (o.staff == note.staff && note.tick >= o.from && note.tick < o.to)
                note.pitch += o.shift;
    // An arpeggio reaches over several voices and staves.
    for (const auto &roll : rolls) {
        std::vector<Note *> chord;
        for (auto &note : notes) {
            const int track = note.staff * 4 + note.voice;
            if (note.tick == roll.tick && track >= roll.track && track < roll.track + roll.span &&
                note.attack != Attack::GraceBefore)
                chord.push_back(&note);
        }
        std::ranges::sort(chord, [&](const Note *a, const Note *b) {
            return roll.down ? a->pitch > b->pitch : a->pitch < b->pitch;
        });
        for (std::size_t i = 0; i < chord.size(); ++i) {
            chord[i]->attack = Attack::Rolled;
            chord[i]->rank = static_cast<int>(i);
        }
    }
    // Ties: one note sounds for as long as the whole chain.
    std::vector<int> order(notes.size());
    for (std::size_t i = 0; i < order.size(); ++i)
        order[i] = static_cast<int>(i);
    std::ranges::stable_sort(order, [&](int a, int b) {
        return notes[static_cast<std::size_t>(a)].tick < notes[static_cast<std::size_t>(b)].tick;
    });
    std::map<std::pair<int, int>, std::vector<int>> sounding; // staff and pitch
    for (int i : order) {
        auto &note = notes[static_cast<std::size_t>(i)];
        auto &chains = sounding[{note.staff, note.pitch}];
        if (note.tied) {
            // The chain in the same voice comes first.
            int best = -1;
            for (int c : chains) {
                const auto &start = notes[static_cast<std::size_t>(c)];
                if (start.tick + start.length == note.tick &&
                    (best < 0 || start.voice == note.voice))
                    best = c;
            }
            if (best >= 0) {
                note.tieStart = best;
                notes[static_cast<std::size_t>(best)].length += note.length;
                continue;
            }
            // Behind a volta the note before it stands elsewhere.
            if (!chains.empty())
                note.tieStart = chains.back();
            continue;
        }
        chains.push_back(i);
    }
    // Pedal marks of an earlier run have two ends.
    for (const auto &pedal : pedals) {
        const auto end = std::ranges::find_if(pedalEnds, [&](const Span &e) {
            return e.element >= 0 && e.from == pedal.from && e.to == pedal.to &&
                   e.staff == pedal.staff && e.voice == pedal.voice;
        });
        if (end == pedalEnds.end())
            continue;
        written[pedal.element] = written[end->element] = true;
        end->element = -1;
    }
    forget();
}
} // namespace

Score::Score(std::string mscx) : document(std::move(mscx)) { Reader(*this).read(); }

int Score::measureAt(Fraction tick) const {
    const auto after = std::ranges::upper_bound(measures, tick, {}, &Measure::tick);
    return std::max(0, static_cast<int>(after - measures.begin()) - 1);
}
} // namespace nuance
