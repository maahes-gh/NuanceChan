#include "nuance.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

namespace nuance {
using std::size_t;

namespace {
double at(std::vector<double> values, double share) {
    if (values.empty())
        return 0;
    const auto place = values.begin() + static_cast<std::ptrdiff_t>(share * static_cast<double>(values.size() - 1));
    std::ranges::nth_element(values, place);
    return *place;
}

void report(const Score &score, const Performance &performance, Result &r) {
    const auto &a = r.alignment;
    r.measures.assign(score.measures.size(), {});
    for (const auto &strike : a.strikes) {
        auto &m = r.measures[static_cast<size_t>(a.order[static_cast<size_t>(strike.turn)])];
        ++m.strikes;
        if (strike.sound < 0)
            continue;
        const double velocity = performance.sounds[static_cast<size_t>(strike.sound)].velocity;
        m.soft = m.matched ? std::min(m.soft, velocity) : velocity;
        m.loud = std::max(m.loud, velocity);
        m.velocity += velocity;
        ++m.matched;
    }
    std::vector<double> time(r.measures.size());
    std::vector<int> turns(r.measures.size());
    for (size_t t = 0; t < a.order.size(); ++t) {
        const auto m = static_cast<size_t>(a.order[t]);
        time[m] += a.timeAt(a.starts[t + 1]) - a.timeAt(a.starts[t]);
        ++turns[m];
    }
    for (size_t i = 0; i < r.measures.size(); ++i) {
        auto &m = r.measures[i];
        if (m.matched)
            m.velocity /= m.matched;
        if (turns[i] && time[i] > 0)
            m.bpm = 60 * score.measures[i].length.beats() * turns[i] / time[i];
    }
    r.strikes = static_cast<int>(a.strikes.size());
    r.matched = a.matched();
}

// The part that gets the pedal: the one that has one in the score, or else the one
// with the most staves, which is the piano.
int pedalPart(const Score &score, int wanted) {
    if (wanted >= 0)
        return wanted;
    std::vector<int> weight;
    for (const auto &part : score.parts)
        weight.push_back(part.drums ? -1 : part.staves);
    for (const auto &symbol : score.symbols)
        if (auto &w = weight[static_cast<size_t>(std::max(0, symbol.part))]; symbol.kind == Symbol::Pedal && w >= 0)
            w += 100;
    return static_cast<int>(std::ranges::max_element(weight) - weight.begin());
}

class Writer {
  public:
    Writer(const Score &score, const Result &result, const Options &options) : s(score), r(result), o(options) {}
    std::string run();

  private:
    void mute(int element);
    void silence();
    void velocities();
    void put(Fraction tick, int part, bool atEnd, const std::string &text);
    static std::string location(Fraction by) {
        return "<location><fractions>" + by.text() + "</fractions></location>";
    }
    std::string span(const char *side, Fraction from, Fraction to) const;
    std::pair<int, Fraction> placeOf(Fraction tick) const;

