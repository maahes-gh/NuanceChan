#include "motion.h"
#include <QCoreApplication>
#include <array>
#include <cmath>
#include <numbers>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

static QEasingCurve make(Ease ease) {
    QEasingCurve curve(QEasingCurve::BezierSpline);
    const auto bezier = [&](double x1, double y1, double x2, double y2) {
        curve.addCubicBezierSegment({x1, y1}, {x2, y2}, {1, 1});
    };
    switch (ease) {
    case Ease::Enter: bezier(0, .31, .18, .99); break;
    case Ease::Leave: bezier(.64, .08, 1, .97); break;
    case Ease::Reveal: bezier(.87, .05, .02, .97); break;
    case Ease::Unfold: bezier(.7, .01, .23, 1); break;
    case Ease::Glide: bezier(.78, .01, .19, .98); break;
    case Ease::Clock: return QEasingCurve::Linear;
    case Ease::Pop:
        curve.addCubicBezierSegment({.12, .5}, {.24, 1.2}, {.4, 1.2});
        curve.addCubicBezierSegment({.52, 1.2}, {.58, .94}, {.7, .94});
        curve.addCubicBezierSegment({.8, .94}, {.88, 1}, {1, 1});
        break;
    }
    return curve;
}

// A chart asks for hundreds of values in each frame, so the curves are solved only once.
double eased(Ease ease, double progress) {
    constexpr int steps = 512;
    static const auto all = [] {
        std::array<std::array<double, steps + 2>, static_cast<std::size_t>(Ease::Clock) + 1> values;
        for (std::size_t i = 0; i < values.size(); ++i) {
            const auto curve = make(static_cast<Ease>(i));
            for (int step = 0; step <= steps; ++step)
                values[i][std::size_t(step)] = curve.valueForProgress(double(step) / steps);
            values[i][steps + 1] = 1;
        }
        return values;
    }();
    const double at = std::clamp(progress, 0., 1.) * steps;
    const auto before = static_cast<std::size_t>(at);
    const auto &values = all[static_cast<std::size_t>(ease)];
    return std::lerp(values[before], values[before + 1], at - double(before));
}

double stage(double ms, double delay, double length, Ease ease) { return eased(ease, (ms - delay) / length); }

double swing(double ms, double period, double rest) {
    if (ms < 0 || ms >= rest)
        return 0;
    const double left = 1 - ms / rest;
    return std::cos(2 * std::numbers::pi * ms / period) * left * left;
}

bool animated() {
    if (qApp->property("still").toBool()) // for the tests
        return false;
    BOOL on = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
    return on;
}

Motion::Motion(QObject *parent, double start, std::function<void()> c)
    : QVariantAnimation(parent), at(start), changed(std::move(c)) {
    connect(this, &QVariantAnimation::finished, this, [this] {
        if (const auto last = std::exchange(done, {}))
            last();
    });
}

void Motion::go(double target, int ms, Ease ease, std::function<void()> whenDone) {
    if (ms <= 0 || !animated()) {
        set(target);
        if (whenDone)
            whenDone();
        return;
    }
    stop();
    done = std::move(whenDone);
    setStartValue(at);
    setEndValue(target);
    setEasingCurve(make(ease));
    setDuration(ms);
    start();
}

void Motion::run(int ms, std::function<void()> whenDone) {
    at = 0;
    go(ms, ms, Ease::Clock, std::move(whenDone));
}

void Motion::set(double value) {
    stop();
    done = {};
    at = value;
    changed();
}

void Motion::updateCurrentValue(const QVariant &value) {
    if (state() == Stopped && duration() > 0)
        return; // Qt reports the start value while the animation is being set up
    at = value.toDouble();
    changed();
}

Ticker::Ticker(QObject *parent, std::function<void()> c) : QAbstractAnimation(parent), changed(std::move(c)) {}

// Half of the frames are enough for what goes on for minutes.
void Ticker::updateCurrentTime(int ms) {
    if (calm && ms > 0 && ms - shown < 30)
        return;
    shown = ms;
    changed();
}

void Ticker::run(bool on) {
    if (on && state() != Running && animated())
        start();
    else if (!on)
        stop();
}

double Ticker::steps(double beat) const {
    const double at = seconds() / beat;
    return std::floor(at) + eased(Ease::Glide, at - std::floor(at));
}
