#include "align.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <utility>

namespace nuance {
namespace {
using std::size_t;

double median(std::span<double> values) { // changes their order
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::ranges::nth_element(values, middle);
    return *middle;
}

void unroll(const Score &score, int part, Alignment &a) {
    a.order = playOrder(score);
    std::vector<std::vector<int>> byMeasure(score.measures.size());
    for (size_t i = 0; i < score.notes.size(); ++i) {
        const auto &note = score.notes[i];
        const bool wanted = part < 0 ? !score.parts[static_cast<size_t>(note.part)].drums : note.part == part;
        if (wanted && !note.silent && !note.tied)
            byMeasure[static_cast<size_t>(note.measure)].push_back(static_cast<int>(i));
    }
    Fraction at;
    for (size_t turn = 0; turn < a.order.size(); ++turn) {
        const auto m = static_cast<size_t>(a.order[turn]);
        a.starts.push_back(at);
        const auto from = a.strikes.size();
        for (int i : byMeasure[m]) {
            const auto &note = score.notes[static_cast<size_t>(i)];
            a.strikes.push_back({at + (note.tick - score.measures[m].tick), note.pitch, static_cast<int>(turn),
                                 note.attack, note.rank, {i}});
        }
        std::ranges::sort(a.strikes.begin() + static_cast<std::ptrdiff_t>(from), a.strikes.end(),
                          [](const Strike &x, const Strike &y) {
                              if (x.at != y.at)
                                  return x.at < y.at;
                              return x.pitch != y.pitch ? x.pitch < y.pitch : x.attack < y.attack;
                          });
        at += score.measures[m].length;
    }
    a.starts.push_back(at);
    // Two voices on one key are one strike. A small note in front of its own pitch is not.
    std::vector<Strike> single;
    single.reserve(a.strikes.size());
    const auto small = [](Attack attack) { return attack == Attack::GraceBefore || attack == Attack::GraceAfter; };
    for (auto &strike : a.strikes) {
        if (!single.empty() && single.back().at == strike.at && single.back().pitch == strike.pitch &&
            small(single.back().attack) == small(strike.attack))
            single.back().notes.push_back(strike.notes.front());
        else
            single.push_back(std::move(strike));
    }
    a.strikes = std::move(single);
    for (size_t i = 0; i < a.strikes.size(); ++i) {
        const auto &strike = a.strikes[i];
        if (a.onsets.empty() || a.onsets.back().at != strike.at)
            a.onsets.push_back({strike.at, strike.turn, static_cast<int>(i), static_cast<int>(i)});
        a.onsets.back().last = static_cast<int>(i) + 1;
    }
}

// The rough way through both, without knowing the tempo: which place of the score
// does the player stand at with every sound? A Viterbi search over all pairs, so
// wrong, missing and additional notes only cost points and do not lead astray.
//
// The table of all pairs would be huge. Only some of its rows are kept, about as many as
// the square root of their number. On the way back the rows between two of them are
// worked out once more.
class Way {
  public:
    Way(const Performance &performance, const Alignment &a) : sounds(performance.sounds) {
        const auto places = a.onsets.size();
        std::vector<float> beats(places);
        price.resize(places);
        for (const auto &sound : sounds)
            points[keyOf(sound.pitch)].assign(places, miss);
        for (size_t i = 0; i < places; ++i) {
            const auto &onset = a.onsets[i];
            for (int s = onset.first; s < onset.last; ++s)
                if (auto &row = points[keyOf(a.strikes[static_cast<size_t>(s)].pitch)]; !row.empty())
                    row[i] = hit;
            beats[i] = static_cast<float>(onset.at.beats());
            price[i] = .3f + .1f * static_cast<float>(onset.last - onset.first);
        }
        const auto length = performance.length() - sounds.front().start;
        const float pace = static_cast<float>(std::max(.05, length / std::max(1.f, beats.back() - beats.front())));
        passed[0].resize(places);
        for (size_t n = 1; n <= reach; ++n) {
            passed[n].resize(places);
            stretch[n - 1].resize(places);
            for (size_t i = n; i < places; ++i) {
                passed[n][i] = passed[n - 1][i] + price[i - n];
                stretch[n - 1][i] = std::log2((beats[i] - beats[i - n]) * pace);
            }
        }
    }

