#include "chart.h"
#include "theme.h"
#include "widgets.h"
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <cmath>

bool Column::poor() const { return played && strikes >= 4 && fraction() < .6; }

Chart::Chart(QWidget *parent)
    : QWidget(parent), unfold(this, 1, [this] { update(); }), fade(this, 1, [this] { update(); }) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAccessibleName("演奏のテンポとベロシティ");
}

void Chart::setBars(std::vector<Column> next, int tempoMarks) {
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
    } else { // a new song: from a flat line, the way the score was typed in
        before = next;
        for (auto &b : before) {
            b.bpm = b.slow = b.fast = bpm / count;
            b.velocity = b.soft = b.loud = loudness / qMax(1., heard);
            b.matched = 0;
        }
    }
    bars = std::move(next);
    tempo = scaleFor(low, high);
    velocity = {0, 127, 40};
    message.clear();
    problem = false;
    point(-1);
    setAccessibleName(marks ? QString("テンポ記号%1個、ベロシティと照合結果").arg(marks)
                            : "テンポの試算(保存しません)、ベロシティと照合結果");
    setAccessibleDescription("左右の矢印キーで小節を選べます。");
    fade.go(1, 200, Ease::Enter);
    unfold.set(0);
    unfold.go(1, same ? 700 : 1400, Ease::Clock);
}

void Chart::clear(const QString &text, bool bad) {
    bars.clear();
    before.clear();
    message = text;
    problem = bad;
    pointed = -1;
    setAccessibleName("照合結果");
    setAccessibleDescription(text);
    fade.go(1, 200, Ease::Enter);
}

void Chart::setBusy(bool on) {
    if (!bars.empty())
        fade.go(on ? .45 : 1, 200, on ? Ease::Leave : Ease::Enter);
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
    static const auto curve = easing(Ease::Unfold);
    const double late = bars.size() > 1 ? double(bar) / double(bars.size() - 1) : 0;
    // Each row follows the preceding one by 60 ms on a new song, 30 ms on
    // a settings change. The last bar still settles within the same duration.
    const double delay = (460 * late + 60 * static_cast<int>(row)) / 1400;
    return curve.valueForProgress(std::clamp((unfold.now() - delay) * 1400 / 820, 0., 1.));
}

double Chart::x(double bar) const { return plot.left() + plot.width() * bar / double(bars.size()); }

void Chart::point(int bar) {
    if (bars.empty())
        bar = -1;
    if (bar == pointed)
        return;
    pointed = bar;
    if (!bars.empty())
        setAccessibleDescription(bar >= 0 ? describe(bars[size_t(bar)]).join("、") : "左右の矢印キーで小節を選べます。");
    update();
}

void Chart::mouseMoveEvent(QMouseEvent *event) {
    const auto at = event->position();
    const bool inside = !bars.empty() && at.x() >= plot.left() && at.x() < plot.right();
    point(inside ? qBound(0, int((at.x() - plot.left()) / plot.width() * double(bars.size())), int(bars.size()) - 1)
                 : -1);
}

void Chart::leaveEvent(QEvent *) { point(-1); }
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
    QStringList lines{QString("%1小節").arg(b.number)};
    if (!b.played)
        return lines << "演奏に含まれていません";
    lines << QString("テンポ %1 (%2～%3 BPM)").arg(qRound(b.bpm)).arg(qRound(b.slow)).arg(qRound(b.fast));
    if (b.matched)
        lines << QString("ベロシティ %1 (%2～%3)").arg(qRound(b.velocity)).arg(qRound(b.soft)).arg(qRound(b.loud));
    if (b.strikes)
        lines << QString("照合 %1/%2音").arg(b.matched).arg(b.strikes);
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
    paintPanel(p, top, marks ? QString("テンポ (BPM)　折れ線は平均、縦線は小節内の幅　　テンポ記号 %1個").arg(marks)
                             : "テンポの試算 (BPM)　楽譜のテンポをそのまま使います", tempo);
    paintTempo(p, top);
    paintPanel(p, middle, "ベロシティ (線は平均、帯は幅)", velocity);
    paintVelocity(p, middle);
    paintPanel(p, bottom, "照合できた音の割合", {});
    paintMatches(p, bottom);
    paintNumbers(p, bottom);
    if (pointed >= 0)
        paintPointer(p, QRectF(QPointF(plot.left(), top.top()), bottom.bottomRight()));
}

