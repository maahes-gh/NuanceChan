#include "chart.h"
#include "language.h"
#include "theme.h"
#include "widgets.h"
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <cmath>
#include <numbers>

static QString keys() {
    return say("左右の矢印キーで小節を選べます。", "Use the left and right arrow keys to choose a measure.");
}

bool Column::poor() const { return played && strikes >= 4 && fraction() < .6; }

Chart::Chart(QWidget *parent)
    : QWidget(parent), unfold(this, 1, [this] { update(); }), fade(this, 1, [this] { update(); }),
      busy(this, 0, [this] { time.run(true), update(); }), drawn(this, 1, [this] { update(); }),
      words(this, 1, [this] { update(); }), glide(this, 0, [this] { update(); }), near(this, 0, [this] { update(); }),
      time(this, [this] {
          std::erase_if(plucks, [this](const Pluck &p) { return time.seconds() - p.since > 2.4; });
          time.setCalm(plucks.empty() && busy.now() >= 1);
          if (plucks.empty() && busy.now() <= 0)
              time.run(false);
          if (bars.empty())
              update(0, int(rest) - 44, width(), 88);
      }) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAccessibleName(say("演奏のテンポとベロシティ", "Tempo and velocity of the performance"));
}

void Chart::setBars(std::vector<Column> next, int tempoMarks, const QString &wider) {
    marks = tempoMarks;
    const bool same = bars.size() == next.size();
    double bpm = 0, loudness = 0, heard = 0, count = 0;
    double low = 1e9, high = 0;
    for (const auto &b : next)
        if (b.played) {
            bpm += b.bpm;
            loudness += b.velocity * b.matched;
            heard += b.matched;
            ++count;
            low = qMin(low, b.slow);
            high = qMax(high, b.fast);
        }
    if (!count)
        return;
    if (same) { // When settings change mid-animation, start at the visible curve.
        for (std::size_t i = 0; i < bars.size(); ++i) {
            const double progress = grown(i, Row::Tempo);
            for (auto field : {&Column::bpm, &Column::slow, &Column::fast})
                bars[i].*field = std::lerp(before[i].*field, bars[i].*field, progress);
            const double velocityProgress = grown(i, Row::Velocity);
            for (auto field : {&Column::velocity, &Column::soft, &Column::loud})
                bars[i].*field = std::lerp(before[i].*field, bars[i].*field, velocityProgress);
        }
        before = std::move(bars);
        divided = false; // the string is gone
    } else { // a new song: from a flat line, the way the score was typed in
        divided = bars.empty();
        before = next;
        for (auto &b : before) {
            b.bpm = b.slow = b.fast = bpm / count;
            b.velocity = b.soft = b.loud = loudness / qMax(1., heard);
            b.matched = 0;
        }
    }
    bars = std::move(next);
    widened = wider;
    tempo = scaleFor(low, high);
    velocity = {0, 127, 40};
    message.clear();
    problem = false;
    busy.set(0);
    plucks.clear();
    point(-1);
    const auto name = marks ? QString(say("テンポ記号%1個、ベロシティと照合結果",
                                          "Tempo marks: %1. Velocity and matched notes")).arg(marks)
                            : say("テンポの試算(保存しません)、ベロシティと照合結果",
                                  "Estimated tempo (not saved), velocity and matched notes");
    setAccessibleName(widened.isEmpty() ? name : name + say("。ベロシティの", ". Velocity ") + widened);
    setAccessibleDescription(keys());
    fade.go(1, 200, Ease::Enter);
    unfold.set(0);
    unfold.go(1, same ? 700 : 1400, Ease::Clock);
}

void Chart::clear(const QString &text, Mood mood) {
    if (text != message || !bars.empty()) {
        words.set(0);
        words.go(1, 380, Ease::Enter);
    }
    bars.clear();
    before.clear();
    message = text;
    problem = mood == Mood::Problem;
    pointed = -1;
    near.set(0);
    setBusy(mood == Mood::Busy);
    setAccessibleName(say("照合結果", "Matching result"));
    setAccessibleDescription(text);
    fade.go(1, 200, Ease::Enter);
}

