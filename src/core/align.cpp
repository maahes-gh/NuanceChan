#include "align.h"
#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <limits>

namespace nuance {
namespace {
using std::size_t;

double median(std::vector<double> values) {
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::ranges::nth_element(values, middle);
    return *middle;
}

// A function from beats to seconds with straight lines between its points.
class Curve {
  public:
    void add(double beat, double time) { points.push_back({beat, time}); }
    bool empty() const { return points.size() < 2; }
    double operator()(double beat) const {
        auto right = std::ranges::upper_bound(points, beat, {}, &Point::beat);
        if (right == points.begin())
            ++right;
        if (right == points.end())
            --right;
        const auto left = right - 1;
        return left->time + (beat - left->beat) * (right->time - left->time) / (right->beat - left->beat);
    }

  private:
    struct Point {
        double beat, time;
    };
    std::vector<Point> points;
};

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
void findWay(const Performance &performance, Alignment &a) {
    constexpr int reach = 4; // places that can be passed over with an eye on the time
    constexpr float hit = 1, miss = -.7f, stay = .5f, uneven = .25f;
    constexpr std::uint8_t skipped = 0x80;
    const auto places = a.onsets.size(), sounds = performance.sounds.size();
    if (places * sounds > 1'500'000'000)
        throw Problem("曲が長すぎるため、照合できません。");
    std::vector<std::bitset<128>> keys(places);
    std::vector<float> beats(places), price(places);
    for (size_t i = 0; i < places; ++i) {
        const auto &onset = a.onsets[i];
        for (int s = onset.first; s < onset.last; ++s)
            keys[i].set(static_cast<size_t>(std::clamp(a.strikes[static_cast<size_t>(s)].pitch, 0, 127)));
        beats[i] = static_cast<float>(onset.at.beats());
        price[i] = .3f + .1f * static_cast<float>(onset.last - onset.first);
    }
    const auto length = performance.length() - performance.sounds.front().start;
    const float pace = static_cast<float>(std::max(.05, length / std::max(1.f, beats.back() - beats.front())));

    std::vector<std::uint8_t> from(places * sounds);
    std::vector<float> now(places), before(places), jump(places);
    double last = performance.sounds.front().start;
    for (size_t k = 0; k < sounds; ++k) {
        const auto &sound = performance.sounds[k];
        const auto pitch = static_cast<size_t>(std::clamp(sound.pitch, 0, 127));
        const float gap = static_cast<float>(sound.start - last);
        const float waiting = stay * std::clamp((gap - .05f) / .1f, 0.f, 1.f);
        last = sound.start;
        std::swap(now, before);
        auto *step = &from[k * places];
        // How well does the time between two sounds fit the way between two places?
        const auto strain = [&](float way) {
            return uneven * std::min(2.f, std::abs(std::log2(std::max(gap, .01f) / (way * pace))));
        };
        for (size_t i = 0; i < places; ++i) {
            const float value = keys[i][pitch] ? hit : miss;
            if (k == 0) {
                jump[i] = i ? jump[i - 1] - price[i - 1] : 0;
                now[i] = value + jump[i];
                continue;
            }
            float best = before[i] - waiting;
            std::uint8_t origin = 0;
            float passed = 0;
            for (size_t n = 1; n <= reach && n <= i; ++n) {
                const float rank = before[i - n] - passed;
                // The logarithm is only worth its time when the step can still win.
                if (rank > best) {
                    const float fair = rank - strain(beats[i] - beats[i - n]);
                    if (fair > best)
                        best = fair, origin = static_cast<std::uint8_t>(n);
                }
                passed += price[i - n];
            }
            // Longer ways: carry the best start along and pay for every place.
            jump[i] = before[i];
            std::uint8_t carried = 0;
            if (i && jump[i - 1] - price[i - 1] > jump[i])
                jump[i] = jump[i - 1] - price[i - 1], carried = skipped;
            if (i > reach) {
                float far = jump[i - reach - 1] - passed - 2 * uneven;
                if (far > best)
                    best = far, origin = reach + 1;
            }
            now[i] = best + value;
            step[i] = static_cast<std::uint8_t>(origin | carried);
        }
    }
    auto place = static_cast<size_t>(std::ranges::max_element(now) - now.begin());
    for (size_t k = sounds; k-- > 0;) {
        const auto &onset = a.onsets[place];
        for (int s = onset.first; s < onset.last; ++s) {
            auto &strike = a.strikes[static_cast<size_t>(s)];
            if (strike.pitch == performance.sounds[k].pitch)
                strike.sound = static_cast<int>(k); // walking back, the first one stays
        }
        const auto *step = &from[k * places];
        const auto origin = static_cast<size_t>(step[place] & ~skipped);
        if (k == 0)
            break;
        place -= origin;
        if (origin > reach)
            while (step[place] & skipped)
                --place;
    }
}

// The moment of a place. Chords that are played as written say it best. Without one
// the first note of an arpeggio or an ornament counts, since MuseScore puts it on the beat.
void readTimes(const Performance &performance, Alignment &a) {
    constexpr double together = .08; // hands may be this far apart and still mean one chord
    for (auto &onset : a.onsets) {
        std::vector<double> plain;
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
// distances. The median of these guesses ignores single errors.
struct Guess {
    double time, room; // room: from the neighbour on the left to the one on the right
};
Guess guess(const Alignment &a, const std::vector<size_t> &heard, size_t i) {
    constexpr size_t around = 4;
    const auto &here = a.onsets[heard[i]];
    std::vector<double> times;
    for (size_t n = 1; n <= around && n <= i && i + n < heard.size(); ++n) {
        const auto &left = a.onsets[heard[i - n]], &right = a.onsets[heard[i + n]];
        const double share = (here.at - left.at).beats() / (right.at - left.at).beats();
        times.push_back(left.time + share * (right.time - left.time));
    }
    if (times.empty())
        return {here.time, std::numeric_limits<double>::max()};
    return {median(std::move(times)), std::abs(a.onsets[heard[i + 1]].time - a.onsets[heard[i - 1]].time)};
}

std::vector<size_t> heardOnsets(const Alignment &a) {
    std::vector<size_t> out;
    for (size_t i = 0; i < a.onsets.size(); ++i)
        if (a.onsets[i].heard)
            out.push_back(i);
    return out;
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
}

Curve curveOf(const Alignment &a) {
    Curve curve;
    for (const auto &onset : a.onsets)
        if (onset.heard)
            curve.add(onset.at.beats(), onset.time);
    return curve;
}

// With the time of every place known, each key is matched by itself: pairs in the
// same order on both sides, as many and as close together as possible.
void matchKeys(const Performance &performance, Alignment &a, const Curve &curve, double window) {
    std::array<std::vector<int>, 128> strikes, sounds;
    for (size_t i = 0; i < a.strikes.size(); ++i) {
        a.strikes[i].sound = -1;
        if (const int pitch = a.strikes[i].pitch; pitch >= 0 && pitch < 128)
            strikes[static_cast<size_t>(pitch)].push_back(static_cast<int>(i));
    }
    for (size_t i = 0; i < performance.sounds.size(); ++i)
        sounds[static_cast<size_t>(performance.sounds[i].pitch & 127)].push_back(static_cast<int>(i));
    for (size_t key = 0; key < 128; ++key) {
        const auto &x = strikes[key], &y = sounds[key];
        if (x.empty() || y.empty())
            continue;
        std::vector<double> expected;
        for (int i : x) {
            const auto &strike = a.strikes[static_cast<size_t>(i)];
            double time = curve(strike.at.beats());
            if (strike.attack == Attack::Rolled)
                time += .02 * strike.rank;
            else if (strike.attack == Attack::Delayed)
                time += .05;
            expected.push_back(time);
        }
        const size_t rows = x.size() + 1, columns = y.size() + 1;
        std::vector<float> value(rows * columns, 0);
        const auto gain = [&](size_t i, size_t j) {
            const double off = (performance.sounds[static_cast<size_t>(y[j])].start - expected[i]) / window;
            return std::abs(off) < 1 ? static_cast<float>(1 - .9 * off * off) : -1.f;
        };
        for (size_t i = 1; i < rows; ++i)
            for (size_t j = 1; j < columns; ++j) {
                float best = std::max(value[(i - 1) * columns + j], value[i * columns + j - 1]);
                if (const float g = gain(i - 1, j - 1); g > 0)
                    best = std::max(best, value[(i - 1) * columns + j - 1] + g);
                value[i * columns + j] = best;
            }
        for (size_t i = rows - 1, j = columns - 1; i && j;) {
            const float here = value[i * columns + j];
            if (here == value[(i - 1) * columns + j])
                --i;
            else if (here == value[i * columns + j - 1])
                --j;
            else
                a.strikes[static_cast<size_t>(x[--i])].sound = y[--j];
        }
    }
}
} // namespace

Alignment align(const Score &score, const Performance &performance, int part) {
    Alignment a;
    unroll(score, part, a);
    if (a.strikes.empty())
        throw Problem("楽譜に鳴る音符がありません。");
    findWay(performance, a);
    readTimes(performance, a);
    dropOutliers(a, .5);
    for (const double window : {.8, .35, .2}) {
        const auto curve = curveOf(a);
        if (curve.empty())
            break;
        matchKeys(performance, a, curve, window);
        readTimes(performance, a);
        settle(a);
        dropOutliers(a, window / 4);
    }
    const auto curve = curveOf(a);
    if (curve.empty())
        throw Problem("楽譜と演奏で同じ音がほとんど見つかりません。曲の組み合わせを確かめてください。");
    for (auto &onset : a.onsets)
        if (!onset.heard)
            onset.time = curve(onset.at.beats());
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
