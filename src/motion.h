// Movement. Every kind of change has its own easing, and none moves at an even pace.
#pragma once
#include <QEasingCurve>
#include <QPointF>
#include <QVariantAnimation>
#include <functional>

enum class Ease {
    Enter,  // fast at first, then settling: something arrives
    Leave,  // slow at first, then gone: something makes room
    Reveal, // hardly moves, rushes, and lands softly: a whole surface changes
    Unfold, // the curves rise out of the flat line
    Pop,    // goes too far and comes back: a file has been taken
    Clock   // even, only to drive parts that each have an easing of their own
};
QEasingCurve easing(Ease ease);

// Whether Windows is set to show animations.
bool animated();

// A number on its way to a new value. Calls "changed" at every step.
class Motion : public QVariantAnimation {
  public:
    Motion(QObject *parent, double start, std::function<void()> changed);
    void go(double target, int ms, Ease ease, std::function<void()> done = {});
    void set(double value); // at once
    double now() const { return at; }

  protected:
    void updateCurrentValue(const QVariant &value) override;

  private:
    double at;
    std::function<void()> changed, done;
};
