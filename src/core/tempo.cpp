// Draws a line of tempo marks through the moments of the performance.
#include "nuance.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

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
    bool heard = false;
    double observed = 0; // time before smoothing, with the same repeat policy
};

// Seconds per beat before (way < 0) or behind the onset i.
double paceAround(const std::vector<const Onset *> &heard, const std::vector<double> &times, size_t i, int way) {
    size_t j = i;
    const auto far = [&] { return std::abs((heard[j]->at - heard[i]->at).beats()); };
    while ((way < 0 ? j > 0 : j + 1 < heard.size()) && far() < nearby)
        j = way < 0 ? j - 1 : j + 1;
    return j == i ? 0 : std::abs(times[j] - times[i]) / far();
}

// Fit the times themselves. A change in seconds per beat involves just three
// consecutive times, so the symmetric normal equations have two off-diagonals.
struct Row {
    double diagonal = 0, next = 0, second = 0, rhs = 0;
};

std::vector<double> solve(std::vector<Row> &rows) {
    const auto n = rows.size();
    for (size_t i = 0; i + 1 < n; ++i) {
        const auto &r = rows[i];
        auto &one = rows[i + 1];
        const double a = r.next / r.diagonal;
        one.diagonal -= a * r.next;
        one.next -= a * r.second;
        one.rhs -= a * r.rhs;
        if (i + 2 < n) {
            auto &two = rows[i + 2];
            const double b = r.second / r.diagonal;
            two.diagonal -= b * r.second;
            two.rhs -= b * r.rhs;
        }
    }
    std::vector<double> times(n + 2);
    for (size_t i = n; i-- > 0;) {
        const auto &r = rows[i];
        times[i] = (r.rhs - r.next * times[i + 1] - r.second * times[i + 2]) / r.diagonal;
    }
    times.resize(n);
    return times;
}

// Penalise changes of pace, not the speed itself. A constant tempo, however
// fast or slow, costs nothing. Distances are in quarter notes, not note counts.
std::vector<double> smoothTimes(const Alignment &a, const std::vector<const Onset *> &heard,
                                const std::vector<double> &raw, double tolerance) {
    const auto n = raw.size();
    if (n < 3 || tolerance <= 0)
        return raw;
    // Effective smoothing lengths for the three presets, in quarter notes.
    // A finer tolerance than the first preset tends towards exact interpolation.
    const double width = tolerance <= .01 ? .40 * std::pow(tolerance / .01, 2)
                                          : std::min(1.5, .40 * std::pow(tolerance / .01, .7));
    const double stiffness = std::pow(width, 4);
    std::vector<double> gap(n);
    std::vector<bool> hold(n);
    // A displacement at the start would shift the entire song. At a repeat
    // it would also be counted differently on the two sides of the jump.
    std::set<int> boundary;
    for (size_t t = 1; t < a.order.size(); ++t)
        if (a.order[t] != a.order[t - 1] + 1) {
            boundary.insert(a.order[t]);
            boundary.insert(a.order[t - 1] + 1);
        }
    for (size_t i = 1; i < n; ++i) {
        gap[i] = (heard[i]->at - heard[i - 1]->at).beats();
        const double seconds = raw[i] - raw[i - 1];
        if (seconds < .35)
            continue;
        // A long hold shifts everything after it. Keep the pause in its own
        // interval instead of spreading it over the notes on either side.
        const double usual = std::max(paceAround(heard, raw, i - 1, -1), paceAround(heard, raw, i, 1));
        const double expected = gap[i] * usual;
        hold[i] = usual > 0 && seconds > expected + std::max(.30, expected * .85);
    }
    // Half a second is a lot between fast notes and little in a broad ending. Below 120
    // beats per minute, changes and differences are measured relative to the pace.
    std::vector<double> slower(n);
    for (size_t i = 0; i < n; ++i) {
        const double before = paceAround(heard, raw, i, -1), behind = paceAround(heard, raw, i, 1);
        slower[i] = std::max(1., (before + behind) / (i == 0 || i + 1 == n ? 1 : 2) / .5);
    }
    std::vector<Row> penalty(n);
    for (size_t i = 1; i + 1 < n; ++i) {
        // A new pass can have its own pace. Joining slopes across the jump
        // would bend the end of the first pass towards the next one.
        const auto turn = static_cast<size_t>(heard[i]->turn);
        const bool jump = turn && a.order[turn] != a.order[turn - 1] + 1 && heard[i]->at == a.starts[turn];
        if (jump || hold[i] || hold[i + 1])
            continue;
        // Integral of squared change of pace on an irregular grid.
        const double left = 1 / gap[i], right = 1 / gap[i + 1], centre = -left - right;
        const double weight = stiffness * 2 / (gap[i] + gap[i + 1]) / (slower[i] * slower[i]);
        penalty[i - 1].diagonal += weight * left * left;
        penalty[i - 1].next += weight * left * centre;
        penalty[i - 1].second += weight * left * right;
        penalty[i].diagonal += weight * centre * centre;
        penalty[i].next += weight * centre * right;
        penalty[i + 1].diagonal += weight * right * right;
    }
    std::vector<double> weights(n);
    for (size_t i = 0; i < n; ++i) {
        // A run of short notes gets the same say as a few longer notes.
        const auto turn = static_cast<size_t>(heard[i]->turn);
        const bool fixed = i == 0 || i + 1 == n ||
                           (heard[i]->at == a.starts[turn] && boundary.contains(a.order[turn]));
        weights[i] = fixed ? 1000 : std::min(1., (gap[i] + gap[i + 1]) / 2);
    }
    auto times = raw;
    for (int pass = 0; pass < 4; ++pass) {
        auto rows = penalty;
        for (size_t i = 0; i < n; ++i) {
            // Huber weights limit the pull of an isolated early or late key.
            const double weight = weights[i] / std::max(1., std::abs(times[i] - raw[i]) / (.020 * slower[i]));
            rows[i].diagonal += weight;
            rows[i].rhs = weight * raw[i];
        }
        times = solve(rows);
    }
    return times;
}