void Chart::setBusy(bool on) {
    if (!bars.empty())
        fade.go(on ? .45 : 1, 200, on ? Ease::Leave : Ease::Enter);
    else
        busy.go(on, on ? 500 : 700, Ease::Enter);
}

void Chart::arrive() {
    drawn.set(0);
    QTimer::singleShot(260, this, [this] {
        drawn.go(1, 720, Ease::Glide, [this] { pluck(.5, 16); });
    });
}

// A string that is pulled at one point and let go: a sum of its natural vibrations.
void Chart::pluck(double at, double height) {
    if (!bars.empty() || problem || !animated())
        return;
    if (plucks.size() == 6)
        plucks.erase(plucks.begin());
    const bool running = time.state() == Ticker::Running;
    plucks.push_back({running ? time.seconds() : 0, std::clamp(at, .06, .94), height});
    time.run(true);
}

double Chart::string(double at) const {
    using std::numbers::pi;
    if (time.state() != Ticker::Running)
        return 0;
    constexpr double pull = .07; // seconds until it is let go
    double y = 0;
    for (const auto &p : plucks) {
        const double since = time.seconds() - p.since, free = qMax(0., since - pull);
        const double pulled = eased(Ease::Enter, since / pull);
        for (int n = 1; n <= 7; ++n)
            y += p.height * pulled * 2 / (n * n * pi * pi * p.at * (1 - p.at)) * std::sin(n * pi * p.at) *
                 std::sin(n * pi * at) * std::cos(2 * pi * 2.4 * n * free) * std::exp(-(1.5 + .55 * n) * free);
    }
    if (busy.now() > 0) { // waves run along it from the left to the right
        const double s = time.seconds();
        y += 15 * busy.now() * std::sin(pi * at) * std::sin(2 * pi * (2.6 * at - .8 * s)) *
             (.62 + .38 * std::sin(2 * pi * (.7 * at - .27 * s)));
    }
    return y;
}

Chart::Scale Chart::scaleFor(double low, double high) {
    const double room = qMax(10., (high - low) * .12);
    low = qMax(0., low - room);
    high += room;
    double step = 5;
    for (double next : {10., 20., 50., 100., 200., 500.})
        if ((high - low) / step > 4)
            step = next;
    return {low, high, step};
}

// The measures rise one after the other, from the left to the right.
double Chart::grown(std::size_t bar, Row row) const {
    if (unfold.now() >= 1)
        return 1;
    const double late = bars.size() > 1 ? double(bar) / double(bars.size() - 1) : 0;
    // Each row follows the preceding one by 60 ms on a new song, 30 ms on
    // a settings change. The last bar still settles within the same duration.
    const double delay = (460 * late + 60 * static_cast<int>(row)) / 1400;
    return eased(Ease::Unfold, (unfold.now() - delay) * 1400 / 820);
}

// The string divides into the two curves, each on its way to its own panel.
double Chart::risen(double y) const {
    return divided ? std::lerp(rest, y, stage(unfold.now() * 1400, 0, 560, Ease::Glide)) : y;
}

double Chart::x(double bar) const { return plot.left() + plot.width() * bar / double(bars.size()); }

void Chart::point(int bar) {
    if (bars.empty())
        bar = -1;
    if (bar == pointed)
        return;
    if (bar >= 0) { // the line slides over to the next measure
        if (pointed < 0)
            glide.set(bar + .5);
        else
            glide.go(bar + .5, 180, Ease::Enter);
        near.go(1, 160, Ease::Enter);
    } else {
        near.set(0);
    }
    pointed = bar;
    if (!bars.empty())
        setAccessibleDescription(bar >= 0 ? describe(bars[size_t(bar)]).join(say("、", ", ")) : keys());
    update();
}

