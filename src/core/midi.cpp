#include "midi.h"
#include "words.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace nuance {
namespace {
constexpr int drums = 9;        // the channel for percussion, counted from 0
constexpr int pedalDown = 64;   // from here on the dampers are off
constexpr double shortest = .02; // a pedal change shorter than this is noise

[[noreturn]] void damaged() { throw Problem(say("MIDIファイルが壊れています。", "The MIDI file is damaged.")); }

class Bytes {
  public:
    explicit Bytes(std::span<const std::uint8_t> data) : data(data) {}
    bool done() const { return at >= data.size(); }
    std::size_t left() const { return data.size() - at; }
    std::uint8_t peek() const {
        if (done())
            damaged();
        return data[at];
    }
    std::uint8_t byte() {
        const auto value = peek();
        ++at;
        return value;
    }
    std::uint32_t number(int bytes) {
        std::uint32_t value = 0;
        while (bytes-- > 0)
            value = value << 8 | byte();
        return value;
    }
    std::uint32_t variable() {
        std::uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            const auto next = byte();
            value = value << 7 | (next & 0x7f);
            if (!(next & 0x80))
                return value;
        }
        damaged();
    }
    // Files that were cut off keep what is there.
    Bytes part(std::size_t size) {
        const auto from = std::min(at, data.size());
        const auto length = std::min(size, data.size() - from);
        at = from + length;
        return Bytes(data.subspan(from, length));
    }

  private:
    std::span<const std::uint8_t> data;
    std::size_t at = 0;
};

struct Event {
    std::int64_t tick;
    int channel, status, first, second;
};

// Turns ticks into seconds along the tempo changes of the file.
class Clock {
  public:
    Clock(int division, std::map<std::int64_t, std::uint32_t> tempos) {
        if (division & 0x8000) { // frames per second instead of beats
            const int frames = 256 - (division >> 8 & 0xff);
            const double rate = frames == 29 ? 30000. / 1001 : frames;
            points.push_back({0, 0, 1 / (rate * std::max(1, division & 0xff))});
            return;
        }
        const double ticks = std::max(1, division);
        tempos.try_emplace(0, 500000);
        for (const auto &[tick, micros] : tempos)
            points.push_back({tick, points.empty() ? 0 : seconds(tick), micros / 1e6 / ticks});
    }
    double seconds(std::int64_t tick) const {
        auto point = std::ranges::upper_bound(points, tick, {}, &Point::tick);
        --point;
        return point->time + static_cast<double>(tick - point->tick) * point->pace;
    }

  private:
    struct Point {
        std::int64_t tick;
        double time, pace;
    };
    std::vector<Point> points;
};

void readTrack(Bytes track, std::vector<Event> &events, std::map<std::int64_t, std::uint32_t> &tempos) {
    std::int64_t tick = 0;
    int running = 0; // the status that later events may leave out
    while (!track.done()) {
        tick += track.variable();
        const int status = track.peek() & 0x80 ? track.byte() : running;
        if (!status)
            damaged();
        if (status < 0xf0)
            running = status;
        if (status == 0xff) {
            const int type = track.byte();
            auto body = track.part(track.variable());
            if (type == 0x51) {
                const auto micros = body.number(3);
                if (!micros)
                    throw Problem(say("MIDIのテンポが0になっています。", "A tempo in the MIDI file is 0."));
                tempos[tick] = micros;
            }
            if (type == 0x2f)
                return;
        } else if (status >= 0xf0) {
            track.part(track.variable());
        } else {
            const int kind = status & 0xf0, first = track.byte();
            const int second = kind == 0xc0 || kind == 0xd0 ? 0 : track.byte();
            if (first > 127 || second > 127)
                damaged();
            if (kind == 0x80 || kind == 0x90 || kind == 0xb0)
                events.push_back({tick, status & 15, kind, first, second});
        }
    }
}
} // namespace

Performance readMidi(std::span<const std::uint8_t> file) {
    Bytes in(file);
    if (file.size() < 14 || in.number(4) != 0x4d546864) // MThd
        throw Problem(say("MIDIファイルではありません。", "This is not a MIDI file."));
    auto head = in.part(in.number(4));
    const auto format = head.number(2);
    head.number(2);
    const int division = static_cast<int>(head.number(2));
    if (!division || ((division & 0x8000) && !(division & 0xff)))
        throw Problem(say("MIDIの時間の単位が0になっています。", "The time unit of the MIDI file is 0."));
    if (format > 1)
        throw Problem(say("この形式のMIDIファイル(フォーマット2)には対応していません。",
                          "MIDI files of format 2 are not supported."));
    std::vector<Event> events;
    std::map<std::int64_t, std::uint32_t> tempos;
    while (in.left() >= 8) { // a few stray bytes at the end do no harm
        const auto type = in.number(4);
        auto body = in.part(in.number(4));
        if (type == 0x4d54726b) // MTrk
            readTrack(body, events, tempos);
    }
    // At the same moment a key goes up before it goes down again.
    const auto isStrike = [](const Event &e) { return e.status == 0x90 && e.second > 0; };
    std::ranges::stable_sort(events, [&](const Event &a, const Event &b) {
        return a.tick != b.tick ? a.tick < b.tick : isStrike(a) < isStrike(b);
    });

    const Clock clock(division, std::move(tempos));
    Performance out;
    std::map<std::pair<int, int>, std::vector<std::size_t>> held; // channel and key
    std::array<bool, 16> down{};
    std::array<double, 16> since{};
    double now = 0;
    for (const auto &e : events) {
        now = clock.seconds(e.tick);
        if (e.channel == drums)
            continue;
        const auto channel = static_cast<std::size_t>(e.channel);
        if (isStrike(e)) {
            held[{e.channel, e.first}].push_back(out.sounds.size());
            out.sounds.push_back({now, now, e.first, e.second});
        } else if (e.status != 0xb0) {
            auto &keys = held[{e.channel, e.first}];
            if (!keys.empty()) {
                out.sounds[keys.front()].stop = now;
                keys.erase(keys.begin());
            }
        } else if (e.first == 64) {
            out.hasPedal = true;
            const bool pressed = e.second >= pedalDown;
            if (pressed && !down[channel])
                since[channel] = now;
            else if (!pressed && down[channel])
                out.pedal.push_back({since[channel], now});
            down[channel] = pressed;
        }
    }
    for (const auto &[key, sounds] : held)
        for (auto i : sounds)
            out.sounds[i].stop = now;
    for (std::size_t c = 0; c < down.size(); ++c)
        if (down[c])
            out.pedal.push_back({since[c], now});
    if (out.sounds.empty())
        throw Problem(say("MIDIファイルに音符がありません。", "The MIDI file has no notes."));
    // Tracks on several channels often repeat the same pedal.
    std::ranges::sort(out.pedal, {}, &Press::start);
    std::vector<Press> merged;
    for (const auto &press : out.pedal) {
        if (press.stop - press.start < shortest)
            continue;
        if (!merged.empty() && press.start <= merged.back().stop)
            merged.back().stop = std::max(merged.back().stop, press.stop);
        else
            merged.push_back(press);
    }
    out.pedal = std::move(merged);
    return out;
}
} // namespace nuance