// The performance as the score needs it: without music that is not in the score, and
// with a natural time for passages that were not played.
class Timeline {
  public:
    struct Times {
        double fitted = 0, observed = 0;
    };

    Timeline(const Performance &performance, const Alignment &a, double tolerance) {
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
        auto adjusted = original;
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
            adjusted[i] += shift;
        }
        const auto times = smoothTimes(a, heard, adjusted, tolerance);
        for (size_t i = 0; i < heard.size(); ++i)
            points.push_back({heard[i]->at.beats(), {times[i], adjusted[i]}});
        const auto last = heard.size() - 1;
        front = {paceAround(heard, times, 0, 1), paceAround(heard, adjusted, 0, 1)};
        back = {paceAround(heard, times, last, -1), paceAround(heard, adjusted, last, -1)};
    }
    double finalPace() const { return back.fitted; }

    Times operator()(double beat) const {
        const auto extend = [&](const Point &start, Times pace) {
            return Times{start.time.fitted + (beat - start.beat) * pace.fitted,
                         start.time.observed + (beat - start.beat) * pace.observed};
        };
        if (beat <= points.front().beat)
            return extend(points.front(), front);
        if (beat >= points.back().beat)
            return extend(points.back(), back);
        const auto right = std::ranges::upper_bound(points, beat, {}, &Point::beat);
        const auto left = right - 1;
        const double length = right->beat - left->beat;
        return extend(*left, {(right->time.fitted - left->time.fitted) / length,
                              (right->time.observed - left->time.observed) / length});
    }

  private:
    struct Point {
        double beat;
        Times time;
    };
    std::vector<Point> points;
    Times front, back;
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
std::vector<Moment> writtenLine(const Score &score, const Timeline &timeline, const Alignment &a,
                                bool firstTimeOnly) {
    const auto count = score.measures.size();
    std::vector<std::vector<size_t>> turns(count);
    std::vector<std::map<Fraction, char>> places(count);
    for (size_t t = 0; t < a.order.size(); ++t) {
        const auto m = static_cast<size_t>(a.order[t]);
        if (!firstTimeOnly || turns[m].empty())
            turns[m].push_back(t);
        places[m][{}] = 0;
    }
    for (const auto &onset : a.onsets)
        if (onset.heard) {
            const auto turn = static_cast<size_t>(onset.turn);
            const auto m = static_cast<size_t>(a.order[turn]);
            if (!firstTimeOnly || turns[m].front() == turn)
                places[m][onset.at - a.starts[turn]] = 1;
        }
    std::vector<Moment> line;
    Timeline::Times time;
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
            line.push_back({tick, tick.beats(), time.fitted, priceOf(measure, from), broken,
                            place->second != 0, time.observed});
            broken = false;
            const double visits = static_cast<double>(turns[m].size());
            for (auto t : turns[m]) {
                const auto start = timeline((a.starts[t] + from).beats());
                const auto end = timeline((a.starts[t] + to).beats());
                time.fitted += (end.fitted - start.fitted) / visits;
                time.observed += (end.observed - start.observed) / visits;
            }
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
            line.push_back({measure.tick + measure.length, (measure.tick + measure.length).beats(),
                            time.fitted, 0, true, false, time.observed});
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

// Only the last visit has no following attack to tell us how long the chord
// lasted. Count its extra duration once, even if this measure is repeated.
void finishChord(const Score &score, const Performance &performance, const Alignment &a,
                 const Timeline &timeline, bool firstTimeOnly, std::vector<TempoMark> &marks) {
    const auto &last = a.onsets.back();
    if (!last.heard || marks.empty() || a.order.back() + 1 != static_cast<int>(score.measures.size()))
        return;
    const auto turn = static_cast<size_t>(last.turn);
    const auto measure = a.order[turn];
    const auto visits = std::ranges::count(a.order, measure);
    if (firstTimeOnly && visits > 1)
        return;
    const auto tick = score.measures[static_cast<size_t>(measure)].tick + (last.at - a.starts[turn]);
    if (tick < marks.back().tick)
        return;
    double held = 0, beats = 0;
    for (int i = last.first; i < last.last; ++i) {
        const auto &strike = a.strikes[static_cast<size_t>(i)];
        if (strike.sound < 0)
            continue;
        const auto &sound = performance.sounds[static_cast<size_t>(strike.sound)];
        held = std::max(held, sound.stop - sound.start);
        for (int n : strike.notes)
            beats = std::max(beats, score.notes[static_cast<size_t>(n)].length.beats());
    }
    if (beats <= 0)
        return;
    const double usual = 60 / marks.back().bpm;
    const double base = visits > 1 ? timeline.finalPace() : usual;
    const double extra = std::max(0., held / beats - base) / static_cast<double>(visits);
    const double pace = std::min({usual + extra, 3 * usual, 60 / slowest});
    if (pace <= usual * 1.02)
        return;
    if (tick == marks.back().tick)
        marks.pop_back();
    marks.push_back({tick, 60 / pace});
}

// The cheapest chain of marks from the first place to the last. A line from one place to
// another is allowed when every place between them stays within the margin.
std::vector<size_t> cheapestChain(const std::vector<Moment> &line, double margin) {
    const auto count = line.size();
    std::vector<double> cost(count, std::numeric_limits<double>::max());
    std::vector<size_t> from(count);
    cost[0] = 0;
    for (size_t i = 0; i + 1 < count; ++i) {
        double low = 0, high = std::numeric_limits<double>::max(); // slopes that suit all places so far
        for (size_t k = i + 1; k < count && low <= high; ++k) {
            const double way = line[k].beat - line[i].beat, time = line[k].time - line[i].time;
            if ((time >= low * way && time <= high * way) || k == i + 1) {
                if (const double sum = cost[i] + line[i].price; sum < cost[k])
                    cost[k] = sum, from[k] = i;
            }
            if (line[k].needed)
                break;
            // An even performance has long lines, and a division takes longer than all the rest.
            if (time - margin > low * way)
                low = (time - margin) / way;
            if (time + margin < high * way)
                high = (time + margin) / way;
        }
    }
    std::vector<size_t> chain;
    for (size_t k = count - 1; k; k = from[k])
        chain.push_back(k);
    chain.push_back(0);
    std::ranges::reverse(chain);
    return chain;
}
} // namespace