void Chart::mouseMoveEvent(QMouseEvent *event) {
    const auto at = event->position();
    // The pointer brushes the string.
    if (bars.empty() && brushed >= 0 && (brushed < rest) != (at.y() < rest))
        pluck(at.x() / width(), std::clamp(at.y() - brushed, -26., 26.) * .7 + (at.y() > brushed ? 6 : -6));
    brushed = at.y();
    const bool inside = !bars.empty() && at.x() >= plot.left() && at.x() < plot.right();
    point(inside ? qBound(0, int((at.x() - plot.left()) / plot.width() * double(bars.size())), int(bars.size()) - 1)
                 : -1);
}

void Chart::leaveEvent(QEvent *) {
    brushed = -1;
    point(-1);
}

void Chart::focusInEvent(QFocusEvent *event) {
    keyboard = event->reason() != Qt::MouseFocusReason;
    update();
    QWidget::focusInEvent(event);
}

void Chart::focusOutEvent(QFocusEvent *event) {
    keyboard = false;
    point(-1);
    update();
    QWidget::focusOutEvent(event);
}

void Chart::keyPressEvent(QKeyEvent *event) {
    const int last = int(bars.size()) - 1;
    switch (event->key()) {
    case Qt::Key_Left: point(qMax(0, pointed < 0 ? 0 : pointed - 1)); break;
    case Qt::Key_Right: point(qMin(last, pointed + 1)); break;
    case Qt::Key_Home: point(0); break;
    case Qt::Key_End: point(last); break;
    case Qt::Key_Escape: point(-1); break;
    default: QWidget::keyPressEvent(event);
    }
}

QStringList Chart::describe(const Column &b) {
    QStringList lines{QString(say("%1小節", "Measure %1")).arg(b.number)};
    if (!b.played)
        return lines << say("演奏に含まれていません", "Not in the performance");
    lines << QString(say("テンポ %1 (%2～%3 BPM)", "Tempo %1 (%2–%3 BPM)"))
                 .arg(qRound(b.bpm))
                 .arg(qRound(b.slow))
                 .arg(qRound(b.fast));
    if (b.matched)
        lines << QString(say("ベロシティ %1 (%2～%3)", "Velocity %1 (%2–%3)"))
                     .arg(qRound(b.velocity))
                     .arg(qRound(b.soft))
                     .arg(qRound(b.loud));
    if (b.strikes)
        lines << QString(say("照合 %1/%2音", "Matched %1 of %2")).arg(b.matched).arg(b.strikes);
    return lines;
}

void Chart::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (keyboard) {
        p.setPen(QPen(theme().ink, 1));
        p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 8, 8);
    }
    if (bars.empty()) {
        paintMessage(p);
        return;
    }
    p.setOpacity(fade.now());
    plot = QRectF(rect()).adjusted(44, 8, -12, -26);
    const double gap = 34, strip = 22;
    const double height = plot.height() - 2 * gap - strip - 20;
    const QRectF top(plot.left(), plot.top() + 20, plot.width(), height * .55);
    const QRectF middle(plot.left(), top.bottom() + gap, plot.width(), height * .45);
    const QRectF bottom(plot.left(), middle.bottom() + gap, plot.width(), strip);
    paintPanel(p, top,
               marks ? QString(say("テンポ (BPM)　折れ線は平均、縦線は小節内の幅　　テンポ記号 %1個",
                                   "Tempo (BPM): average line, bars show the range in a measure.  Tempo marks: %1"))
                           .arg(marks)
                     : say("テンポの試算 (BPM)　楽譜のテンポをそのまま使います",
                           "Estimated tempo (BPM). The tempo of the score is kept."),
               tempo, theme().tempo);
    paintTempo(p, top);
    paintPanel(p, middle,
               say("ベロシティ　線は平均、帯は幅　　", "Velocity: average line, band shows the range.  ") + widened,
               velocity, theme().velocity);
    paintVelocity(p, middle);
    paintPanel(p, bottom, say("照合できた音の割合", "Share of matched notes"), {}, {});
    paintMatches(p, bottom);
    paintNumbers(p, bottom);
    if (pointed >= 0)
        paintPointer(p, top, middle, bottom);
}