// Before there is a performance, the music is a flat line.
void Chart::paintMessage(QPainter &p) {
    const auto &t = theme();
    const double y = height() / 2.;
    auto font = this->font();
    font.setPixelSize(14);
    p.setFont(font);
    const QRectF box(24, y + 14, width() - 48, height() / 2. - 14);
    if (problem) {
        drawShape(p, QRectF(width() / 2. - 14, y - 32, 28, 28), Shape::Alarm, t.alarm);
    } else {
        p.setPen(QPen(t.line, 2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(24, y), QPointF(width() - 24, y));
    }
    p.setPen(problem ? t.ink : t.second);
    p.drawText(box, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, message);
}

static double level(const QRectF &area, double value, double low, double high) {
    return area.bottom() - area.height() * (value - low) / (high - low);
}

void Chart::paintPanel(QPainter &p, const QRectF &area, const QString &title, const Scale &scale) {
    const auto &t = theme();
    auto font = this->font();
    font.setPixelSize(12);
    p.setFont(font);
    p.setPen(t.second);
    p.drawText(QRectF(area.left(), area.top() - 22, area.width(), 18), Qt::AlignLeft | Qt::AlignVCenter, title);
    font.setPixelSize(11);
    p.setFont(font);
    if (scale.high <= 1 || area.height() <= 0) // the strip at the bottom needs no numbers
        return;
    double step = scale.step; // fewer lines when the window is small
    while (area.height() * step / (scale.high - scale.low) < 18)
        step *= 2;
    for (double v = std::ceil(scale.low / step) * step; v <= scale.high; v += step) {
        const double y = std::round(level(area, v, scale.low, scale.high)) + .5;
        auto faint = t.line;
        faint.setAlphaF(faint.alphaF() * .6f);
        p.setPen(QPen(faint, 1));
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        p.setPen(t.muted);
        p.drawText(QRectF(0, y - 9, area.left() - 8, 18), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(qRound(v)));
    }
}

void Chart::paintTempo(QPainter &p, const QRectF &area) {
    QPainterPath path;
    bool open = false;
    p.setClipRect(area.adjusted(-2, -4, 2, 4));
    auto range = theme().data;
    range.setAlpha(204);
    p.setPen(QPen(range, 1.5, Qt::SolidLine, Qt::RoundCap));
    for (std::size_t i = 0; i < bars.size(); ++i) {
        if (!bars[i].played) {
            open = false;
            continue;
        }
        const double share = grown(i, Row::Tempo);
        const auto y = [&](double Column::*value) {
            return level(area, std::lerp(before[i].*value, bars[i].*value, share), tempo.low, tempo.high);
        };
        const QPointF at(x(double(i) + .5), y(&Column::bpm));
        p.drawLine(QPointF(at.x(), y(&Column::slow)), QPointF(at.x(), y(&Column::fast)));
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
    p.setPen(QPen(theme().data, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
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
            return level(area, std::lerp(before[i].*value, bars[i].*value, share), velocity.low, velocity.high);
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
    auto soft = theme().data;
    soft.setAlpha(56);
    p.setPen(Qt::NoPen);
    p.setBrush(soft);
    p.drawPath(band);
    p.setPen(QPen(theme().data, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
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
        const double round = qMin(2., (wide - space) / 2);
        p.drawRoundedRect(QRectF(x(double(i)) + space / 2, area.bottom() - tall, wide - space, tall), round, round);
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

void Chart::paintPointer(QPainter &p, const QRectF &area) {
    const auto &t = theme();
    const auto &b = bars[std::size_t(pointed)];
    const double at = x(pointed + .5);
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
