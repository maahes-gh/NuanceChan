#include "piece.h"
#include <algorithm>
#include <cmath>
#include <sstream>

using nuance::Fraction;

namespace {
std::string tag(const std::string &name, const std::string &content) {
    return "<" + name + ">" + content + "</" + name + ">";
}

const char *durationName(int value) {
    switch (value) {
    case 1: return "whole";
    case 2: return "half";
    case 4: return "quarter";
    case 8: return "eighth";
    case 16: return "16th";
    case 32: return "32nd";
    default: return "64th";
    }
}

// Reads the raw XML from the text first, so that it may contain spaces.
std::vector<std::string> split(const std::string &text) {
    std::vector<std::string> out;
    for (std::size_t at = 0; at < text.size();) {
        if (text[at] == ' ') {
            ++at;
            continue;
        }
        std::size_t end = at;
        if (text[at] == '<') {
            const auto name = text.substr(at + 1, text.find_first_of(" >/", at) - at - 1);
            const auto close = "</" + name + ">";
            const auto found = text.find(close, at);
            end = found == std::string::npos ? text.find('>', at) + 1 : found + close.size();
        } else {
            end = std::min(text.find(' ', at), text.size());
        }
        out.push_back(text.substr(at, end - at));
        at = end;
    }
    return out;
}

std::string buildVoice(const std::string &text) {
    std::string out;
    for (auto token : split(text)) {
        if (token.front() == '<') {
            out += token + "\n";
        } else if (token.back() == '[') { // 3:2[
            const auto colon = token.find(':');
            out += tag("Tuplet", tag("normalNotes", token.substr(colon + 1, token.size() - colon - 2)) +
                                     tag("actualNotes", token.substr(0, colon)) + tag("baseNote", "eighth") +
                                     "<Number><style>tuplet</style><text>" + token.substr(0, colon) +
                                     "</text></Number>") + "\n";
        } else if (token == "]") {
            out += "<endTuplet/>\n";
        } else {
            // Small notes are written with a leading 'g', an arpeggio with a trailing 'a'.
            const bool grace = token.front() == 'g', tieBack = token.front() == '~';
            if (grace || tieBack)
                token.erase(0, 1);
            const bool rolled = token.back() == 'a';
            if (rolled)
                token.pop_back();
            const bool tie = token.back() == '~';
            if (tie)
                token.pop_back();
            const bool dotted = token.back() == '.';
            if (dotted)
                token.pop_back();
            const auto slash = token.find('/');
            const int value = std::stoi(token.substr(slash + 1));
            const std::string length = (dotted ? tag("dots", "1") : "") + tag("durationType", durationName(value));
            if (token.front() == 'r') {
                out += tag("Rest", length) + "\n";
                continue;
            }
            std::string notes;
            std::stringstream pitches(token.substr(0, slash));
            for (std::string pitch; std::getline(pitches, pitch, ',');) {
                // The other end of a tie lies one note length away. Ties cross at most one bar here.
                const auto end = [&](const char *side, const std::string &way) {
                    return "<Spanner type=\"Tie\">" + std::string(side == std::string("next") ? "<Tie></Tie>" : "") +
                           tag(side, tag("location", way)) + "</Spanner>";
                };
                const Fraction way = Fraction{1, value} * (dotted ? Fraction{3, 2} : Fraction{1});
                static const int line[] = {14, 21, 16, 11, 18, 13, 20, 15, 22, 17, 12, 19};
                notes += tag("Note", (tieBack ? end("prev", tag("fractions", (-way).text())) : "") +
                                         (tie ? end("next", tag("fractions", way.text())) : "") + tag("pitch", pitch) +
                                         tag("tpc", std::to_string(line[std::stoi(pitch) % 12])));
            }
            out += tag("Chord", length + (grace ? "<acciaccatura/>" : "") +
                                    notes + (rolled ? tag("Arpeggio", tag("subtype", "0")) : "")) + "\n";
        }
    }
    return out;
}
} // namespace

