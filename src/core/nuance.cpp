#include "nuance.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

namespace nuance {
using std::size_t;

namespace {
double median(std::vector<double> &values) {
    if (values.empty())
        return 0;
    const auto place = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::ranges::nth_element(values, place);
    return values.size() % 2 ? *place : (*std::max_element(values.begin(), place) + *place) / 2;
}

void report(const Score &score, Result &r) {
    const auto &a = r.alignment;
    r.measures.assign(score.measures.size(), {});
    for (const auto &strike : a.strikes) {
        auto &m = r.measures[static_cast<size_t>(a.order[static_cast<size_t>(strike.turn)])];
        ++m.strikes;
        if (strike.sound < 0)
            continue;
        const double velocity = r.touch.velocities[static_cast<size_t>(strike.sound)];
        m.soft = m.matched ? std::min(m.soft, velocity) : velocity;
        m.loud = std::max(m.loud, velocity);
        m.velocity += velocity;
        ++m.matched;
    }
    std::vector<bool> played(r.measures.size());
    for (int m : a.order)
        played[static_cast<size_t>(m)] = true;
    size_t mark = 0;
    for (size_t i = 0; i < r.measures.size(); ++i) {
        auto &m = r.measures[i];
        if (m.matched)
            m.velocity /= m.matched;
        if (!played[i] || r.tempos.empty())
            continue;
        // Average the time spent at each written tempo. Keep the extremes as
        // well: a fast and a slow eighth can cancel in the bar average.
        const auto &bar = score.measures[i];
        auto tick = bar.tick;
        const auto end = bar.tick + bar.length;
        double seconds = 0;
        while (tick < end) {
            while (mark + 1 < r.tempos.size() && r.tempos[mark + 1].tick <= tick)
                ++mark;
            const auto next = mark + 1 < r.tempos.size() ? std::min(end, r.tempos[mark + 1].tick) : end;
            const double bpm = r.tempos[mark].bpm;
            m.slow = m.slow ? std::min(m.slow, bpm) : bpm;
            m.fast = std::max(m.fast, bpm);
            seconds += (next - tick).beats() * 60 / bpm;
            tick = next;
        }
        if (seconds > 0)
            m.bpm = 60 * bar.length.beats() / seconds;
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
    void zero(int element, const std::string &property);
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

void Writer::zero(int element, const std::string &property) {
    const auto &d = s.document;
    const auto &e = d[element];
    const auto text = "<" + property + ">0</" + property + ">";
    if (const int old = d.child(element, property); old >= 0)
        edits.replace(d[old].begin, d[old].end, text);
    else if (e.innerBegin == e.end) // Keep attributes when expanding a self-closing symbol.
        edits.replace(e.end - 2, e.end, ">" + text + "</" + std::string(e.name) + ">");
    else
        edits.insert(e.innerBegin, text);
}

void Writer::silence() {
    for (const auto &symbol : s.symbols) {
        // Percussion gets no new velocities and keeps its marks.
        const bool concerned = symbol.part >= 0 && (o.part < 0 ? !s.parts[static_cast<size_t>(symbol.part)].drums
                                                               : symbol.part == o.part);
        switch (symbol.kind) {
        case Symbol::Dynamics:
            if (o.velocity && concerned)
                zero(symbol.element, "play");
            break;
        case Symbol::Pedal:
            if (r.writesPedal && concerned)
                zero(symbol.element, "play");
            break;
        case Symbol::Tempo:
        case Symbol::Fermata:
            if (o.tempo)
                zero(symbol.element, "play");
            break;
        case Symbol::Pause: // has no switch of its own, but a length
            if (o.tempo)
                zero(symbol.element, "pause");
            break;
        }
    }
}

void Writer::velocities() {
    const auto &d = s.document;
    for (size_t i = 0; i < s.notes.size(); ++i) {
        const int value = r.velocities[i], note = s.notes[i].element;
        if (r.spare[i])
            zero(note, "play");
        if (!value)
            continue;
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
    return interpret(score, performance, options, align(score, performance, options.part));
}

Result interpret(const Score &score, const Performance &performance, const Options &options, Alignment alignment) {
    Result r;
    r.alignment = std::move(alignment);
    r.spare = findSpare(score, r.alignment);
    r.touch = widen(performance, r.alignment, options.velocity ? options.widen : 0);
    r.velocities = fitVelocities(score, r.touch, r.alignment, r.spare, options.firstTimeOnly);
    auto fit = fitTempo(score, performance, r.alignment, options.tolerance, options.firstTimeOnly);
    r.tempos = std::move(fit.marks);
    r.typicalError = median(fit.errors);
    r.largestError = fit.errors.empty() ? 0 : std::ranges::max(fit.errors);
    r.writesPedal = options.pedal == Options::Pedals::Always ||
                    (options.pedal == Options::Pedals::WhenPlayed && performance.hasPedal);
    if (r.writesPedal)
        r.pedals = fitPedal(score, performance, r.alignment, pedalPart(score, options.part));
    report(score, r);
    return r;
}

std::string write(const Score &score, const Result &result, const Options &options) {
    return Writer(score, result, options).run();
}
} // namespace nuance
