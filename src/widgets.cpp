#include "widgets.h"
#include "theme.h"
#include <QAccessible>
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionButton>
#include <QStylePainter>
#include <QTextDocument>
#include <cmath>
#include <numbers>

void drawShape(QPainter &p, const QRectF &where, Shape shape, const QColor &color) {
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
    case Shape::Sun:
        p.drawEllipse(QPointF(12, 12), 4, 4);
        for (int i = 0; i < 8; ++i) {
            const double a = i * std::numbers::pi / 4;
            line({{12 + 7 * std::cos(a), 12 + 7 * std::sin(a)}, {12 + 9 * std::cos(a), 12 + 9 * std::sin(a)}});
        }
        break;
    case Shape::Moon: {
        QPainterPath disc, bite;
        disc.addEllipse(QPointF(11.5, 12.5), 8, 8);
        bite.addEllipse(QPointF(15.5, 8.5), 7, 7);
        p.drawPath(disc.subtracted(bite));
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
    }
    p.restore();
}

IconButton::IconButton(Shape s, const QString &tip) {
    setObjectName("icon");
    setFixedSize(38, 38);
    setShape(s, tip);
}

void IconButton::setShape(Shape s, const QString &tip) {
    shape = s;
    setToolTip(tip);
    setAccessibleName(tip);
    update();
}

void IconButton::paintEvent(QPaintEvent *event) {
    QPushButton::paintEvent(event);
    QPainter p(this);
    drawShape(p, QRectF(8, 8, 22, 22), shape, theme().ink);
}