    const Score &s;
    const Result &r;
    const Options &o;
    Edits edits;
};

const std::string mark = "<visible>0</visible><color r=\"" + std::to_string(markColor[0]) + "\" g=\"" +
                         std::to_string(markColor[1]) + "\" b=\"" + std::to_string(markColor[2]) + "\" a=\"255\"/>";

void Writer::mute(int element) {
    const auto &d = s.document;
    const auto &e = d[element];
    if (const int play = d.child(element, "play"); play >= 0)
        edits.replace(d[play].begin, d[play].end, "<play>0</play>");
    else if (e.innerBegin == e.end) // <Fermata/>
        edits.replace(e.begin, e.end, "<" + std::string(e.name) + "><play>0</play></" + std::string(e.name) + ">");
    else
        edits.insert(e.innerBegin, "<play>0</play>");
}

void Writer::silence() {
    const auto &d = s.document;
    for (const auto &symbol : s.symbols) {
        // Percussion gets no new velocities and keeps its marks.
        const bool concerned = symbol.part >= 0 && (o.part < 0 ? !s.parts[static_cast<size_t>(symbol.part)].drums
                                                               : symbol.part == o.part);
        switch (symbol.kind) {
        case Symbol::Dynamics:
            if (o.velocity && concerned)
                mute(symbol.element);
            break;
        case Symbol::Pedal:
            if (r.writesPedal && concerned)
                mute(symbol.element);
            break;
        case Symbol::Tempo:
        case Symbol::Fermata:
            if (o.tempo)
                mute(symbol.element);
            break;
        case Symbol::Pause: // has no switch of its own, but a length
            if (!o.tempo)
                break;
            if (const int pause = d.child(symbol.element, "pause"); pause >= 0)
                edits.replace(d[pause].begin, d[pause].end, "<pause>0</pause>");
            else
                edits.insert(d[symbol.element].innerBegin, "<pause>0</pause>");
            break;
        }
    }
}

void Writer::velocities() {
    const auto &d = s.document;
    for (size_t i = 0; i < s.notes.size(); ++i) {
        const int value = r.velocities[i];
        if (!value)
            continue;
        const int note = s.notes[i].element;
        const auto text = "<velocity>" + std::to_string(value) + "</velocity>";
        if (const int old = d.child(note, "velocity"); old >= 0) {
            edits.replace(d[old].begin, d[old].end, text);
        } else {
            // Behind the last child, so the layout of the file stays readable.
            int last = -1;
            for (int c : d.children(note))
                last = c;
            edits.insert(last >= 0 ? d[last].end : d[note].innerBegin, text);
        }
    }
}

// The measure of a tick and the way into it. The end of the score is inside the last one.
std::pair<int, Fraction> Writer::placeOf(Fraction tick) const {
    const int m = s.measureAt(tick);
    return {m, tick - s.measures[static_cast<size_t>(m)].tick};
}

// Writes a symbol in front of the chord or rest at this place. When there is none in
// the first voice, a location leads there and back, the way MuseScore does it.
void Writer::put(Fraction tick, int part, bool atEnd, const std::string &text) {
    const auto &anchors = s.measures[static_cast<size_t>(placeOf(tick).first)].anchors[static_cast<size_t>(part)];
    if (anchors.empty())
        return;
    // The last anchor is the end of the voice. Only lines may end there.
    const auto usable = anchors.size() - (atEnd || anchors.size() == 1 ? 0 : 1);
    size_t best = 0;
    for (size_t i = 0; i < usable; ++i)
        if (anchors[i].tick <= tick)
            best = i;
    const auto away = tick - anchors[best].tick;
    edits.insert(anchors[best].offset, away == Fraction{} ? text : location(away) + text + location(-away));
}

std::string Writer::span(const char *side, Fraction from, Fraction to) const {
    const auto [m, inside] = placeOf(from);
    const auto [n, there] = placeOf(to);
    std::string text = std::string("<") + side + "><location>";
    if (n != m)
        text += "<measures>" + std::to_string(n - m) + "</measures>";
    if (there != inside)
        text += "<fractions>" + (there - inside).text() + "</fractions>";
    return text + "</location></" + side + ">";
}

std::string Writer::run() {
    for (const auto &old : s.leftovers)
        if (old.pedal ? r.writesPedal : o.tempo)
            edits.replace(old.begin, old.end, "");
    silence();
    if (o.velocity)
        velocities();
    if (r.writesPedal) {
        // At one place the old line ends before the new one starts.
        std::map<std::pair<Fraction, int>, std::string> lines;
        for (const auto &pedal : r.pedals) {
            auto &end = lines[{pedal.to, pedal.part}];
            end = "<Spanner type=\"Pedal\">" + span("prev", pedal.to, pedal.from) + "</Spanner>" + end;
            lines[{pedal.from, pedal.part}] += "<Spanner type=\"Pedal\"><Pedal>" + mark + "</Pedal>" +
                                               span("next", pedal.from, pedal.to) + "</Spanner>";
        }
        for (const auto &[place, text] : lines)
            put(place.first, place.second, place.first == s.end(), text);
    }
    if (o.tempo)
        for (const auto &tempo : r.tempos) {
            char speed[32], shown[32];
            std::snprintf(speed, sizeof speed, "%.6f", tempo.bpm / 60);
            std::snprintf(shown, sizeof shown, "%.1f", tempo.bpm);
            put(tempo.tick, 0, false,
                "<Tempo><tempo>" + std::string(speed) + "</tempo>" + mark +
                    "<text><sym>metNoteQuarterUp</sym> = " + shown + "</text></Tempo>");
        }
    return edits.apply(s.document.text());
}
} // namespace

Result analyse(const Score &score, const Performance &performance, const Options &options) {
    Result r;
    r.alignment = align(score, performance, options.part);
    r.velocities = fitVelocities(score, performance, r.alignment, options.firstTimeOnly);
    auto fit = fitTempo(score, performance, r.alignment, options.tolerance, options.firstTimeOnly);
    r.tempos = std::move(fit.marks);
    r.typicalError = at(fit.errors, .5);
    r.largestError = at(fit.errors, 1);
    r.writesPedal = options.pedal == Options::Pedals::Always ||
                    (options.pedal == Options::Pedals::WhenPlayed && performance.hasPedal);
    if (r.writesPedal)
        r.pedals = fitPedal(score, performance, r.alignment, pedalPart(score, options.part));
    report(score, performance, r);
    return r;
}

std::string write(const Score &score, const Result &result, const Options &options) {
    return Writer(score, result, options).run();
}
} // namespace nuance