    // The place of every sound.
    std::vector<size_t> find() {
        const auto places = price.size(), count = sounds.size();
        const auto block = static_cast<size_t>(std::ceil(std::sqrt(static_cast<double>(count))));
        std::vector<Row> rows(std::max<size_t>(2, block), {std::vector<float>(places), std::vector<float>(places)});
        std::vector<std::vector<float>> kept;
        for (size_t k = 0; k < count; ++k) {
            advance(k, rows[(k + 1) % 2], rows[k % 2], places);
            if (k % block == 0)
                kept.push_back(rows[k % 2].points);
        }
        const auto &end = rows[(count - 1) % 2].points;
        std::vector<size_t> way(count);
        way.back() = static_cast<size_t>(std::ranges::max_element(end) - end.begin());
        for (size_t k = count - 1; k;) {
            const auto first = (k - 1) / block * block;
            const auto last = way[k] + 1; // the player never goes back
            rows[0].points = kept[first / block];
            fillJumps(rows[0], last);
            for (size_t row = first + 1; row < k; ++row)
                advance(row, rows[row - first - 1], rows[row - first], last);
            for (; k > first; --k)
                way[k - 1] = origin(k, rows[k - 1 - first], way[k]);
        }
        return way;
    }

  private:
    static constexpr size_t reach = 4; // places that can be passed over with an eye on the time
    static constexpr float hit = 1, miss = -.7f, stay = .5f, uneven = .25f;

    struct Row {
        std::vector<float> points; // of every place after one sound
        std::vector<float> jump;   // the best start for a longer way over this place
    };

    static size_t keyOf(int pitch) { return static_cast<size_t>(std::clamp(pitch, 0, 127)); }

    // How well does the time between two sounds fit the way between two places?
    static float strain(float gap, float stretch) {
        const float size = larger(gap - stretch, stretch - gap);
        return uneven * (size < 2 ? size : 2);
    }
    static float larger(float x, float y) { return x > y ? x : y; }
    struct Gap {
        float waiting, size; // for staying at the place; as a logarithm
    };
    Gap gapBefore(size_t k) const {
        const float gap = static_cast<float>(sounds[k].start - sounds[k - 1].start);
        return {stay * std::clamp((gap - .05f) / .1f, 0.f, 1.f), std::log2(std::max(gap, .01f))};
    }
    // Longer ways: carry the best start along and pay for every place.
    void fillJumps(Row &row, size_t places) const {
        float best = row.jump[0] = row.points[0];
        for (size_t i = 1; i < places; ++i)
            row.jump[i] = best = std::max(row.points[i], best - price[i]);
    }

    // From one sound to the next, for the first places.
    void advance(size_t k, const Row &before, Row &now, size_t places) const {
        const auto &here = points[keyOf(sounds[k].pitch)];
        if (k == 0) {
            float start = 0;
            for (size_t i = 0; i < places; start -= price[i++])
                now.points[i] = start + here[i];
            return fillJumps(now, places);
        }
        const auto gap = gapBefore(k);
        const size_t edge = std::min(places, reach + 1);
        for (size_t i = 0; i < edge; ++i)
            now.points[i] = choose(gap, before, i).points + here[i];
        // The same as choose(), in a form that the compiler turns into steps of several places at once.
        const float *const b = before.points.data(), *const j = before.jump.data(), *const own = here.data(),
                    *const p2 = passed[1].data(), *const p3 = passed[2].data(), *const p4 = passed[3].data(),
                    *const p5 = passed[4].data(), *const s1 = stretch[0].data(), *const s2 = stretch[1].data(),
                    *const s3 = stretch[2].data(), *const s4 = stretch[3].data();
        float *const __restrict out = now.points.data();
        const float waiting = gap.waiting, size = gap.size;
        for (size_t i = edge; i < places; ++i) {
            float best = b[i] - waiting;
            best = larger(b[i - 1] - strain(size, s1[i]), best);
            best = larger(b[i - 2] - p2[i] - strain(size, s2[i]), best);
            best = larger(b[i - 3] - p3[i] - strain(size, s3[i]), best);
            best = larger(b[i - 4] - p4[i] - strain(size, s4[i]), best);
            out[i] = larger(j[i - 5] - p5[i] - 2 * uneven, best) + own[i];
        }
        fillJumps(now, places);
    }

