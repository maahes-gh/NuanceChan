// Velocities and pedal.
#include "nuance.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace nuance {
using std::size_t;

// Voices that meet on one key are one stroke of the player. If all of them sounded, it
// would be too loud, so only the longest note does, or the first of equally long ones.
std::vector<char> findSpare(const Score &score, const Alignment &a) {
    std::vector<char> out(score.notes.size());
    const auto noteOf = [&](int i) -> const Note & { return score.notes[static_cast<size_t>(i)]; };
    for (const auto &strike : a.strikes)
        for (int n : strike.notes)
            out[static_cast<size_t>(n)] = std::ranges::any_of(strike.notes, [&](int other) {
                const auto &mine = noteOf(n), &its = noteOf(other);
                // Every instrument has a key of its own.
                return its.part == mine.part &&
                       (its.length > mine.length || (its.length == mine.length && other < n));
            });
    // The rest of a tie could sound by itself, for example with a tremolo.
    for (size_t i = 0; i < out.size(); ++i)
        if (const auto &note = score.notes[i]; note.tied && note.tieStart >= 0)
            out[i] = out[static_cast<size_t>(note.tieStart)];
    return out;
}

// Makes soft notes softer and loud ones louder. A factor alone would make as much of a finger
// that lands a little harder as of a real accent, and it would push the ends out of the scale.
Touch widen(const Performance &performance, const Alignment &a, int steps) {
    Touch out;
    const auto &sounds = performance.sounds; // in the order of time
    for (const auto &sound : sounds)
        out.velocities.push_back(sound.velocity);
    std::vector<size_t> hits; // wrong notes have no say
    std::vector<double> order;
    for (const auto &strike : a.strikes)
        if (strike.sound >= 0) {
            hits.push_back(static_cast<size_t>(strike.sound));
            order.push_back(out.velocities[hits.back()]);
        }
    if (hits.empty())
        return out;
    std::ranges::sort(hits);
    std::ranges::sort(order);
    // One slip in a hundred does not tell how soft or loud the piece is.
    const auto share = [&](double part) {
        return order[static_cast<size_t>(std::lround(static_cast<double>(order.size() - 1) * part))];
    };
    out.played = out.written = {share(.01), share(.99)};
    if (steps <= 0)
        return out;

    // What a note means to be: the level of the notes around it in time and pitch, and
    // what it has beyond the slip. Notes that differ by less get nearly the same change.
    constexpr double mark = 16, slip = mark / 2; // from one dynamic mark of MuseScore to the next
    constexpr double nearby = 2, further = 12;   // seconds, semitones
    std::vector<double> meant;
    size_t first = 0;
    for (const auto i : hits) {
        const auto &sound = sounds[i];
        while (sounds[hits[first]].start < sound.start - 3 * nearby)
            ++first;
        double weight = 0, total = 0;
        for (auto k = first; k < hits.size(); ++k) {
            const auto &other = sounds[hits[k]];
            const double way = std::abs(other.start - sound.start);
            if (other.start > sound.start && way > 3 * nearby)
                break;
            // A passage that starts at once in another dynamic counts less.
            const double w = std::exp(-way / nearby - std::abs(other.pitch - sound.pitch) / further -
                                      std::max(0., std::abs(other.velocity - sound.velocity) - slip) / mark);
            weight += w;
            total += w * other.velocity;
        }
        const double level = total / weight, apart = sound.velocity - level;
        meant.push_back(level + std::copysign(std::max(0., std::abs(apart) - slip), apart));
    }
    order = meant;
    std::ranges::sort(order);
    const double middle = share(.5); // stays, so the piece is as loud as before
    const double below = middle - share(.01), above = share(.99) - middle;

    // Both ends move out, the less the closer they are to ppp and fff. The notes between
    // follow on a curve that is steep in the middle and never flatter than the performance.
    constexpr double ppp = 16, fff = 126;
    const double wish = std::array{.5, 1., 2.}[static_cast<size_t>(std::min(steps, 3) - 1)];
    const auto growth = [&](double reach, double room) {
        return reach > 0 && room > 0 ? reach * wish * room / (reach * wish + room) : 0;
    };
    const double down = growth(below, out.played.soft - ppp), up = growth(above, fff - out.played.loud);
    out.written = {out.played.soft - down, out.played.loud + up};
    for (size_t k = 0; k < hits.size(); ++k) {
        const double away = meant[k] - middle, end = away < 0 ? below : above;
        const double part = end > 0 ? std::min(1., std::abs(away) / end) : 0;
        auto &velocity = out.velocities[hits[k]];
        velocity = std::clamp(velocity + (away < 0 ? -down : up) * std::sin(part * std::numbers::pi / 2),
                              std::min(velocity, ppp), std::max(velocity, fff));
    }
    return out;
}

