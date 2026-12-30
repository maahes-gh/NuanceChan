// A small XML reader that remembers where every element stands in the file.
// The score is changed by inserting and replacing text at these places. Everything
// else stays as it is, byte for byte.
#pragma once
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace nuance {
// A message for the person using the program.
struct Problem : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Element {
    std::string_view name;
    std::size_t begin = 0, end = 0;           // from "<" to after the closing ">"
    std::size_t innerBegin = 0, innerEnd = 0; // between the tags, empty for <a/>
    int parent = -1, first = -1, next = -1;   // indices into Document::elements
};

class Document {
  public:
    explicit Document(std::string text);
    const std::string &text() const { return source; }
    const Element &operator[](int index) const { return elements[static_cast<std::size_t>(index)]; }
    int root() const { return elements.empty() ? -1 : 0; }

    int child(int parent, std::string_view name) const; // the first one, or -1
    bool has(int parent, std::string_view name) const { return child(parent, name) >= 0; }
    std::string content(int element) const; // the text of an element without children
    std::string content(int parent, std::string_view name) const;
    int number(int parent, std::string_view name, int fallback) const;
    std::string attribute(int element, std::string_view name) const;

    // for (int c : document.children(e))
    struct Children {
        const Document &document;
        int first;
        struct Iterator {
            const Document &document;
            int index;
            int operator*() const { return index; }
            Iterator &operator++() {
                index = document[index].next;
                return *this;
            }
            bool operator!=(const Iterator &other) const { return index != other.index; }
        };
        Iterator begin() const { return {document, first}; }
        Iterator end() const { return {document, -1}; }
    };
    Children children(int parent) const { return {*this, (*this)[parent].first}; }

  private:
    std::string source;
    std::vector<Element> elements;
};

// Collects changes to a text and applies them in one go.
class Edits {
  public:
    void insert(std::size_t at, std::string text) { replace(at, at, std::move(text)); }
    void replace(std::size_t begin, std::size_t end, std::string text);
    std::string apply(const std::string &source) const;
    bool empty() const { return list.empty(); }

  private:
    struct Edit {
        std::size_t begin, end;
        std::string text;
    };
    std::vector<Edit> list;
};
} // namespace nuance