// Before there is a performance, the music is a flat line.
void Chart::paintMessage(QPainter &p) {
    const auto &t = theme();
    const double y = rest = std::round(height() / 2.);
    auto font = this->font();
    font.setPixelSize(14);
    p.setFont(font);
    const double shown = words.now();
    const QRectF box(24, y + (problem ? 14 : 30) + 10 * (1 - shown), width() - 48, height() / 2. - 30);
    if (problem) {
        const double shiver = 8 * swing(shown * 520, 150, 520);
        drawShape(p, QRectF(width() / 2. - 14 + shiver, y - 32, 28, 28), Shape::Alarm, t.alarm);
    } else {
        const double left = 24, wide = width() - 48, half = drawn.now() / 2;
        const int steps = time.state() == Ticker::Running ? qMax(2, int(wide / 8)) : 1;
        QPolygonF points;
        points.reserve(steps + 1);
        for (int i = 0; i <= steps; ++i) {
            const double at = .5 + half * (2. * i / steps - 1);
            points << QPointF(left + wide * at, y + string(at));
        }
        double life = busy.now(); // it takes the colours of the curves that it will become
        for (const auto &pluck : plucks)
            life = qMax(life, std::exp(-2.2 * (time.seconds() - pluck.since)));
        QLinearGradient colors(left, 0, left + wide, 0);
        const auto between = [&](const QColor &to) {
            const auto part = static_cast<float>(life);
            return QColor::fromRgbF(std::lerp(t.line.redF(), to.redF(), part), std::lerp(t.line.greenF(), to.greenF(), part),
                                    std::lerp(t.line.blueF(), to.blueF(), part),
                                    std::lerp(t.line.alphaF(), to.alphaF(), part));
        };
        colors.setColorAt(0, between(t.tempo));
        colors.setColorAt(1, between(t.velocity));
        p.setPen(QPen(colors, 2, Qt::SolidLine, Qt::RoundCap, Qt::BevelJoin));
        p.drawPolyline(points);
    }
    p.setOpacity(shown);
    p.setPen(problem ? t.ink : t.second);
    p.drawText(box, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, message);
}

static double level(const QRectF &area, double value, double low, double high) {
    return area.bottom() - area.height() * (value - low) / (high - low);
}