    struct Choice {
        float points;
        size_t steps; // places back, reach + 1 for a longer way
    };
    Choice choose(Gap gap, const Row &before, size_t i) const {
        Choice best{before.points[i] - gap.waiting, 0};
        for (size_t n = 1; n <= reach && n <= i; ++n) {
            const float sum = before.points[i - n] - passed[n - 1][i] - strain(gap.size, stretch[n - 1][i]);
            if (sum > best.points)
                best = {sum, n};
        }
        if (i > reach)
            if (const float far = before.jump[i - reach - 1] - passed[reach][i] - 2 * uneven; far > best.points)
                best = {far, reach + 1};
        return best;
    }
    // Where the player stood with the sound before.
    size_t origin(size_t k, const Row &before, size_t place) const {
        const auto steps = choose(gapBefore(k), before, place).steps;
        place -= steps;
        if (steps > reach)
            while (before.jump[place] > before.points[place])
                --place;
        return place;
    }

    const std::vector<Sound> &sounds;
    std::array<std::vector<float>, 128> points; // for each key: what it is worth at every place
    std::vector<float> price;
    std::array<std::vector<float>, reach + 1> passed; // what it costs to pass over the last n places
    std::array<std::vector<float>, reach> stretch;    // the time that n + 1 places back should take, as a logarithm
};

void findWay(const Performance &performance, Alignment &a) {
    if (a.onsets.size() * performance.sounds.size() > 6'000'000'000)
        throw Problem(say("曲が長すぎるため、照合できません。", "The piece is too long to be matched."));
    const auto way = Way(performance, a).find();
    for (size_t k = way.size(); k-- > 0;) {
        const auto &onset = a.onsets[way[k]];
        for (int s = onset.first; s < onset.last; ++s) {
            auto &strike = a.strikes[static_cast<size_t>(s)];
            if (strike.pitch == performance.sounds[k].pitch)
                strike.sound = static_cast<int>(k); // walking back, the first one stays
        }
    }
}

// The moment of a place. Chords that are played as written say it best. Without one
// the first note of an arpeggio or an ornament counts, since MuseScore puts it on the beat.
void readTimes(const Performance &performance, Alignment &a) {
    constexpr double together = .08; // hands may be this far apart and still mean one chord
    std::vector<double> plain;
    for (auto &onset : a.onsets) {
        plain.clear();
        double first = std::numeric_limits<double>::max();
        bool behind = false;
        for (int i = onset.first; i < onset.last; ++i) {
            const auto &strike = a.strikes[static_cast<size_t>(i)];
            behind = behind || strike.attack == Attack::GraceAfter;
            if (strike.sound < 0)
                continue;
            const double start = performance.sounds[static_cast<size_t>(strike.sound)].start;
            if (strike.attack == Attack::Plain)
                plain.push_back(start);
            first = std::min(first, start);
        }
        onset.support = std::max(1, static_cast<int>(plain.size()));
        onset.heard = !behind && first < std::numeric_limits<double>::max();
        if (!onset.heard)
            continue;
        onset.time = onset.early = onset.late = plain.empty() ? first : median(plain);
        for (double time : plain)
            if (std::abs(time - onset.time) <= together) {
                onset.early = std::min(onset.early, time);
                onset.late = std::max(onset.late, time);
            }
    }
}

// Where the places around one put it: a line from the left to the right, for several
// distances. The median of these guesses ignores single errors. What lies behind a break
// has nothing to say.
struct Guess {
    double time, room; // room: from the neighbour on the left to the one on the right
};
Guess guess(const Alignment &a, const std::vector<size_t> &heard, size_t i) {
    constexpr size_t around = 4;
    const auto &here = a.onsets[heard[i]];
    std::array<double, around> times;
    size_t count = 0;
    for (size_t n = 1; n <= around && n <= i && i + n < heard.size(); ++n) {
        if (a.onsets[heard[i - n + 1]].apart || a.onsets[heard[i + n]].apart)
            break;
        const auto &left = a.onsets[heard[i - n]], &right = a.onsets[heard[i + n]];
        const double share = (here.at - left.at).beats() / (right.at - left.at).beats();
        times[count++] = left.time + share * (right.time - left.time);
    }
    if (!count)
        return {here.time, std::numeric_limits<double>::max()};
    return {median({times.data(), count}), std::abs(a.onsets[heard[i + 1]].time - a.onsets[heard[i - 1]].time)};
}

std::vector<size_t> heardOnsets(const Alignment &a) {
    std::vector<size_t> out;
    for (size_t i = 0; i < a.onsets.size(); ++i)
        if (a.onsets[i].heard)
            out.push_back(i);
    return out;
}

// Seconds for a beat at each heard place, as most of the places around it have it.
std::vector<double> usualPace(const Alignment &a, const std::vector<size_t> &heard) {
    constexpr size_t around = 10;
    std::vector<double> steps, out(heard.size());
    for (size_t i = 1; i < heard.size(); ++i) {
        const auto &left = a.onsets[heard[i - 1]], &right = a.onsets[heard[i]];
        steps.push_back((right.time - left.time) / (right.at - left.at).beats());
    }
    std::vector<double> near;
    for (size_t i = 0; i < heard.size() && !steps.empty(); ++i) {
        const auto first = i > around ? i - around : 0, last = std::min(i + around, steps.size());
        near.assign(steps.begin() + static_cast<std::ptrdiff_t>(std::min(first, last - 1)),
                    steps.begin() + static_cast<std::ptrdiff_t>(last));
        out[i] = std::max(.02, median(near));
    }
    return out;
}

// The player can rest, leave out a passage or play something that is not in the score.
// The places are then right on both sides, but the time between them is not. This finds
// the chain of places with the most notes: a step at about the usual pace is free, and the
// further away from it the more notes it costs, up to the price of a break. Wrong places
// that are not worth two uneven steps drop out.
void findChain(Alignment &a) {
    constexpr double price = 5;  // notes for a break
    constexpr size_t reach = 12; // wrong places in a row that a step may pass over
    const auto heard = heardOnsets(a);
    const auto pace = usualPace(a, heard);
    const auto count = heard.size();
    std::vector<double> times;
    for (auto i : heard)
        times.push_back(a.onsets[i].time);
    std::ranges::sort(times);
    struct Best {
        double notes = 0;
        size_t place = 0; // counted from 1, 0 is the start
    };
    // The best chain that ends before a moment: a tree over the sorted times.
    std::vector<Best> tree(count + 1), best(count + 1);
    std::vector<char> apart(count + 1);
    Best end;
    struct Step {
        double usual, off; // seconds, and how much longer it takes
        double beat;       // seconds for a beat, or for the step when that is shorter
    };
    const auto step = [&](size_t left, size_t right) {
        const auto &there = a.onsets[heard[left]], &here = a.onsets[heard[right]];
        const double beat = (pace[left] + pace[right]) / 2, usual = beat * (here.at - there.at).beats();
        return Step{usual, here.time - there.time - usual, std::min(beat, usual)};
    };
    for (size_t i = 0; i < count; ++i) {
        const auto &here = a.onsets[heard[i]];
        Best from;
        for (size_t n = 1; n <= reach && n <= i; ++n) {
            const auto [usual, off, beat] = step(i - n, i);
            if (usual + off <= 0) // backwards
                continue;
            // Lingering is common. A long step is no excuse, or a note next to a rest would be passed over.
            const double share = (off > 0 ? off - .3 : -off - .08) / beat - .3;
            const double notes = best[i - n + 1].notes - price * std::clamp(share, 0., 1.);
            if (notes > from.notes)
                from = {notes, i - n + 1};
        }
        const auto rank = static_cast<size_t>(std::ranges::lower_bound(times, here.time) - times.begin());
        for (size_t node = rank; node; node &= node - 1)
            if (tree[node].notes - price > from.notes)
                from = {tree[node].notes - price, tree[node].place}, apart[i + 1] = 1;
        best[i + 1] = {from.notes + std::min(here.support, 4), from.place};
        const Best mine{best[i + 1].notes, i + 1};
        for (size_t node = rank + 1; node <= count; node += node & (~node + 1))
            if (mine.notes > tree[node].notes)
                tree[node] = mine;
        if (mine.notes > end.notes)
            end = mine;
    }
    for (auto i : heard)
        a.onsets[i].heard = a.onsets[i].apart = false;
    std::vector<size_t> chain; // counted from 1
    for (size_t i = end.place; i; i = best[i].place)
        chain.push_back(i);
    std::ranges::reverse(chain);
    // An uneven step between even ones is a break. Around a single place that is late, two
    // steps are uneven.
    std::vector<char> uneven(chain.size() + 1), even(chain.size() + 1, 1);
    for (size_t n = 1; n < chain.size(); ++n) {
        const auto [usual, off, beat] = step(chain[n - 1] - 1, chain[n] - 1);
        uneven[n] = std::abs(off) > std::max(.4, .6 * usual);
        even[n] = std::abs(off) < std::max(.08, .3 * usual);
    }
    for (size_t n = 0; n < chain.size(); ++n) {
        auto &onset = a.onsets[heard[chain[n] - 1]];
        onset.heard = true;
        onset.apart = apart[chain[n]] || (uneven[n] && even[n - 1] && even[n + 1]);
    }
}

// A slip can hit the key of the next note, and then the curve bends towards the slip and
// confirms it. Where a single note tells the time and the same key is played again before
// the next place, the sound that suits the surroundings clearly better is the right one.
void correctSlips(const Performance &performance, Alignment &a) {
    constexpr double worth = .06; // seconds that the other sound has to be nearer
    std::vector<char> used(performance.sounds.size());
    for (const auto &strike : a.strikes)
        if (strike.sound >= 0)
            used[static_cast<size_t>(strike.sound)] = 1;
    const auto heard = heardOnsets(a);
    for (size_t i = 1; i + 1 < heard.size(); ++i) {
        auto &here = a.onsets[heard[i]];
        const auto first = a.strikes.begin() + here.first, last = a.strikes.begin() + here.last;
        const auto matched = [](const Strike &s) { return s.sound >= 0; };
        const auto strike = std::find_if(first, last, matched);
        if (std::count_if(first, last, matched) != 1 || strike->attack != Attack::Plain)
            continue;
        const double fair = guess(a, heard, i).time;
        const auto away = [&](const Sound &sound) { return std::abs(sound.start - fair); };
        const auto &sounds = performance.sounds;
        int best = strike->sound;
        for (auto s = std::ranges::upper_bound(sounds, a.onsets[heard[i - 1]].time, {}, &Sound::start);
             s != sounds.end() && s->start < a.onsets[heard[i + 1]].time; ++s) {
            const auto k = s - sounds.begin();
            if (s->pitch == strike->pitch && !used[static_cast<size_t>(k)] &&
                away(*s) < away(sounds[static_cast<size_t>(best)]))
                best = static_cast<int>(k);
        }
        const double old = away(sounds[static_cast<size_t>(strike->sound)]),
                     now = away(sounds[static_cast<size_t>(best)]);
        if (now > old / 2 || old - now < worth)
            continue;
        used[static_cast<size_t>(strike->sound)] = 0;
        used[static_cast<size_t>(best)] = 1;
        strike->sound = best;
        here.time = here.early = here.late = sounds[static_cast<size_t>(best)].start;
    }
}

// Two hands rarely meet exactly. Inside the time that a chord takes, the moment that
// continues the flow of the music is the beat.
void settle(Alignment &a) {
    const auto heard = heardOnsets(a);
    for (int round = 0; round < 4; ++round) {
        std::vector<double> next;
        for (size_t i = 0; i < heard.size(); ++i) {
            const auto &onset = a.onsets[heard[i]];
            next.push_back(std::clamp(guess(a, heard, i).time, onset.early, onset.late));
        }
        for (size_t i = 0; i < heard.size(); ++i)
            a.onsets[heard[i]].time = next[i];
    }
}

// Takes out moments that stand against their surroundings. What many notes say is
// more likely meant than what one note says.
void dropOutliers(Alignment &a, double tolerance) {
    const auto heard = heardOnsets(a);
    std::vector<size_t> wrong;
    for (size_t i = 0; i < heard.size(); ++i) {
        const auto &here = a.onsets[heard[i]];
        const auto [time, room] = guess(a, heard, i);
        const double share = here.support > 2 ? .6 : here.support > 1 ? .4 : .3;
        if (std::abs(here.time - time) > std::max(tolerance, share * room))
            wrong.push_back(heard[i]);
    }
    for (auto i : wrong)
        a.onsets[i].heard = false;
    // Time only moves on. Of two moments in the wrong order the one with less support goes.
    std::vector<size_t> kept;
    for (auto i : heard) {
        auto &onset = a.onsets[i];
        if (!onset.heard)
            continue;
        while (!kept.empty() && a.onsets[kept.back()].time >= onset.time) {
            if (a.onsets[kept.back()].support >= onset.support) {
                onset.heard = false;
                break;
            }
            a.onsets[kept.back()].heard = false;
            kept.pop_back();
        }
        if (onset.heard)
            kept.push_back(i);
    }
    bool apart = false;
    for (auto i : heard) { // a break stays, even when the place behind it goes
        auto &onset = a.onsets[i];
        apart = apart || onset.apart;
        if (onset.heard)
            onset.apart = std::exchange(apart, false);
    }
}

using Keys = std::array<std::vector<int>, 128>; // the sounds of each key in the order of time

// When every place should sound. Between heard places the time runs evenly. On both sides
// of a break it runs on at the pace of that side, and the change is where most notes fit.
// Places that fit nowhere were left out and get no time.
std::vector<double> expectedTimes(const Performance &performance, const Keys &keys, const Alignment &a) {
    constexpr double never = std::numeric_limits<double>::quiet_NaN();
    std::vector<double> out(a.onsets.size(), never);
    const auto heard = heardOnsets(a);
    if (heard.size() < 2)
        return out;
    const auto place = [&](size_t i) -> const Onset & { return a.onsets[heard[i]]; };
    // Seconds for a beat before (way < 0) or behind a heard place, on its side of a break.
    const auto paceBeside = [&](size_t i, int way) {
        constexpr size_t around = 8;
        size_t j = i;
        for (size_t n = 0; n < around; ++n) {
            if (way < 0 ? j == 0 || place(j).apart : j + 1 == heard.size() || place(j + 1).apart)
                break;
            j = way < 0 ? j - 1 : j + 1;
        }
        return j == i ? 0 : (place(j).time - place(i).time) / (place(j).at - place(i).at).beats();
    };
    const auto runOn = [&](size_t i, double pace, size_t onset) {
        return place(i).time + pace * (a.onsets[onset].at - place(i).at).beats();
    };
    const auto notesAt = [&](size_t onset, double time) { // how many of its notes sound then
        constexpr double window = .25;
        double sum = 0;
        for (int s = a.onsets[onset].first; s < a.onsets[onset].last; ++s) {
            const int pitch = a.strikes[static_cast<size_t>(s)].pitch;
            if (pitch < 0 || pitch > 127)
                continue;
            const auto &key = keys[static_cast<size_t>(pitch)];
            const auto start = [&](int k) { return performance.sounds[static_cast<size_t>(k)].start; };
            const auto next = std::ranges::lower_bound(key, time, {}, start);
            double off = window;
            if (next != key.end())
                off = std::min(off, start(*next) - time);
            if (next != key.begin())
                off = std::min(off, time - start(*(next - 1)));
            sum += 1 - off * off / (window * window);
        }
        return sum;
    };
    for (size_t i = 0; i < heard.size(); ++i)
        out[heard[i]] = place(i).time;
    const auto last = heard.size() - 1;
    for (size_t onset = 0; onset < heard[0]; ++onset)
        out[onset] = runOn(0, paceBeside(0, 1), onset);
    for (size_t onset = heard[last] + 1; onset < out.size(); ++onset)
        out[onset] = runOn(last, paceBeside(last, -1), onset);
    for (size_t i = 1; i <= last; ++i) {
        const auto &left = place(i - 1), &right = place(i);
        const auto first = heard[i - 1] + 1, end = heard[i];
        if (!right.apart) {
            const double pace = (right.time - left.time) / (right.at - left.at).beats();
            for (size_t onset = first; onset < end; ++onset)
                out[onset] = runOn(i - 1, pace, onset);
            continue;
        }
        double before = paceBeside(i - 1, -1), behind = paceBeside(i, 1);
        before = before > 0 ? before : behind;
        behind = behind > 0 ? behind : before;
        double sum = 0, best = 0;
        size_t change = first;
        for (size_t onset = first; onset < end; ++onset) {
            const double early = runOn(i - 1, before, onset), late = runOn(i, behind, onset);
            sum += early < right.time ? notesAt(onset, early) : 0;
            sum -= late > left.time ? notesAt(onset, late) : 0;
            if (sum > best)
                best = sum, change = onset + 1;
        }
        for (size_t onset = first; onset < end; ++onset) {
            const double time = onset < change ? runOn(i - 1, before, onset) : runOn(i, behind, onset);
            if (time > left.time && time < right.time)
                out[onset] = time;
        }
    }
    return out;
}

// Pairs in the same order on both sides, as many and as close together as possible.
// Only sounds inside the window can belong to a strike, so each row of the table needs
// no more columns than those, however often the key is played.
template <class Use>
void matchKey(const std::vector<double> &expected, const std::vector<int> &candidates,
              const std::vector<Sound> &sounds, double window, Use use) {
    struct Band {
        size_t first, last; // columns, column j stands for the first j candidates
        size_t at;          // where the row begins in the table
    };
    const auto startOf = [&](size_t j) { return sounds[static_cast<size_t>(candidates[j])].start; };
    const auto count = expected.size();
    std::vector<Band> bands(count + 1);
    size_t low = 0, high = 0;
    for (size_t i = 0; i < count; ++i) { // the last candidate that a strike or one before it can have
        while (high < candidates.size() && startOf(high) < expected[i] + window)
            ++high;
        bands[i + 1].last = high;
    }
    low = high;
    for (size_t i = count; i-- > 0;) { // the first one that a strike or one behind it can have
        while (low > 0 && startOf(low - 1) > expected[i] - window)
            --low;
        bands[i + 1].first = low;
    }
    size_t size = 1;
    for (size_t i = 1; i <= count; ++i) {
        bands[i].at = size;
        size += bands[i].last - bands[i].first + 1;
    }
    std::vector<float> table(size);
    // To the right of its columns a row does not change any more. To the left nobody asks.
    const auto value = [&](size_t i, size_t j) {
        const auto &band = bands[i];
        return table[band.at + std::min(j, band.last) - band.first];
    };
    for (size_t i = 1; i <= count; ++i) {
        const auto &band = bands[i];
        float best = table[band.at] = value(i - 1, band.first);
        for (size_t j = band.first + 1; j <= band.last; ++j) {
            best = std::max(best, value(i - 1, j));
            if (const double off = (startOf(j - 1) - expected[i - 1]) / window; std::abs(off) < 1)
                best = std::max(best, value(i - 1, j - 1) + static_cast<float>(1 - .9 * off * off));
            table[band.at + j - band.first] = best;
        }
    }
    for (size_t i = count, j = candidates.size(); i && j;) {
        j = std::min(j, bands[i].last);
        if (j <= bands[i].first || value(i, j) == value(i - 1, j))
            --i;
        else if (value(i, j) == value(i, j - 1))
            --j;
        else
            use(--i, candidates[--j]);
    }
}

// With the time of every place known, each key is matched by itself.
void matchKeys(const Performance &performance, const Keys &keys, Alignment &a, double window) {
    const auto times = expectedTimes(performance, keys, a);
    std::array<std::vector<int>, 128> strikes;
    std::array<std::vector<double>, 128> expected;
    for (size_t o = 0; o < a.onsets.size(); ++o)
        for (int s = a.onsets[o].first; s < a.onsets[o].last; ++s) {
            auto &strike = a.strikes[static_cast<size_t>(s)];
            strike.sound = -1;
            if (std::isnan(times[o]) || strike.pitch < 0 || strike.pitch > 127)
                continue;
            const double late = strike.attack == Attack::Rolled ? .02 * strike.rank
                                : strike.attack == Attack::Delayed ? .05
                                                                   : 0;
            const auto key = static_cast<size_t>(strike.pitch);
            strikes[key].push_back(s);
            expected[key].push_back(times[o] + late);
        }
    for (size_t key = 0; key < keys.size(); ++key)
        if (!strikes[key].empty() && !keys[key].empty())
            matchKey(expected[key], keys[key], performance.sounds, window, [&](size_t i, int sound) {
                a.strikes[static_cast<size_t>(strikes[key][i])].sound = sound;
            });
}
} // namespace

Alignment align(const Score &score, const Performance &performance, int part) {
    Alignment a;
    unroll(score, part, a);
    if (a.strikes.empty())
        throw Problem(say("楽譜に鳴る音符がありません。", "The score has no notes that sound."));
    Keys keys;
    for (size_t i = 0; i < performance.sounds.size(); ++i)
        keys[static_cast<size_t>(performance.sounds[i].pitch & 127)].push_back(static_cast<int>(i));
    findWay(performance, a);
    readTimes(performance, a);
    findChain(a);
    for (const double window : {.8, .35, .2}) {
        if (heardOnsets(a).size() < 2)
            break;
        matchKeys(performance, keys, a, window);
        readTimes(performance, a);
        findChain(a);
        correctSlips(performance, a);
        settle(a);
        dropOutliers(a, window / 4);
    }
    const auto heard = heardOnsets(a);
    if (heard.size() < 2)
        throw Problem(say("楽譜と演奏で同じ音がほとんど見つかりません。曲の組み合わせを確かめてください。",
                          "The score and the performance have hardly any notes in common. "
                          "Check that both are of the same piece."));
    // The places without a note of their own go by the others, and evenly over what was left out.
    const auto times = expectedTimes(performance, keys, a);
    size_t next = 1;
    for (size_t i = 0; i < a.onsets.size(); ++i) {
        while (next + 1 < heard.size() && heard[next] < i)
            ++next;
        const auto &left = a.onsets[heard[next - 1]], &right = a.onsets[heard[next]];
        auto &here = a.onsets[i];
        if (!here.heard)
            here.time = !std::isnan(times[i]) ? times[i]
                                              : left.time + (here.at - left.at).beats() * (right.time - left.time) /
                                                                (right.at - left.at).beats();
    }
    return a;
}

double Alignment::timeAt(Fraction at) const {
    auto right = std::ranges::upper_bound(onsets, at, {}, &Onset::at);
    if (onsets.size() < 2)
        return 0;
    if (right == onsets.begin())
        ++right;
    if (right == onsets.end())
        --right;
    const auto left = right - 1;
    return left->time + (at - left->at).beats() * (right->time - left->time) / (right->at - left->at).beats();
}

int Alignment::matched() const {
    return static_cast<int>(std::ranges::count_if(strikes, [](const Strike &s) { return s.sound >= 0; }));
}
} // namespace nuance