std::string buildScore(const std::vector<Bar> &bars, const std::string &version, const std::string &title) {
    const auto staves = bars.front().staves.size();
    std::string part;
    for (std::size_t s = 0; s < staves; ++s)
        part += "<Staff><StaffType group=\"pitched\"><name>stdNormal</name></StaffType>" +
                std::string(s == 0 && staves > 1 ? "<bracket type=\"1\" span=\"2\" col=\"0\" visible=\"1\"/><barLineSpan>1</barLineSpan>" : "") +
                (s ? "<defaultClef>F</defaultClef>" : "") + "</Staff>\n";
    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<museScore version=\"" + version + "\">\n"
                      "<programVersion>4.7.8</programVersion>\n<Score>\n<Division>480</Division>\n"
                      "<metaTag name=\"workTitle\">" + title + "</metaTag>\n"
                      "<Part id=\"1\">" + part +
                      "<trackName>Piano</trackName><Instrument id=\"piano\"><longName>Piano</longName>"
                      "<trackName>Piano</trackName><instrumentId>keyboard.piano</instrumentId>"
                      "<clef staff=\"2\">F</clef><Channel><program value=\"0\"/></Channel></Instrument></Part>\n";
    for (std::size_t s = 0; s < staves; ++s) {
        out += "<Staff id=\"" + std::to_string(s + 1) + "\">\n";
        if (s == 0)
            out += "<VBox><height>10</height><Text><style>title</style><text>" + title + "</text></Text></VBox>\n";
        for (std::size_t b = 0; b < bars.size(); ++b) {
            const auto &bar = bars[b];
            out += bar.length.empty() ? "<Measure>\n" : "<Measure len=\"" + bar.length + "\">\n";
            out += s == 0 ? bar.frame + "\n" : "";
            std::stringstream voices(bar.staves[s]);
            bool first = b == 0;
            for (std::string voice; std::getline(voices, voice, '|');) {
                out += "<voice>\n";
                if (first)
                    out += "<TimeSig><sigN>4</sigN><sigD>4</sigD></TimeSig>\n";
                first = false;
                out += buildVoice(voice) + "</voice>\n";
            }
            out += "</Measure>\n";
        }
        out += "</Staff>\n";
    }
    return out + "</Score>\n</museScore>\n";
}