void Choice::paintEvent(QPaintEvent *event) {
    QComboBox::paintEvent(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(isEnabled() ? theme().ink : theme().muted, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF middle(width() - 14, height() / 2.);
    p.drawPolyline(QPolygonF({middle + QPointF(-4, -2), middle + QPointF(0, 2), middle + QPointF(4, -2)}));
}

Check::Check(const QString &text, bool checked) : QCheckBox(text), tick(this, checked ? 1 : 0, [this] { update(); }) {
    setChecked(checked);
    setCursor(Qt::PointingHandCursor);
    connect(this, &QCheckBox::toggled, this,
            [this](bool on) { tick.go(on, on ? 220 : 120, on ? Ease::Enter : Ease::Leave); });
}

QSize Check::sizeHint() const { return {fontMetrics().horizontalAdvance(text()) + 30, 32}; }

void Check::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto &t = theme();
    const QRectF box(1.5, height() / 2. - 9, 18, 18);
    const bool on = isEnabled();
    p.setPen(QPen(hasFocus() ? t.ink : underMouse() ? t.muted : t.line, 1));
    p.setBrush(isChecked() ? t.chosen : t.fill);
    p.drawRoundedRect(box, 5, 5);
    if (tick.now() > 0) {
        QPainterPath path(box.topLeft() + QPointF(4.4, 9.4));
        path.lineTo(box.topLeft() + QPointF(7.7, 12.6));
        path.lineTo(box.topLeft() + QPointF(13.6, 5.8));
        QPen pen(on ? t.ink : t.muted, 2, Qt::CustomDashLine, Qt::RoundCap, Qt::RoundJoin);
        const double length = path.length() / 2; // dashes count in widths of the pen
        pen.setDashPattern({qMax(.01, length * tick.now()), length + 9});
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }
    p.setPen(on ? t.ink : t.muted);
    p.drawText(rect().adjusted(28, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, text());
}

FileCard::FileCard(Shape s, const QString &name, const QString &words)
    : shape(s), title(name), invitation(words), wanted(this, 0, [this] { update(); }),
      taken(this, 1, [this] { update(); }), progress(this, 0, [this] { update(); }) {
    setCursor(Qt::PointingHandCursor);
    setMinimumHeight(96);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    describe();
}

void FileCard::describe() {
    setAccessibleName(file.isEmpty() ? title + "を選ぶ" : (working ? title : title + "を選び直す") + "　" + file);
    setAccessibleDescription(file.isEmpty() ? invitation : detail);
    // The title of a video is anybody's text and must not be taken for markup.
    setToolTip(Qt::mightBeRichText(file) ? "<p>" + file.toHtmlEscaped() + "</p>" : file);
    update();
}

void FileCard::invite() {
    file.clear();
    detail.clear();
    problem = false;
    setWorking(false);
    describe();
}

// While a file is being made there is nothing to choose.
void FileCard::setWorking(bool on) {
    if (working == on)
        return;
    working = on;
    progress.set(0);
    setCursor(on ? Qt::ArrowCursor : Qt::PointingHandCursor);
    setFocusPolicy(on ? Qt::NoFocus : Qt::StrongFocus);
}

void FileCard::work(const QString &name, const QString &about, double part) {
    setWorking(true);
    file = name;
    detail = about;
    problem = false;
    if (part < progress.now())
        progress.set(part);
    else
        progress.go(part, 500, Ease::Enter);
    describe();
}

QPushButton *FileCard::addButton(const QString &text) {
    corner = new QPushButton(text, this);
    corner->setCursor(Qt::PointingHandCursor);
    return corner;
}

void FileCard::resizeEvent(QResizeEvent *event) {
    QPushButton::resizeEvent(event);
    if (corner) {
        const QSize size(corner->sizeHint().width(), 26);
        corner->setGeometry(QRect(QPoint(width() - 9 - size.width(), 9), size));
    }
}

void FileCard::show(const QString &name, const QString &about) {
    const bool fresh = file != name || problem;
    file = name;
    detail = about;
    problem = false;
    setWorking(false);
    if (fresh) {
        taken.set(0);
        taken.go(1, 600, Ease::Pop);
    }
    describe();
}

void FileCard::showProblem() {
    detail = "読み込めませんでした。";
    problem = true;
    describe();
}

void FileCard::setWanted(bool on) { wanted.go(on, on ? 260 : 180, on ? Ease::Enter : Ease::Leave); }

void FileCard::focusInEvent(QFocusEvent *event) {
    if (event->reason() != Qt::ActiveWindowFocusReason) // coming back to the window changes nothing
        keyboard = event->reason() != Qt::MouseFocusReason;
    QPushButton::focusInEvent(event);
}

void FileCard::focusOutEvent(QFocusEvent *event) {
    if (event->reason() != Qt::ActiveWindowFocusReason)
        keyboard = false;
    QPushButton::focusOutEvent(event);
}

void FileCard::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto &t = theme();
    const bool empty = file.isEmpty();
    const QRectF frame = QRectF(rect()).adjusted(1, 1, -1, -1);

    QColor lit = t.chosen;
    lit.setAlphaF(static_cast<float>(wanted.now()));
    p.setPen(Qt::NoPen);
    p.setBrush((underMouse() || isDown()) && !working ? t.hover : t.fill);
    p.drawRoundedRect(frame, 10, 10);
    p.setBrush(lit);
    p.drawRoundedRect(frame, 10, 10);
    QPen edge(problem ? t.alarm : keyboard || wanted.now() > .5 ? t.ink : empty ? t.muted : t.line, 1.2);
    if (empty && !keyboard)
        edge.setDashPattern({4, 4});
    p.setPen(edge);
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(frame, 10, 10);

    // The icon rises a little when a file comes near and pops when it is taken.
    const double size = 30 * (empty ? 1 : taken.now());
    const QPointF middle(38, height() / 2. - 4 * wanted.now());
    drawShape(p, QRectF(middle.x() - size / 2, middle.y() - size / 2, size, size),
              problem ? Shape::Alarm : shape, problem ? t.alarm : empty ? t.muted : t.ink);

    const QRectF text = frame.adjusted(72, 14, -16, -14);
    auto font = this->font();
    const auto write = [&](double y, int pixels, bool bold, const QColor &color, const QString &words) {
        font.setPixelSize(pixels);
        font.setBold(bold);
        p.setFont(font);
        p.setPen(color);
        p.drawText(QRectF(text.x(), text.y() + y, text.width(), pixels + 9), Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetrics(font).elidedText(words, Qt::ElideMiddle, static_cast<int>(text.width())));
    };
    write(-3, 13, true, t.sign, empty ? title + "を選ぶ…" : title);
    if (empty) {
        write(20, 14, false, t.ink, "クリックまたはドロップ");
        write(44, 12, false, t.second, invitation);
    } else {
        p.setPen(isEnabled() ? t.second : t.muted);
        if (!working)
            p.drawText(text.adjusted(0, -3, corner ? -corner->width() : 0, 0), Qt::AlignRight | Qt::AlignTop, "選び直す…");
        write(21, 15, true, t.ink, file);
        write(45, 12, false, problem ? t.alarm : t.second, detail);
    }
    if (working) {
        const QRectF track(text.x(), frame.bottom() - 9, text.width(), 3);
        p.setPen(Qt::NoPen);
        p.setBrush(t.line);
        p.drawRoundedRect(track, 1.5, 1.5);
        p.setBrush(t.data);
        p.drawRoundedRect(QRectF(track.topLeft(), QSizeF(track.width() * progress.now(), 3)), 1.5, 1.5);
    }
}

// Lets a screen reader tell what has changed.
void announce(QWidget *widget) {
    QAccessibleEvent event(widget, QAccessible::Alert);
    QAccessible::updateAccessibility(&event);
}

Curtain::Curtain(QWidget *window, QPoint point)
    : QWidget(window), before(window->grab()), from(point), hole(this, 0, [this] { update(); }) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setGeometry(window->rect());
    QWidget::show();
    raise();
}

void Curtain::open() {
    hole.go(1, 700, Ease::Reveal, [this] { deleteLater(); });
}

void Curtain::paintEvent(QPaintEvent *) {
    const double far = std::hypot(qMax(from.x(), width() - from.x()), qMax(from.y(), height() - from.y()));
    QPainterPath rest;
    rest.setFillRule(Qt::OddEvenFill);
    rest.addRect(rect());
    rest.addEllipse(QPointF(from), far * hole.now(), far * hole.now());
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setClipPath(rest);
    p.drawPixmap(0, 0, before);
}
