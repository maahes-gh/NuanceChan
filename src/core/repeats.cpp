// Puts the measures in the order in which MuseScore plays them. The rules follow
// RepeatList::unwind of MuseScore Studio, so that the notes of the performance
// meet the same notes that will sound in the end.
#include "score.h"
#include <algorithm>

namespace nuance {
namespace {
struct Event {
    enum Kind { Start, End, VoltaStart, VoltaEnd, JumpHere, MarkHere, Section } kind;
    int measure;
    int index = 0;  // volta, jump or marker
    int count = 1;  // Start: how often the passage is played. End: how often it was reached
};
using Section = std::vector<Event>;

// Voltas on top of each other are rare and ambiguous. The later one wins.
std::vector<Volta> tidied(std::vector<Volta> voltas) {
    std::ranges::stable_sort(voltas, {}, &Volta::first);
    std::vector<Volta> out;
    for (auto &volta : voltas) {
        if (!out.empty() && out.back().first == volta.first)
            continue;
        if (!out.empty() && out.back().last >= volta.first)
            out.back().last = volta.first - 1;
        out.push_back(std::move(volta));
    }
    return out;
}

class Unwinder {
  public:
    explicit Unwinder(const Score &score) : s(score), voltas(tidied(score.voltas)) {
        collect();
        for (std::size_t i = 0; i < sections.size() && order.size() < limit; ++i)
            i = unwind(i);
    }
    std::vector<int> order;

  private:
    struct Place {
        std::size_t section, at;
        bool valid = false;
    };
    static constexpr std::size_t limit = 200000; // a score that never ends

    void collect();
    std::size_t unwind(std::size_t section);
    Place find(const std::string &label, std::size_t section, std::size_t at) const;
    void jumpInto(Place target, bool withRepeats);
    void reopenVoltas(Section &section, std::size_t at) const;
    const Marker &marker(const Event &e) const { return measure(e).markers[static_cast<std::size_t>(e.index)]; }
    const Measure &measure(const Event &e) const { return s.measures[static_cast<std::size_t>(e.measure)]; }
    int first(int which) const {
        const auto &e = voltas[static_cast<std::size_t>(which)].endings;
        return e.empty() ? 0 : *e.begin();
    }
    int final(int which) const {
        const auto &e = voltas[static_cast<std::size_t>(which)].endings;
        return e.empty() ? 0 : *e.rbegin();
    }
    void play(int from, int to) {
        for (int m = from; m <= to && order.size() < limit; ++m)
            order.push_back(m);
    }