std::vector<std::uint8_t> buildMidi(std::vector<Played> notes, const std::vector<nuance::Press> &pedal) {
    struct Event {
        long tick;
        int status, a, b;
    };
    std::vector<Event> events;
    const auto tick = [](double seconds) { return std::lround(seconds * 960); }; // 480 to a beat at 120
    for (const auto &n : notes) {
        events.push_back({tick(n.start), 0x90, n.pitch, n.velocity});
        events.push_back({std::max(tick(n.start) + 1, tick(n.stop)), 0x80, n.pitch, 0});
    }
    for (const auto &p : pedal) {
        events.push_back({tick(p.start), 0xb0, 64, 127});
        events.push_back({tick(p.stop), 0xb0, 64, 0});
    }
    std::ranges::stable_sort(events, [](const Event &x, const Event &y) {
        return x.tick != y.tick ? x.tick < y.tick : x.status < y.status;
    });
    std::vector<std::uint8_t> track;
    const auto variable = [&](long value) {
        std::uint8_t bytes[4];
        int n = 0;
        do
            bytes[n++] = static_cast<std::uint8_t>(value & 0x7f);
        while (value >>= 7);
        while (n--)
            track.push_back(static_cast<std::uint8_t>(bytes[n] | (n ? 0x80 : 0)));
    };
    long now = 0;
    for (const auto &e : events) {
        variable(e.tick - now);
        now = e.tick;
        for (int byte : {e.status, e.a, e.b})
            track.push_back(static_cast<std::uint8_t>(byte));
    }
    track.insert(track.end(), {0, 0xff, 0x2f, 0});
    std::vector<std::uint8_t> out{'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 480 >> 8, 480 & 255, 'M', 'T', 'r', 'k'};
    for (int shift : {24, 16, 8, 0})
        out.push_back(static_cast<std::uint8_t>(track.size() >> shift));
    out.insert(out.end(), track.begin(), track.end());
    return out;
}

// A perfect alignment of a score with nothing: only the order and the strikes.
nuance::Alignment planOf(const nuance::Score &score) {
    nuance::Performance silence;
    // Any performance will do, since only the plan is used.
    for (const auto &note : score.notes)
        silence.sounds.push_back({note.tick.beats(), note.tick.beats() + 1, note.pitch, 64});
    std::ranges::sort(silence.sounds, {}, &nuance::Sound::start);
    auto plan = nuance::align(score, silence);
    for (auto &strike : plan.strikes)
        strike.sound = -1;
    return plan;
}

Recording perform(const nuance::Score &score, const nuance::Alignment &plan, const Player &player) {
    std::mt19937 random(player.seed);
    std::uniform_real_distribution<double> even(0, 1);
    std::normal_distribution<double> normal(0, 1);
    Recording out;
    // The tempo swings slowly around its middle, and each beat has a mind of its own.
    std::vector<double> beats{0};
    const double end = plan.starts.back().beats();
    for (double b = 0; b <= end + 8; b += .25) {
        const double swing = std::sin(b / 9.) * player.rubato + std::sin(b / 2.3) * player.rubato / 3;
        beats.push_back(beats.back() + .25 * player.beat * (1 + swing + .15 * player.rubato * normal(random)));
    }
    const auto time = [&](double beat) {
        const auto i = static_cast<std::size_t>(beat * 4);
        return .4 + beats[i] + (beats[i + 1] - beats[i]) * (beat * 4 - static_cast<double>(i));
    };
    std::vector<std::pair<Played, int>> notes;
    for (std::size_t s = 0; s < plan.strikes.size(); ++s) {
        const auto &strike = plan.strikes[s];
        const auto &note = score.notes[static_cast<std::size_t>(strike.notes.front())];
        double start = time(strike.at.beats()) + std::abs(normal(random)) * player.spread;
        const double stop = time((strike.at + note.length).beats()) - .02;
        if (strike.attack == nuance::Attack::Rolled)
            start += .03 * strike.rank;
        if (strike.attack == nuance::Attack::GraceBefore)
            start -= .07;
        if (even(random) < player.missing)
            continue;
        const double arch = std::sin(strike.at.beats() / 7.) * 18 + (strike.pitch - 60) * .4;
        const int velocity = std::clamp(static_cast<int>(64 + arch + 5 * normal(random)), 15, 120);
        const bool slip = even(random) < player.wrong;
        notes.push_back({{start, std::max(start + .03, stop), strike.pitch + (slip ? 1 : 0), velocity},
                         slip ? -1 : static_cast<int>(s)});
    }
    std::ranges::stable_sort(notes, {}, [](const auto &n) { return n.first.start; });
    for (const auto &[note, strike] : notes) {
        out.notes.push_back(note);
        out.strikeOf.push_back(strike);
    }
    if (player.pedal)
        for (std::size_t t = 0; t + 1 < plan.starts.size(); ++t)
            out.pedal.push_back({time(plan.starts[t].beats()) + .09, time(plan.starts[t + 1].beats()) + .02});
    return out;
}

std::vector<Bar> samplePiece() {
    // Eight bars of harmony. The right hand sings, the left hand rolls through the chord.
    struct Harmony {
        int bass;
        int chord[3];
    };
    static const Harmony way[] = {{45, {57, 60, 64}}, {41, {57, 60, 65}}, {48, {55, 60, 64}}, {43, {55, 59, 62}},
                                  {45, {57, 60, 64}}, {38, {57, 62, 65}}, {40, {56, 59, 64}}, {45, {57, 60, 64}}};
    const auto n = [](int pitch) { return std::to_string(pitch); };
    const auto dynamic = [](const char *name, int velocity) {
        return tag("Dynamic", tag("subtype", name) + tag("velocity", std::to_string(velocity))) + " ";
    };
    const auto spanner = [](const std::string &type, const std::string &body, const std::string &way) {
        return "<Spanner type=\"" + type + "\">" + tag(type, body) + tag("next", tag("location", way)) + "</Spanner> ";
    };
    const auto spannerEnd = [](const std::string &type, const std::string &way) {
        return "<Spanner type=\"" + type + "\">" + tag("prev", tag("location", way)) + "</Spanner> ";
    };
    std::vector<Bar> bars;
    for (int b = 0; b < 32; ++b) {
        const auto &h = way[b % 8];
        const int lift = b / 8 == 2 ? 12 : b / 8 == 3 ? 5 : 0; // the third part sings higher
        const auto top = [&](int i) { return h.chord[i % 3] + 12 * (1 + i / 3) + lift; };
        std::string right, left;
        switch (b % 4) {
        case 0: right = n(top(2)) + "/4. " + n(top(1)) + "/8 " + n(top(0)) + "/4 " + n(top(1)) + "/4 "; break;
        case 1: right = n(top(2)) + "/8 " + n(top(3)) + "/8 " + n(top(2)) + "/4 3:2[ " + n(top(2)) + "/8 " +
                        n(top(1)) + "/8 " + n(top(0)) + "/8 ] " + n(top(1)) + "/4 "; break;
        case 2: right = n(top(0)) + "," + n(top(2)) + "/4 " + n(top(1)) + "/8 " + n(top(2)) + "/8 " + n(top(3)) +
                        "/8. " + n(top(2)) + "/16 " + n(top(1)) + "/4 "; break;
        default: right = "g" + n(top(2) + 2) + "/8 " + n(top(0)) + "," + n(top(1)) + "," + n(top(2)) + "/2a " +
                         n(top(1)) + "/4 r/8 " + n(top(0)) + "/8 "; break;
        }
        for (int i : {0, 1, 2, 1, 0, 1, 2, 1})
            left += (i == 0 ? n(h.bass) : n(h.chord[i])) + "/8 ";
        if (b == 0)
            right = "<Tempo><tempo>1.6</tempo><followText>1</followText><text>Andante <sym>metNoteQuarterUp</sym> = "
                    "96</text></Tempo> " + dynamic("mp", 64) + right;
        if (b == 8)
            right = dynamic("mf", 80) + right;
        if (b == 16)
            right = dynamic("f", 96) + right;
        if (b == 24)
            right = dynamic("p", 49) + right;
        if (b % 8 == 6)
            right = spanner("HairPin", tag("subtype", b == 14 ? "0" : "1"), tag("measures", "1")) + right;
        if (b % 8 == 7)
            right = spannerEnd("HairPin", tag("measures", "-1")) + right;
        if (b == 31) {
            right = "<Fermata><subtype>fermataAbove</subtype><timeStretch>2</timeStretch></Fermata> " + n(top(0)) +
                    "," + n(top(1)) + "," + n(top(2)) + "/1a ";
            left = n(h.bass - 12) + "," + n(h.bass) + "/1 ";
        }
        left = spanner("Pedal", "<beginText>&lt;sym&gt;keyboardPedalPed&lt;/sym&gt;</beginText>", tag("measures", "1")) + left;
        if (b)
            left = spannerEnd("Pedal", tag("measures", "-1")) + left;
        Bar bar{{right, left}, "", ""};
        if (b == 8)
            bar.frame = "<startRepeat/>";
        if (b == 15)
            bar.frame = "<endRepeat>2</endRepeat>";
        if (b % 4 == 3 && b < 31)
            bar.frame += "<LayoutBreak><subtype>line</subtype></LayoutBreak>";
        bars.push_back(std::move(bar));
    }
    bars.back().staves[1] += spannerEnd("Pedal", tag("measures", "0"));
    // The last line ends with the piece instead of a bar that does not exist.
    auto &last = bars.back().staves[1];
    const auto wrong = last.find("<next>");
    last.replace(wrong, last.find("</next>") - wrong, "<next>" + tag("location", tag("fractions", "1/1")));
    const auto end = last.rfind("<prev>");
    last.replace(end, last.find("</prev>", end) - end, "<prev>" + tag("location", tag("fractions", "-1/1")));
    return bars;
}
