// Exact musical time. Tuplets add up without rounding, so positions can be compared.
#pragma once
#include <cstdint>
#include <numeric>
#include <string>
#include <string_view>

namespace nuance {
struct Fraction {
    std::int64_t num = 0, den = 1;

    constexpr Fraction() = default;
    constexpr Fraction(std::int64_t n, std::int64_t d = 1) : num(n), den(d) {
        if (den < 0)
            num = -num, den = -den;
        if (const auto g = std::gcd(num, den); g > 1)
            num /= g, den /= g;
        if (!den)
            num = 0, den = 1;
    }
    static Fraction parse(std::string_view text); // "3/8", "-1/4" or "2"
    std::string text() const { return std::to_string(num) + "/" + std::to_string(den); }
    // Whole notes to quarter notes: the unit of tempo.
    constexpr double beats() const { return 4.0 * static_cast<double>(num) / static_cast<double>(den); }

    friend constexpr Fraction operator+(Fraction a, Fraction b) {
        const auto g = std::gcd(a.den, b.den);
        return {a.num * (b.den / g) + b.num * (a.den / g), a.den / g * b.den};
    }
    friend constexpr Fraction operator-(Fraction a) { return {-a.num, a.den}; }
    friend constexpr Fraction operator-(Fraction a, Fraction b) { return a + -b; }
    friend constexpr Fraction operator*(Fraction a, Fraction b) {
        const auto g = std::gcd(a.num, b.den), h = std::gcd(b.num, a.den);
        return {(a.num / (g ? g : 1)) * (b.num / (h ? h : 1)), (a.den / (h ? h : 1)) * (b.den / (g ? g : 1))};
    }
    Fraction &operator+=(Fraction b) { return *this = *this + b; }
    friend constexpr bool operator==(Fraction a, Fraction b) { return a.num == b.num && a.den == b.den; }
    friend constexpr auto operator<=>(Fraction a, Fraction b) {
        const auto g = std::gcd(a.den, b.den);
        return a.num * (b.den / g) <=> b.num * (a.den / g);
    }
};
} // namespace nuance
