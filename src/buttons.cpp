#include "buttons.h"
#include "theme.h"
#include <QBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <cmath>
#include <numbers>

namespace {
double farthest(const QRectF &area, QPointF from) {
    return std::hypot(qMax(from.x() - area.left(), area.right() - from.x()),
                      qMax(from.y() - area.top(), area.bottom() - from.y()));
}

// 0 is the sun, 1 the moon: the rays draw in, the disc grows, and the dark moves into it.
void drawSky(QPainter &p, const QRectF &where, double night, const QColor &color) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(where.topLeft());
    p.scale(where.width() / 24, where.height() / 24);
    p.setPen(QPen(color, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    const double size = std::lerp(4., 8., night), away = 1 - night;
    QPainterPath disc, bite;
    disc.addEllipse(QPointF(12 - .5 * night, 12 + .5 * night), size, size);
    bite.addEllipse(QPointF(15.5 + 12 * away, 8.5 - 12 * away), 7, 7);
    p.drawPath(disc.subtracted(bite));
    for (int i = 0; i < 8; ++i) {
        const double ray = std::clamp(1 - night * 2.4 + i * .05, 0., 1.);
        if (ray <= 0)
            continue;
        const double turn = (i + night) * std::numbers::pi / 4;
        const QPointF way(std::cos(turn), std::sin(turn));
        p.drawLine(QPointF(12, 12) + 7 * way, QPointF(12, 12) + (7 + 2 * ray) * way);
    }
    p.restore();
}
} // namespace

Button::Button(const QString &text)
    : QPushButton(text), spread(this, 0, [this] { update(); }), glow(this, 0, [this] { update(); }),
      ring(this, 1, [this] { update(); }), gleam(this, 1, [this] { update(); }) {}

void Button::shine() {
    gleam.set(0);
    gleam.go(1, 900, Ease::Glide);
}

void Button::enterEvent(QEnterEvent *event) {
    entered = event->position();
    spread.set(0);
    spread.go(1, 460, Ease::Enter);
    glow.set(1);
    QPushButton::enterEvent(event);
}

void Button::leaveEvent(QEvent *event) {
    glow.go(0, 200, Ease::Leave);
    QPushButton::leaveEvent(event);
}

void Button::mousePressEvent(QMouseEvent *event) {
    touched = event->position();
    ring.set(0);
    ring.go(1, 560, Ease::Enter);
    QPushButton::mousePressEvent(event);
}

void Button::paintEvent(QPaintEvent *event) {
    QPushButton::paintEvent(event);
    const bool lit = isEnabled() && glow.now() > 0;
    if (!lit && !isDown() && ring.now() >= 1 && gleam.now() >= 1)
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    const QRectF area = QRectF(rect()).adjusted(1, 1, -1, -1);
    QPainterPath shape;
    shape.addRoundedRect(area, 5, 5);
    p.setClipPath(shape);
    const auto &t = theme();
    const auto circle = [&](QPointF from, double part, const QColor &color) {
        p.setBrush(color);
        const double size = farthest(area, from) * part;
        p.drawEllipse(from, size, size);
    };
    if (lit)
        circle(entered, spread.now(), faded(t.fill, glow.now()));
    if (isDown())
        p.fillRect(area, t.fill);
    if (ring.now() < 1)
        circle(touched, ring.now(), faded(t.hover, 1.6 * (1 - ring.now())));
    if (gleam.now() < 1) { // a slanted band of light crosses it
        const double wide = area.height() * 1.6, at = std::lerp(-wide, area.width() + wide, gleam.now());
        QLinearGradient light(at - wide / 2, 0, at + wide / 2, area.height() * .4);
        light.setColorAt(0, QColor(255, 255, 255, 0));
        light.setColorAt(.5, QColor(255, 255, 255, 130));
        light.setColorAt(1, QColor(255, 255, 255, 0));
        p.fillRect(area, light);
    }
}

void drawTick(QPainter &p, const QPolygonF &points, double part, const QColor &color) {
    if (part <= 0)
        return;
    QPainterPath path;
    path.addPolygon(points);
    QPen pen(color, 2, Qt::CustomDashLine, Qt::RoundCap, Qt::RoundJoin);
    const double length = path.length() / 2; // dashes count in widths of the pen
    pen.setDashPattern({qMax(.01, length * part), length + 9});
    p.strokePath(path, pen);
}

void drawShape(QPainter &p, const QRectF &where, Shape shape, const QColor &color) {
    if (shape == Shape::Sun || shape == Shape::Moon)
        return drawSky(p, where, shape == Shape::Moon, color);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(where.topLeft());
    p.scale(where.width() / 24, where.height() / 24);
    p.setPen(QPen(color, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    const auto line = [&](std::initializer_list<QPointF> points) {
        p.drawPolyline(QPolygonF(QList<QPointF>(points)));
    };
    switch (shape) {
    case Shape::Score:
        line({{9, 17}, {9, 5.5}, {19, 3.5}, {19, 15}});
        line({{9, 9.3}, {19, 7.3}});
        p.setBrush(color);
        p.drawEllipse(QPointF(6.6, 17.4), 2.4, 1.8);
        p.drawEllipse(QPointF(16.6, 15.4), 2.4, 1.8);
        break;
    case Shape::Performance: { // the bars of a sequencer, short and long
        p.setBrush(color);
        p.setPen(Qt::NoPen);
        const double bars[][3] = {{3, 5, 7}, {8, 9, 9}, {5, 13, 5}, {13, 13, 8}, {10, 17, 6}, {15, 5, 6}};
        for (const auto &b : bars)
            p.drawRoundedRect(QRectF(b[0], b[1], b[2], 2.4), 1.2, 1.2);
        break;
    }
    case Shape::Info:
        p.drawEllipse(QPointF(12, 12), 8.5, 8.5);
        line({{12, 11.2}, {12, 16}});
        line({{12, 7.8}, {12, 7.9}});
        break;
    case Shape::Alarm:
        p.drawPolygon(QPolygonF({{12, 4}, {21, 19.5}, {3, 19.5}}));
        line({{12, 10}, {12, 14}});
        line({{12, 16.6}, {12, 16.7}});
        break;
    default: break;
    }
    p.restore();
}

IconButton::IconButton(Shape s, const QString &tip) : shape(s), night(this, s == Shape::Moon, [this] { update(); }) {
    setObjectName("icon");
    setFixedSize(38, 38);
    setShape(s, tip);
}

void IconButton::setShape(Shape s, const QString &tip) {
    if (s != shape)
        night.go(s == Shape::Moon, 700, Ease::Glide);
    shape = s;
    setToolTip(tip);
    setAccessibleName(tip);
    update();
}

void IconButton::paintEvent(QPaintEvent *event) {
    Button::paintEvent(event);
    QPainter p(this);
    const QRectF where(8, 8, 22, 22);
    if (shape == Shape::Sun || shape == Shape::Moon)
        drawSky(p, where, night.now(), theme().ink);
    else
        drawShape(p, where, shape, theme().ink);
}

Choice::Choice() : open(this, 0, [this] { update(); }) {}

void Choice::showPopup() {
    open.go(1, 260, Ease::Enter);
    QComboBox::showPopup();
}

void Choice::hidePopup() {
    open.go(0, 200, Ease::Enter);
    QComboBox::hidePopup();
}

void Choice::paintEvent(QPaintEvent *event) {
    QComboBox::paintEvent(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(isEnabled() ? theme().ink : theme().muted, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF middle(width() - 14, height() / 2.);
    const double tip = std::lerp(2., -2., open.now());
    p.drawPolyline(QPolygonF({middle + QPointF(-4, -tip), middle + QPointF(0, tip), middle + QPointF(4, -tip)}));
}

Check::Check(const QString &text, bool checked)
    : QCheckBox(text), tick(this, checked ? 1 : 0, [this] { update(); }) {
    setChecked(checked);
    setCursor(Qt::PointingHandCursor);
    connect(this, &QCheckBox::toggled, this,
            [this](bool on) { tick.go(on, !isVisible() ? 0 : on ? 380 : 140, on ? Ease::Clock : Ease::Leave); });
}

QSize Check::sizeHint() const { return {fontMetrics().horizontalAdvance(text()) + 30, 32}; }

void Check::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto &t = theme();
    const QRectF box(1.5, height() / 2. - 9, 18, 18);
    const bool on = isEnabled();
    p.setPen(QPen(underMouse() ? t.muted : t.line, 1));
    p.setBrush(t.fill);
    p.drawRoundedRect(box, 5, 5);
    if (tick.now() > 0) { // the colour grows out of the middle, and then the tick is drawn
        const double grown = isChecked() ? stage(tick.now(), 0, .8, Ease::Pop) : tick.now();
        const double drawn = isChecked() ? stage(tick.now(), .3, .7, Ease::Enter) : tick.now();
        const double half = 9 * grown;
        p.setBrush(t.chosen);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(box.center() - QPointF(half, half), QSizeF(2 * half, 2 * half)), 5, 5);
        const auto corner = box.topLeft();
        drawTick(p, {corner + QPointF(4.4, 9.4), corner + QPointF(7.7, 12.6), corner + QPointF(13.6, 5.8)}, drawn,
                 on ? t.ink : t.muted);
    }
    if (hasFocus()) { // outside of the box, where the colour of the tick does not hide it
        p.setPen(QPen(t.ink, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(box.adjusted(-1, -1, 1, 1), 6, 6);
    }
    p.setPen(on ? t.ink : t.muted);
    p.drawText(rect().adjusted(28, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, text());
}

Segments::Segments() : left(this, 0, [this] { update(); }), right(this, 0, [this] { update(); }) {
    auto row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
}

void Segments::add(QAbstractButton *button) {
    all << button;
    layout()->addWidget(button);
    connect(button, &QAbstractButton::toggled, this, [this](bool on) {
        if (on)
            follow(isVisible());
    });
}

void Segments::follow(bool slowly) {
    for (auto button : all) {
        if (!button->isChecked())
            continue;
        const double from = button->x(), to = button->x() + button->width();
        const bool forward = from > left.now();
        left.go(from, !slowly ? 0 : forward ? 460 : 260, Ease::Enter);
        right.go(to, !slowly ? 0 : forward ? 260 : 460, Ease::Enter);
    }
}

void Segments::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    layout()->activate();
    follow(false);
}

void Segments::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::EnabledChange)
        update();
}

void Segments::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto &t = theme();
    const bool on = isEnabled();
    const QRectF frame = QRectF(rect()).adjusted(.5, .5, -.5, -.5);
    p.setPen(QPen(t.line, 1));
    p.setBrush(on ? t.fill : Qt::transparent);
    p.drawRoundedRect(frame, 6, 6);
    for (auto button : all)
        if (button != all.front())
            p.drawLine(QPointF(button->x() + .5, 8), QPointF(button->x() + .5, height() - 8));
    p.setPen(QPen(on ? t.tempo : t.line, 1));
    p.setBrush(on ? t.chosen : Qt::transparent);
    p.drawRoundedRect(QRectF(QPointF(left.now() + .5, .5), QPointF(right.now() - .5, height() - .5)), 6, 6);
}