TempoFit fitTempo(const Score &score, const Performance &performance, const Alignment &a, double tolerance,
                  bool firstTimeOnly) {
    const Timeline timeline(performance, a, tolerance);
    const auto all = writtenLine(score, timeline, a, firstTimeOnly);
    const auto line = playable(all);
    // Leave part of the timing budget for the smoothing above.
    const auto chain = cheapestChain(line, tolerance * .55);

    TempoFit fit;
    for (size_t n = 0; n + 1 < chain.size(); ++n) {
        const auto &left = line[chain[n]], &right = line[chain[n + 1]];
        if (right.time <= left.time) // measures skipped by a jump
            continue;
        const double pace = (right.time - left.time) / (right.beat - left.beat);
        const double bpm = 60 / std::clamp(pace, 60 / fastest, 60 / slowest);
        if (fit.marks.empty() || std::abs(fit.marks.back().bpm - bpm) > .005)
            fit.marks.push_back({left.tick, bpm});
    }
    finishChord(score, performance, a, timeline, firstTimeOnly, fit.marks);
    // Integrate the actual marks, including any merged or clamped values.
    // Compare with the unsmoothed attacks; interpolated bar lines are not notes.
    size_t p = 0;
    double elapsed = 0;
    for (size_t i = 0; i < all.size() && !fit.marks.empty(); ++i) {
        const auto &m = all[i];
        if (i && m.observed > all[i - 1].observed)
            elapsed += (m.beat - all[i - 1].beat) * 60 / fit.marks[p].bpm;
        while (p + 1 < fit.marks.size() && fit.marks[p + 1].tick <= m.tick)
            ++p;
        if (m.heard) {
            fit.places.push_back(m.tick);
            fit.errors.push_back(std::abs(elapsed - m.observed));
        }
    }
    return fit;
}
} // namespace nuance