    const Score &s;
    std::vector<Volta> voltas;
    std::vector<Section> sections;
    // The state of the walk.
    int pass = 1, volta = -1;
    std::size_t start = 0; // the start event the current repeat returns to
};

void Unwinder::collect() {
    const int count = static_cast<int>(s.measures.size());
    Section section{{Event::Start, 0}};
    std::size_t reference = 0, nextVolta = 0;
    int open = -1;
    const auto close = [&](int m) {
        section.push_back({Event::VoltaEnd, m, open});
        open = -1;
    };
    for (int m = 0; m < count; ++m) {
        const auto &measure = s.measures[static_cast<std::size_t>(m)];
        if (nextVolta < voltas.size() && voltas[nextVolta].first == m) {
            if (open >= 0)
                close(m - 1);
            open = static_cast<int>(nextVolta++);
            section.push_back({Event::VoltaStart, m, open});
        }
        if (measure.repeatStart) {
            if (open >= 0 && voltas[static_cast<std::size_t>(open)].first != m)
                close(m - 1);
            reference = section.size();
            section.push_back({Event::Start, m});
        }
        // Marks at the left edge, then those at the right edge, then the jumps.
        for (bool right : {false, true})
            for (std::size_t i = 0; i < measure.markers.size(); ++i)
                if (measure.markers[i].right == right)
                    section.push_back({Event::MarkHere, m, static_cast<int>(i)});
        for (std::size_t i = 0; i < measure.jumps.size(); ++i)
            section.push_back({Event::JumpHere, m, static_cast<int>(i)});
        const bool last = open >= 0 && voltas[static_cast<std::size_t>(open)].last <= m;
        if (!measure.jumps.empty() && last && voltas[static_cast<std::size_t>(open)].open && !measure.repeatEnd)
            close(m);
        if (measure.repeatEnd) {
            section.push_back({Event::End, m, 0, 0});
            section[reference].count += measure.repeatEnd - 1;
            if (open >= 0)
                close(m);
        }
        if (open >= 0 && last && !voltas[static_cast<std::size_t>(open)].open)
            close(m);
        if (measure.sectionEnd || m + 1 == count) {
            if (open >= 0)
                close(m);
            section.push_back({Event::Section, m});
            sections.push_back(std::move(section));
            section = {{Event::Start, m + 1}};
            reference = 0;
        }
    }
}

Unwinder::Place Unwinder::find(const std::string &label, std::size_t section, std::size_t at) const {
    if (label.empty())
        return {};
    if (label == "start")
        return {section, 0, true};
    if (label == "end")
        return {section, sections[section].size() - 1, true};
    const auto fits = [&](std::size_t in, std::size_t i) {
        const auto &e = sections[in][i];
        return e.kind == Event::MarkHere && marker(e).label == label;
    };
    for (std::size_t i = at; i-- > 0;)
        if (fits(section, i))
            return {section, i, true};
    for (std::size_t i = at + 1; i < sections[section].size(); ++i)
        if (fits(section, i))
            return {section, i, true};
    for (std::size_t in = section; in-- > 0;)
        for (std::size_t i = sections[in].size(); i-- > 0;)
            if (fits(in, i))
                return {in, i, true};
    for (std::size_t in = section + 1; in < sections.size(); ++in)
        for (std::size_t i = 0; i < sections[in].size(); ++i)
            if (fits(in, i))
                return {in, i, true};
    return {};
}

void Unwinder::jumpInto(Place target, bool withRepeats) {
    const auto &section = sections[target.section];
    volta = -1;
    start = 0;
    for (std::size_t i = 0; i < target.at; ++i) {
        if (section[i].kind == Event::VoltaStart)
            volta = section[i].index;
        else if (section[i].kind == Event::VoltaEnd)
            volta = -1;
        else if (section[i].kind == Event::Start)
            start = i;
    }
    if (withRepeats)
        pass = volta >= 0 ? std::max(1, first(volta)) : 1;
    else
        pass = volta >= 0 && final(volta) ? final(volta) : section[start].count;
}

// After a jump into a volta that is not the last one, the repeat goes on from there:
// each volta ahead may send the music back as often as it has endings left.
void Unwinder::reopenVoltas(Section &section, std::size_t at) const {
    const int total = section[start].count;
    if (volta < 0 || pass >= total || start >= at)
        return;
    int box = -1, done = 1;
    for (std::size_t i = start + 1; i < section.size() && section[i].kind != Event::Start && done < total; ++i) {
        auto &event = section[i];
        if (event.kind == Event::VoltaStart) {
            box = final(event.index) < pass ? -1 : event.index;
        } else if (event.kind == Event::End) {
            const int times = measure(event).repeatEnd;
            if (box >= 0) {
                const auto &endings = voltas[static_cast<std::size_t>(box)].endings;
                const auto left = std::ranges::count_if(endings, [&](int n) { return n >= pass; });
                event.count = times - static_cast<int>(left) - 1;
            }
            done += times - 1;
        }
    }
}

std::size_t Unwinder::unwind(std::size_t index) {
    pass = 1;
    volta = -1;
    start = 0;
    Place until, then;
    std::set<std::pair<const Jump *, int>> taken;
    const Jump *active = nullptr;
    bool finalPass = false;
    int from = sections[index][0].measure; // the first measure that is not played yet, -1 after a repeat
    std::size_t at = 1;
    while (at < sections[index].size() && order.size() < limit) {
        auto &section = sections[index];
        auto &event = section[at];
        const int total = section[start].count;
        const auto lastPass = [&] { return pass >= total || (volta >= 0 && pass == final(volta)); };
        switch (event.kind) {
        case Event::Section:
            if (from >= 0)
                play(from, event.measure);
            break;
        case Event::VoltaStart: {
            volta = event.index;
            const auto &box = voltas[static_cast<std::size_t>(volta)];
            const bool afterRepeats = pass > 1 && pass >= total && first(volta) > pass;
            if (box.endings.contains(pass) || box.endings.empty() || afterRepeats)
                break;
            if (from >= 0)
                play(from, event.measure - 1);
            while (section[at].kind != Event::VoltaEnd)
                ++at;
            volta = -1;
            from = section[at].measure + 1;
            if (from >= static_cast<int>(s.measures.size()))
                from = -1;
            break;
        }
        case Event::VoltaEnd:
            volta = -1;
            break;
        case Event::Start: {
            if (from < 0) {
                from = event.measure;
                break;
            }
            const int wanted = finalPass ? event.count : 1;
            if (pass != wanted) {
                play(from, event.measure - 1);
                from = event.measure;
                pass = wanted;
            }
            start = at;
            break;
        }
        case Event::End:
            ++event.count;
            if (pass < total && event.count < measure(event).repeatEnd) {
                if (from >= 0)
                    play(from, event.measure);
                from = -1;
                volta = -1;
                at = start;
                ++pass;
                continue; // look at the start of the repeat again
            }
            break;
        case Event::JumpHere: {
            const auto &jump = measure(event).jumps[static_cast<std::size_t>(event.index)];
            if (active == &jump)
                finalPass = false;
            if (!lastPass() || !taken.insert({&jump, pass}).second)
                break;
            const auto target = find(jump.to, index, at);
            until = find(jump.until, index, at);
            then = find(jump.continueAt, index, at);
            if (!target.valid)
                break;
            if (from >= 0)
                play(from, event.measure);
            active = &jump;
            jumpInto(target, jump.playRepeats);
            index = target.section;
            at = target.at;
            finalPass = !jump.playRepeats;
            for (std::size_t i = at + 1; until.valid && i < sections[index].size(); ++i) {
                auto &end = sections[index][i];
                if (end.kind == Event::End && end.count)
                    end.count = finalPass ? measure(end).repeatEnd : 0;
            }
            reopenVoltas(sections[index], at);
            from = sections[index][at].measure;
            break;
        }
        case Event::MarkHere:
            if (!until.valid || until.section != index || until.at != at || !lastPass())
                break;
            if (from >= 0)
                play(from, event.measure);
            from = -1;
            until.valid = false;
            finalPass = false;
            if (!then.valid)
                return index;
            jumpInto(then, true);
            index = then.section;
            at = then.at;
            if (sections[index][start].measure != sections[index][at].measure)
                start = at;
            from = sections[index][at].measure;
            break;
        }
        ++at;
    }
    return index;
}
} // namespace

std::vector<int> playOrder(const Score &score) { return Unwinder(score).order; }
} // namespace nuance