void Chart::paintPanel(QPainter &p, const QRectF &area, const QString &title, const Scale &scale,
                       const QColor &color) {
    const auto &t = theme();
    auto font = this->font();
    font.setPixelSize(12);
    p.setFont(font);
    p.setPen(t.second);
    const double told = divided ? stage(unfold.now() * 1400, 260, 420, Ease::Enter) : 1; // not on top of the string
    p.setOpacity(fade.now() * told);
    double indent = 0;
    if (color.isValid()) { // the sign of the curve
        p.setPen(QPen(color, 3, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(area.left() + 2, area.top() - 12.5), QPointF(area.left() + 11, area.top() - 12.5));
        p.setPen(t.second);
        indent = 19;
    }
    p.drawText(QRectF(area.left() + indent, area.top() - 22, area.width() - indent, 18),
               Qt::AlignLeft | Qt::AlignVCenter, title);
    font.setPixelSize(11);
    p.setFont(font);
    p.setOpacity(fade.now());
    if (scale.high <= 1 || area.height() <= 0) // the strip at the bottom needs no numbers
        return;
    double step = scale.step; // fewer lines when the window is small
    while (area.height() * step / (scale.high - scale.low) < 18)
        step *= 2;
    for (double v = std::ceil(scale.low / step) * step; v <= scale.high; v += step) {
        const double y = std::round(level(area, v, scale.low, scale.high)) + .5;
        p.setPen(QPen(faded(t.line, .6), 1));
        p.setOpacity(fade.now());
        const double far = divided ? stage(unfold.now() * 1400, 0, 640, Ease::Glide) : 1;
        p.drawLine(QPointF(area.left(), y), QPointF(area.left() + area.width() * far, y));
        p.setPen(t.muted);
        p.setOpacity(fade.now() * told);
        p.drawText(QRectF(0, y - 9, area.left() - 8, 18), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(qRound(v)));
    }
    p.setOpacity(fade.now());
}

// Round corners cannot be seen when the points lie close together, and they take the most time.
static Qt::PenJoinStyle joinFor(std::size_t points) { return points > 150 ? Qt::BevelJoin : Qt::RoundJoin; }

void Chart::paintTempo(QPainter &p, const QRectF &area) {
    QPainterPath path;
    bool open = false;
    if (unfold.now() >= 1)
        p.setClipRect(area.adjusted(-2, -4, 2, 4));
    auto range = theme().tempo;
    range.setAlpha(204);
    for (std::size_t i = 0; i < bars.size(); ++i) {
        if (!bars[i].played) {
            open = false;
            continue;
        }
        const double share = grown(i, Row::Tempo);
        const auto y = [&](double Column::*value) {
            return risen(level(area, std::lerp(before[i].*value, bars[i].*value, share), tempo.low, tempo.high));
        };
        const QPointF at(x(double(i) + .5), y(&Column::bpm));
        const double high = y(&Column::fast);
        p.fillRect(QRectF(at.x() - .75, high, 1.5, y(&Column::slow) - high), range);
        const bool alone = !open && (i + 1 == bars.size() || !bars[i + 1].played);
        if (alone) {
            path.moveTo(at - QPointF(2, 0));
            path.lineTo(at + QPointF(2, 0));
        } else if (open) {
            path.lineTo(at);
        } else {
            path.moveTo(at);
        }
        open = true;
    }
    p.setPen(QPen(theme().tempo, 2, Qt::SolidLine, Qt::RoundCap, joinFor(bars.size())));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
    p.setClipping(false);
}

void Chart::paintVelocity(QPainter &p, const QRectF &area) {
    QPolygonF upper, lower;
    QPainterPath line, band;
    const auto finish = [&] {
        if (upper.size() > 1) {
            auto outline = upper;
            for (auto it = lower.crbegin(); it != lower.crend(); ++it)
                outline << *it;
            band.addPolygon(outline);
            band.closeSubpath();
        }
        upper.clear();
        lower.clear();
    };
    bool open = false;
    for (std::size_t i = 0; i < bars.size(); ++i) {
        if (!bars[i].played || !bars[i].matched) { // nothing was heard, so there is nothing to show
            finish();
            open = false;
            continue;
        }
        const double share = grown(i, Row::Velocity), at = x(double(i) + .5);
        const auto y = [&](double Column::*value) {
            return risen(level(area, std::lerp(before[i].*value, bars[i].*value, share), velocity.low, velocity.high));
        };
        upper << QPointF(at, y(&Column::loud));
        lower << QPointF(at, y(&Column::soft));
        const QPointF centre(at, y(&Column::velocity));
        if (open)
            line.lineTo(centre);
        else
            line.moveTo(centre);
        open = true;
    }
    finish();
    auto soft = theme().velocity;
    soft.setAlpha(56);
    p.setPen(Qt::NoPen);
    p.setBrush(soft);
    p.drawPath(band);
    p.setPen(QPen(theme().velocity, 2, Qt::SolidLine, Qt::RoundCap, joinFor(bars.size())));
    p.setBrush(Qt::NoBrush);
    p.drawPath(line);
}

void Chart::paintMatches(QPainter &p, const QRectF &area) {
    const auto &t = theme();
    const double wide = plot.width() / double(bars.size()), space = wide > 6 ? 2 : wide > 3 ? 1 : 0;
    auto quiet = t.muted;
    quiet.setAlpha(202);
    p.setPen(Qt::NoPen);
    for (std::size_t i = 0; i < bars.size(); ++i) {
        const auto &b = bars[i];
        if (!b.played || !b.strikes)
            continue;
        const double share = std::lerp(before[i].fraction(), b.fraction(), grown(i, Row::Matches));
        const double tall = qMax(2., area.height() * share);
        p.setBrush(b.poor() ? t.flag : quiet);
        const QRectF block(x(double(i)) + space / 2, area.bottom() - tall, wide - space, tall);
        if (wide > 8)
            p.drawRoundedRect(block, 2, 2);
        else // too small for a round corner, and there may be hundreds
            p.fillRect(block, b.poor() ? t.flag : quiet);
    }
}

void Chart::paintNumbers(QPainter &p, const QRectF &area) {
    int step = 1;
    for (int next : {2, 5, 10, 20, 50, 100, 200})
        if (plot.width() / double(bars.size()) * step < 38)
            step = next;
    p.setPen(theme().muted);
    for (std::size_t i = 0; i < bars.size(); ++i) {
        const int number = bars[i].number;
        const bool clear = plot.width() / double(bars.size()) * double(i) >= 38;
        if (i == 0 || (number % step == 0 && clear))
            p.drawText(QRectF(x(double(i) + .5) - 24, area.bottom() + 5, 48, 16), Qt::AlignCenter,
                       QString::number(number));
    }
}

void Chart::paintPointer(QPainter &p, const QRectF &top, const QRectF &middle, const QRectF &bottom) {
    const QRectF area(top.topLeft(), bottom.bottomRight());
    const auto &t = theme();
    const auto &b = bars[std::size_t(pointed)];
    const double at = x(glide.now());
    p.setOpacity(near.now() * fade.now());
    p.setPen(QPen(t.muted, 1));
    p.drawLine(QPointF(at, area.top()), QPointF(at, area.bottom()));

    const auto lines = describe(b);
    auto font = this->font();
    font.setPixelSize(12);
    double wide = 0;
    for (const auto &line : lines)
        wide = qMax(wide, QFontMetricsF(font).horizontalAdvance(line));
    const double line = 20;
    QRectF box(at + 12, area.top() + 4, wide + 26, line * double(lines.size()) + 14);
    if (box.right() > width() - 4)
        box.moveRight(at - 12);
    // Where the line meets the curves
    const auto dot = [&](const QRectF &panel, double value, const Scale &scale, const QColor &color) {
        p.setPen(QPen(t.base, 2));
        p.setBrush(color);
        p.drawEllipse(QPointF(at, level(panel, value, scale.low, scale.high)), 5, 5);
    };
    const double along = glide.now() - .5;
    const auto left = std::size_t(qBound(0, int(std::floor(along)), int(bars.size()) - 1)),
               right = std::min(left + 1, bars.size() - 1);
    if (b.played && bars[left].played && bars[right].played && unfold.now() >= 1) {
        const auto between = [&](double Column::*value) {
            return std::lerp(bars[left].*value, bars[right].*value, along - std::floor(along));
        };
        dot(top, between(&Column::bpm), tempo, t.tempo);
        if (bars[left].matched && bars[right].matched)
            dot(middle, between(&Column::velocity), velocity, t.velocity);
    }
    p.setPen(QPen(t.line, 1));
    p.setBrush(t.surface);
    p.drawRoundedRect(box, 6, 6);
    for (int i = 0; i < lines.size(); ++i) {
        font.setBold(i == 0);
        p.setFont(font);
        p.setPen(i == 0 ? t.ink : t.second);
        p.drawText(QRectF(box.left() + 12, box.top() + 7 + line * i, wide + 12, line),
                   Qt::AlignLeft | Qt::AlignVCenter, lines[i]);
    }
}