std::vector<int> fitVelocities(const Score &score, const Touch &touch, const Alignment &a,
                               const std::vector<char> &spare, bool firstTimeOnly) {
    std::vector<double> sum(score.notes.size());
    std::vector<int> count(score.notes.size());
    for (const auto &strike : a.strikes) {
        if (strike.sound < 0)
            continue;
        for (int n : strike.notes) {
            const auto i = static_cast<size_t>(n);
            if (spare[i] || (firstTimeOnly && count[i]))
                continue;
            sum[i] += touch.velocities[static_cast<size_t>(strike.sound)];
            ++count[i];
        }
    }
    std::vector<int> out(score.notes.size());
    std::vector<int> known; // in the order of time
    for (size_t i = 0; i < out.size(); ++i)
        if (count[i]) {
            out[i] = std::clamp(static_cast<int>(std::lround(sum[i] / count[i])), 1, 127);
            known.push_back(static_cast<int>(i));
        }
    const auto noteOf = [&](int i) -> const Note & { return score.notes[static_cast<size_t>(i)]; };
    std::ranges::stable_sort(known, {}, [&](int i) { return noteOf(i).tick; });

    // A note without a partner sounds like its surroundings: the closer in time and
    // pitch, and in the same hand, the more.
    constexpr double reach = 4; // beats
    // Percussion and parts that were not asked for stay as they are.
    std::vector<char> asked(score.parts.size());
    for (int k : known)
        asked[static_cast<size_t>(noteOf(k).part)] = 1;
    for (size_t i = 0; i < out.size(); ++i) {
        const auto &note = score.notes[i];
        if (count[i] || spare[i] || note.silent || note.tied || !asked[static_cast<size_t>(note.part)])
            continue;
        double weight = 0, total = 0;
        auto nearest = std::ranges::lower_bound(known, note.tick - Fraction{1, 1}, {},
                                                [&](int k) { return noteOf(k).tick; });
        for (auto k = nearest; k != known.end(); ++k) {
            const auto &other = noteOf(*k);
            const double way = std::abs((other.tick - note.tick).beats());
            if (other.tick > note.tick && way > reach)
                break;
            const double w = std::exp(-way / .5) * std::exp(-std::abs(other.pitch - note.pitch) / 8.) *
                                 (other.staff == note.staff ? 1 : .3) * (other.part == note.part ? 1 : .1) +
                             1e-9;
            weight += w;
            total += w * out[static_cast<size_t>(*k)];
        }
        if (weight == 0) {
            const auto close = nearest == known.end() ? known.back() : *nearest;
            weight = 1;
            total = out[static_cast<size_t>(close)];
        }
        out[i] = std::clamp(static_cast<int>(std::lround(total / weight)), 1, 127);
    }
    for (size_t i = 0; i < out.size(); ++i)
        if (score.notes[i].tied && score.notes[i].tieStart >= 0)
            out[i] = out[static_cast<size_t>(score.notes[i].tieStart)];
    return out;
}

std::vector<PedalMark> fitPedal(const Score &score, const Performance &performance, const Alignment &a, int part) {
    // Pedal lines start and end where something is written: at onsets and bar lines.
    struct Place {
        Fraction at;
        double time;
        double until; // when the last of its keys comes up
    };
    std::vector<Place> places;
    for (const auto &onset : a.onsets) {
        Place place{onset.at, onset.time, onset.time};
        for (int i = onset.first; i < onset.last; ++i)
            if (const int s = a.strikes[static_cast<size_t>(i)].sound; s >= 0)
                place.until = std::max(place.until, performance.sounds[static_cast<size_t>(s)].stop);
        places.push_back(place);
    }
    for (const auto start : a.starts)
        places.push_back({start, a.timeAt(start), 0});
    std::ranges::stable_sort(places, {}, &Place::at);
    const auto twice = std::ranges::unique(places, {}, &Place::at);
    places.erase(twice.begin(), twice.end());

    std::vector<char> played(score.measures.size());
    std::vector<char> firstTurn(a.order.size());
    for (size_t t = 0; t < a.order.size(); ++t) {
        auto &before = played[static_cast<size_t>(a.order[t])];
        firstTurn[t] = !before;
        before = 1;
    }
    std::vector<PedalMark> out;
    for (const auto &press : performance.pedal) {
        constexpr double early = .03; // the foot may be a little ahead of the hand
        auto from = std::ranges::upper_bound(places, press.start + early, {}, &Place::time);
        if (from != places.begin()) {
            // The pedal catches a chord that still sounds. Otherwise it waits for the next.
            const auto before = std::prev(from);
            bool sounding = false;
            for (auto p = before;; --p) {
                sounding = sounding || p->until > press.start;
                if (sounding || p == places.begin() || before->time - p->time > 4)
                    break;
            }
            if (sounding || press.start - before->time < early)
                from = before;
        }
        auto to = std::ranges::lower_bound(places, press.stop, {}, &Place::time);
        if (to == places.end() || (to != places.begin() && press.stop - std::prev(to)->time < to->time - press.stop))
            --to;
        if (from == places.end() || from >= to)
            continue;
        // Cut at the measures, since repeats and jumps tear the line apart.
        auto turn = static_cast<size_t>(std::ranges::upper_bound(a.starts, from->at) - a.starts.begin()) - 1;
        bool open = false;
        for (; turn < a.order.size() && a.starts[turn] < to->at; ++turn) {
            if (!firstTurn[turn]) {
                open = false;
                continue;
            }
            const auto &measure = score.measures[static_cast<size_t>(a.order[turn])];
            const auto begin = measure.tick + std::max(Fraction{}, from->at - a.starts[turn]);
            const auto end = measure.tick + std::min(measure.length, to->at - a.starts[turn]);
            if (open && out.back().to == begin)
                out.back().to = end;
            else
                out.push_back({begin, end, part});
            open = true;
        }
    }
    std::ranges::stable_sort(out, {}, &PedalMark::from);
    std::vector<PedalMark> clean;
    for (const auto &mark : out) {
        if (!clean.empty() && clean.back().to > mark.from)
            clean.back().to = mark.from;
        if (!clean.empty() && clean.back().from == clean.back().to)
            clean.pop_back();
        if (mark.from < mark.to)
            clean.push_back(mark);
    }
    return clean;
}
} // namespace nuance
