#include "xml.h"
#include "fraction.h"
#include <algorithm>
#include <charconv>

namespace nuance {
namespace {
bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

[[noreturn]] void damaged() {
    throw Problem(say("楽譜の中身(XML)が壊れています。", "The contents of the score (XML) are damaged."));
}

int toInt(std::string_view text, int fallback) {
    int value = fallback;
    if (!text.empty() && text.front() == '+')
        text.remove_prefix(1);
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc() ? value : fallback;
}

std::string decode(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '&') {
            static constexpr std::pair<std::string_view, char> names[] = {
                {"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&quot;", '"'}, {"&apos;", '\''}};
            const auto found = std::ranges::find_if(
                names, [&](const auto &name) { return text.substr(i).starts_with(name.first); });
            if (found != std::end(names)) {
                out += found->second;
                i += found->first.size() - 1;
                continue;
            }
        }
        out += text[i];
    }
    return out;
}
} // namespace

Fraction Fraction::parse(std::string_view text) {
    const auto slash = text.find('/');
    const int n = toInt(text.substr(0, slash), 0);
    return {n, slash == std::string_view::npos ? 1 : toInt(text.substr(slash + 1), 1)};
}

Document::Document(std::string text) : source(std::move(text)) {
    const std::string_view s = source;
    std::vector<int> open, last; // the open elements and the newest child of each
    std::size_t at = 0;
    const auto skipPast = [&](std::string_view mark) {
        const auto found = s.find(mark, at);
        if (found == std::string_view::npos)
            damaged();
        at = found + mark.size();
    };
    while ((at = s.find('<', at)) != std::string_view::npos) {
        const auto rest = s.substr(at);
        if (rest.starts_with("<!--")) {
            skipPast("-->");
        } else if (rest.starts_with("<![CDATA[")) {
            skipPast("]]>");
        } else if (rest.starts_with("<?") || rest.starts_with("<!")) {
            skipPast(">");
        } else if (rest.starts_with("</")) {
            if (open.empty())
                damaged();
            auto &element = elements[static_cast<std::size_t>(open.back())];
            element.innerEnd = at;
            if (!s.substr(at + 2).starts_with(element.name))
                damaged();
            skipPast(">");
            element.end = at;
            open.pop_back();
            last.pop_back();
        } else {
            Element element;
            element.begin = at++;
            const auto nameAt = at;
            while (at < s.size() && !isSpace(s[at]) && s[at] != '>' && s[at] != '/')
                ++at;
            element.name = s.substr(nameAt, at - nameAt);
            for (char quote = 0; at < s.size() && (quote || s[at] != '>'); ++at) {
                if (quote ? s[at] == quote : s[at] == '"' || s[at] == '\'')
                    quote = quote ? '\0' : s[at];
            }
            if (at >= s.size() || element.name.empty())
                damaged();
            const bool closed = s[at - 1] == '/';
            element.innerBegin = element.innerEnd = element.end = ++at;
            const int index = static_cast<int>(elements.size());
            if (!open.empty()) {
                element.parent = open.back();
                auto &link = last.back() < 0 ? elements[static_cast<std::size_t>(open.back())].first
                                             : elements[static_cast<std::size_t>(last.back())].next;
                link = index;
                last.back() = index;
            }
            elements.push_back(element);
            if (!closed) {
                open.push_back(index);
                last.push_back(-1);
            }
        }
    }
    if (!open.empty() || elements.empty())
        damaged();
}

int Document::child(int parent, std::string_view name) const {
    for (int c : children(parent))
        if ((*this)[c].name == name)
            return c;
    return -1;
}

std::string Document::content(int element) const {
    if (element < 0)
        return {};
    const auto &e = (*this)[element];
    auto inner = std::string_view(source).substr(e.innerBegin, e.innerEnd - e.innerBegin);
    while (!inner.empty() && isSpace(inner.front()))
        inner.remove_prefix(1);
    while (!inner.empty() && isSpace(inner.back()))
        inner.remove_suffix(1);
    return decode(inner);
}

std::string Document::content(int parent, std::string_view name) const {
    return content(child(parent, name));
}

int Document::number(int parent, std::string_view name, int fallback) const {
    return toInt(content(parent, name), fallback);
}

std::string Document::attribute(int element, std::string_view name) const {
    const auto &e = (*this)[element];
    std::string_view s = source;
    const auto stop = s.find('>', e.begin);
    for (auto at = e.begin + 1 + e.name.size(); at < stop;) {
        while (at < stop && isSpace(s[at]))
            ++at;
        const auto equals = s.find('=', at);
        if (equals == std::string_view::npos || equals + 1 >= stop)
            break;
        const char quote = s[equals + 1];
        const auto close = s.find(quote, equals + 2);
        if (close == std::string_view::npos)
            break;
        if (s.substr(at, equals - at) == name)
            return decode(s.substr(equals + 2, close - equals - 2));
        at = close + 1;
    }
    return {};
}

void Edits::replace(std::size_t begin, std::size_t end, std::string text) {
    list.push_back({begin, end, std::move(text)});
}

std::string Edits::apply(const std::string &source) const {
    auto sorted = list;
    // Insertions at the same place keep the order in which they were made.
    std::ranges::stable_sort(sorted, {}, &Edit::begin);
    std::string out;
    std::size_t size = source.size(), at = 0;
    for (const auto &edit : sorted)
        size += edit.text.size();
    out.reserve(size);
    for (const auto &edit : sorted) {
        if (edit.begin < at)
            throw std::logic_error("overlapping edits");
        out.append(source, at, edit.begin - at);
        out += edit.text;
        at = edit.end;
    }
    return out.append(source, at);
}
} // namespace nuance
