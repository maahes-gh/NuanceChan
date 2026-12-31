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
    Glide,  // leaves and lands softly: something goes from one place to another
    Pop,    // goes too far and comes back: a file has been taken
    Clock   // even, only to drive parts that each have an easing of their own
};
double eased(Ease ease, double progress); // where it is after this part of the time, from 0 to 1

// One part of a movement that is driven by a clock: where it is after "ms".
double stage(double ms, double delay, double length, Ease ease);

// What swings and comes to rest: from 1 at the start through 0 to the other side, and less each time.
double swing(double ms, double period, double rest);

// Whether Windows is set to show animations.
bool animated();

// A number on its way to a new value. Calls "changed" at every step.
class Motion : public QVariantAnimation {
  public:
    Motion(QObject *parent, double start, std::function<void()> changed);
    void go(double target, int ms, Ease ease, std::function<void()> done = {});
    void run(int ms, std::function<void()> done = {}); // a clock from 0 to ms
    void set(double value);                            // at once
    double now() const { return at; }

  protected:
    void updateCurrentValue(const QVariant &value) override;

  private:
    double at;
    std::function<void()> changed, done;
};

// Time that goes on for as long as something lasts, such as work in progress.
class Ticker : public QAbstractAnimation {
  public:
    Ticker(QObject *parent, std::function<void()> changed);
    void run(bool on); // stands still when Windows shows no animations
    double seconds() const { return currentTime() / 1000.; }
    double steps(double beat) const; // counts the beats, with a soft step from one to the next
    void setCalm(bool on) { calm = on; }
    int duration() const override { return -1; }

  protected:
    void updateCurrentTime(int ms) override;

  private:
    std::function<void()> changed;
    int shown = 0;
    bool calm = false;
};
