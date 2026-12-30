#include "motion.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

QEasingCurve easing(Ease ease) {
    QEasingCurve curve(QEasingCurve::BezierSpline);
    const auto bezier = [&](double x1, double y1, double x2, double y2) {
        curve.addCubicBezierSegment({x1, y1}, {x2, y2}, {1, 1});
    };
    switch (ease) {
    case Ease::Enter: bezier(0, .31, .18, .99); break;
    case Ease::Leave: bezier(.64, .08, 1, .97); break;
    case Ease::Reveal: bezier(.87, .05, .02, .97); break;
    case Ease::Unfold: bezier(.7, .01, .23, 1); break;
    case Ease::Clock: return QEasingCurve::Linear;
    case Ease::Pop:
        curve.addCubicBezierSegment({.12, .5}, {.24, 1.2}, {.4, 1.2});
        curve.addCubicBezierSegment({.52, 1.2}, {.58, .94}, {.7, .94});
        curve.addCubicBezierSegment({.8, .94}, {.88, 1}, {1, 1});
        break;
    }
    return curve;
}

bool animated() {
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
    setEasingCurve(easing(ease));
    setDuration(ms);
    start();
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
