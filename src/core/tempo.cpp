// Draws a line of tempo marks through the moments of the performance.
#include "nuance.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace nuance {
namespace {
using std::size_t;
constexpr double fastest = 600, slowest = 6; // beats per minute that a mark may ask for
constexpr double nearby = 6;                 // beats that tell the tempo around a place

struct Moment {
    Fraction tick;   // written
    double beat = 0, time = 0;
    double price = 1; // of a tempo mark at this place
    bool needed = false;
};

// Seconds per beat before (way < 0) or behind the onset i.
double paceAround(const std::vector<const Onset *> &heard, const std::vector<double> &times, size_t i, int way) {
    size_t j = i;
    const auto far = [&] { return std::abs((heard[j]->at - heard[i]->at).beats()); };
    while ((way < 0 ? j > 0 : j + 1 < heard.size()) && far() < nearby)
        j = way < 0 ? j - 1 : j + 1;
    return j == i ? 0 : std::abs(times[j] - times[i]) / far();
}

// The performance as the score needs it: without music that is not in the score, and
// with a natural time for passages that were not played.
class Timeline {
  public:
    Timeline(const Performance &performance, const Alignment &a) {
        std::vector<const Onset *> heard;
        std::vector<char> used(performance.sounds.size());
        for (const auto &onset : a.onsets)
            if (onset.heard)
                heard.push_back(&onset);
        for (const auto &strike : a.strikes)
            if (strike.sound >= 0)
                used[static_cast<size_t>(strike.sound)] = 1;
        std::vector<double> original;
        for (const auto *onset : heard)
            original.push_back(onset->time);
        double shift = 0;
        for (size_t i = 0; i < heard.size(); ++i) {
            if (i) {
                const double beats = (heard[i]->at - heard[i - 1]->at).beats();
                const double time = original[i] - original[i - 1];
                const double left = paceAround(heard, original, i - 1, -1), right = paceAround(heard, original, i, 1);
                const double usual = left && right ? (left + right) / 2 : left + right;
                const int missing = heard[i]->first - heard[i - 1]->last;
                int foreign = 0;
                for (auto s = std::ranges::upper_bound(performance.sounds, original[i - 1] + .1, {}, &Sound::start);
                     s != performance.sounds.end() && s->start < original[i] - .1; ++s)
                    foreign += !used[static_cast<size_t>(s - performance.sounds.begin())];
                // Only clear cases count. Players do rush and linger, and that is what this is about.
                const bool leftOut = missing >= 8 && beats >= 4 && time < .3 * usual * beats;
                const bool putIn = foreign >= 16 && time > 4 * usual * beats;
                if (usual > 0 && (leftOut || putIn))
                    shift += usual * beats - time;
            }
            points.push_back({heard[i]->at.beats(), original[i] + shift});
        }
        front = paceAround(heard, original, 0, 1);
        back = paceAround(heard, original, heard.size() - 1, -1);
    }
    double operator()(double beat) const {
        if (beat <= points.front().first)
            return points.front().second + (beat - points.front().first) * front;
        if (beat >= points.back().first)
            return points.back().second + (beat - points.back().first) * back;
        const auto right = std::ranges::upper_bound(points, beat, {}, &std::pair<double, double>::first);
        const auto left = right - 1;
        return left->second + (beat - left->first) * (right->second - left->second) / (right->first - left->first);
    }

  private:
    std::vector<std::pair<double, double>> points;
    double front = .5, back = .5;
};

// Marks are easiest to live with on bar lines, then on beats.
double priceOf(const Measure &measure, Fraction inside) {
    if (inside == Fraction{})
        return 1;
    const auto part = [&](Fraction unit) { return inside.num * unit.den % (inside.den * unit.num) == 0; };
    return part(measure.beat) ? 1.15 : part(measure.beat * Fraction{1, 2}) ? 1.4 : 1.7;
}

// The written score as one line in time. A passage that is played several times gets
// the average of all times.
std::vector<Moment> writtenLine(const Score &score, const Performance &performance, const Alignment &a,
                                bool firstTimeOnly) {
    const Timeline timeline(performance, a);
    const auto count = score.measures.size();
    std::vector<std::vector<size_t>> turns(count);
    std::vector<std::map<Fraction, char>> places(count);
    for (size_t t = 0; t < a.order.size(); ++t) {
        const auto m = static_cast<size_t>(a.order[t]);
        if (!firstTimeOnly || turns[m].empty())
            turns[m].push_back(t);
        places[m][{}] = 1;
    }
    for (const auto &onset : a.onsets)
        if (onset.heard) {
            const auto turn = static_cast<size_t>(onset.turn);
            places[static_cast<size_t>(a.order[turn])][onset.at - a.starts[turn]] = 1;
        }
    std::vector<Moment> line;
    double time = 0;
    bool broken = true; // the measure before is not the one that is played before
    for (size_t m = 0; m < count; ++m) {
        const auto &measure = score.measures[m];
        if (turns[m].empty()) {
            broken = true;
            continue;
        }
        for (auto place = places[m].begin(); place != places[m].end(); ++place) {
            const auto next = std::next(place);
            const auto from = place->first, to = next == places[m].end() ? measure.length : next->first;
            const auto tick = measure.tick + from;
            line.push_back({tick, tick.beats(), time, priceOf(measure, from), broken});
            broken = false;
            double sum = 0;
            for (auto t : turns[m])
                sum += timeline((a.starts[t] + to).beats()) - timeline((a.starts[t] + from).beats());
            time += sum / static_cast<double>(turns[m].size());
        }
        // A jump away from here needs a mark where the music goes on.
        for (auto t : turns[m])
            if (t + 1 < a.order.size() && a.order[t + 1] != static_cast<int>(m) + 1)
                broken = true;
        if (m + 1 < count)
            for (auto t : turns[m + 1])
                if (t && a.order[t - 1] != static_cast<int>(m))
                    broken = true;
        if (m + 1 == count || turns[m + 1].empty())
            line.push_back({measure.tick + measure.length, (measure.tick + measure.length).beats(), time, 0, true});
    }
    return line;
}

// Places so close in time that no tempo could tell them apart become one.
std::vector<Moment> playable(const std::vector<Moment> &line) {
    std::vector<Moment> out;
    for (const auto &m : line) {
        while (!out.empty() && !out.back().needed) {
            const double bpm = 60 * (m.beat - out.back().beat) / std::max(1e-9, m.time - out.back().time);
            if (bpm <= fastest && bpm >= slowest)
                break;
            if (!m.needed && m.price >= out.back().price)
                break;
            out.pop_back();
        }
        if (!out.empty() && !m.needed) {
            const double bpm = 60 * (m.beat - out.back().beat) / std::max(1e-9, m.time - out.back().time);
            if (bpm > fastest || bpm < slowest)
                continue;
        }
        out.push_back(m);
    }
    return out;
}

// The end of the last chord: as long as the keys stayed down, within reason.
double lastPace(const Performance &performance, const Alignment &a, const Score &score, double usual) {
    for (auto onset = a.onsets.rbegin(); onset != a.onsets.rend(); ++onset) {
        if (!onset->heard)
            continue;
        double held = 0, beats = 0;
        for (int i = onset->first; i < onset->last; ++i) {
            const auto &strike = a.strikes[static_cast<size_t>(i)];
            if (strike.sound < 0)
                continue;
            const auto &sound = performance.sounds[static_cast<size_t>(strike.sound)];
            held = std::max(held, sound.stop - sound.start);
            for (int n : strike.notes)
                beats = std::max(beats, score.notes[static_cast<size_t>(n)].length.beats());
        }
        return beats > 0 ? std::clamp(held / beats, usual, 3 * usual) : usual;
    }
    return usual;
}
} // namespace

TempoFit fitTempo(const Score &score, const Performance &performance, const Alignment &a, double tolerance,
                  bool firstTimeOnly) {
    const auto all = writtenLine(score, performance, a, firstTimeOnly);
    const auto line = playable(all);
    const auto count = line.size();
    // The cheapest chain of marks. A line from one place to another is allowed when
    // every place between them stays within the tolerance.
    std::vector<double> cost(count, std::numeric_limits<double>::max());
    std::vector<size_t> from(count);
    cost[0] = 0;
    for (size_t i = 0; i + 1 < count; ++i) {
        double low = 0, high = std::numeric_limits<double>::max(); // slopes that suit all places so far
        for (size_t k = i + 1; k < count && low <= high; ++k) {
            const double way = line[k].beat - line[i].beat, time = line[k].time - line[i].time;
            const double slope = time / way;
            if ((slope >= low && slope <= high) || k == i + 1) {
                if (const double sum = cost[i] + line[i].price; sum < cost[k])
                    cost[k] = sum, from[k] = i;
            }
            if (line[k].needed)
                break;
            low = std::max(low, (time - tolerance) / way);
            high = std::min(high, (time + tolerance) / way);
        }
    }
    std::vector<size_t> chain;
    for (size_t k = count - 1; k; k = from[k])
        chain.push_back(k);
    chain.push_back(0);
    std::ranges::reverse(chain);

    TempoFit fit;
    std::vector<std::pair<size_t, double>> paces; // where, seconds per beat
    for (size_t n = 0; n + 1 < chain.size(); ++n) {
        const auto &left = line[chain[n]], &right = line[chain[n + 1]];
        const double pace = (right.time - left.time) / (right.beat - left.beat);
        paces.push_back({chain[n], std::clamp(pace, 60 / 999., 60 / 5.)});
    }
    for (const auto &[at, pace] : paces) {
        // Stored in beats per second with six decimals, so rounding here does not add up.
        const double bpm = 60 / pace;
        if (fit.marks.empty() || std::abs(fit.marks.back().bpm - bpm) > .005)
            fit.marks.push_back({line[at].tick, bpm});
    }
    // How far the written tempo is from the performance, chord by chord.
    size_t p = 0;
    for (const auto &m : all) {
        while (p + 1 < paces.size() && line[paces[p + 1].first].beat <= m.beat)
            ++p;
        const auto &start = line[paces[p].first];
        fit.places.push_back(m.tick);
        fit.errors.push_back(std::abs(start.time + (m.beat - start.beat) * paces[p].second - m.time));
    }
    // The last chord comes last in the playback only when it is the last one written.
    const auto &last = a.onsets.back();
    if (last.heard && !fit.marks.empty() && a.order.back() + 1 == static_cast<int>(score.measures.size())) {
        const auto turn = static_cast<size_t>(last.turn);
        const auto tick = score.measures[static_cast<size_t>(a.order[turn])].tick + (last.at - a.starts[turn]);
        const double usual = 60 / fit.marks.back().bpm;
        const double pace = lastPace(performance, a, score, usual);
        if (tick >= fit.marks.back().tick && pace > usual * 1.02) {
            if (tick == fit.marks.back().tick)
                fit.marks.pop_back();
            fit.marks.push_back({tick, 60 / pace});
        }
    }
    return fit;
}
} // namespace nuance
