#include "widgets.h"
#include "language.h"
#include "theme.h"
#include <QAccessible>
#include <QDialog>
#include <QPainter>
#include <QPainterPath>
#include <QTextDocument>
#include <QTimer>
#include <cmath>
#include <numbers>

namespace {
const QString word = "NuanceChan.";
constexpr int partTime = 520; // for one part of a window to come in
} // namespace

Wordmark::Wordmark()
    : letters("Segoe UI", 18, QFont::Bold), rise(this, 2000, [this] { update(); }),
      wave(this, 2000, [this] { update(); }) {
    letters.setLetterSpacing(QFont::AbsoluteSpacing, -.8);
    setAccessibleName("NuanceChan");
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void Wordmark::arrive() { rise.run(1000); }

void Wordmark::enterEvent(QEnterEvent *) {
    if (wave.state() != Motion::Running)
        wave.run(900);
}

QSize Wordmark::sizeHint() const {
    const QFontMetricsF size(letters);
    return {qCeil(size.horizontalAdvance(word)) + 4, qCeil(size.height()) + 6};
}

void Wordmark::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setFont(letters);
    const QFontMetricsF size(letters);
    const double line = (height() - size.height()) / 2 + size.ascent();
    for (qsizetype i = 0; i < word.size(); ++i) {
        const bool dot = i + 1 == word.size();
        const double late = 34. * double(i);
        const double shown = dot ? stage(rise.now(), 420, 480, Ease::Pop) : stage(rise.now(), late, 420, Ease::Enter);
        const double hop = stage(wave.now(), late, 170, Ease::Enter) - stage(wave.now(), late + 130, 320, Ease::Pop);
        const double y = line + (dot ? -14 : 16) * (1 - shown) - 4 * hop;
        p.setOpacity(std::clamp(shown * 1.4, 0., 1.));
        p.setPen(dot ? theme().gold : theme().ink);
        p.drawText(QPointF(size.horizontalAdvance(word.left(i)), y), word.mid(i, 1));
    }
}

FileCard::FileCard(Shape s, const QString &name, const QString &words)
    : shape(s), title(name), invitation(words), hover(this, 0, [this] { update(); }),
      wanted(this, 0, [this] { update(); }), taken(this, 1000, [this] { update(); }),
      shake(this, 1000, [this] { update(); }), progress(this, 0, [this] { update(); }),
      beat(this, [this] {
          beat.setCalm(wanted.now() <= 0);
          if (wanted.now() > 0)
              return update();
          update(18, 24, 40, 48); // the icon
          update(64, height() - 18, width() - 72, 16);
      }) {
    setCursor(Qt::PointingHandCursor);
    setMinimumHeight(96);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    describe();
}

// "Score" becomes "score" when other words stand before it.
static QString inside(const QString &title) { return title.left(1).toLower() + title.mid(1); }

void FileCard::describe() {
    const auto choose = QString(say("%1を選ぶ", "Choose %1")).arg(inside(title)),
               change = QString(say("%1を選び直す", "Change %1")).arg(inside(title));
    setAccessibleName(file.isEmpty() ? choose : (working ? title : change) + say("　", ": ") + file);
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
    beat.run(on);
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
    corner = new Button(text);
    corner->setParent(this);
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
    if (fresh)
        taken.run(900);
    describe();
}

void FileCard::showProblem() {
    detail = say("読み込めませんでした。", "This file could not be read.");
    problem = true;
    shake.run(620);
    describe();
}

void FileCard::setWanted(bool on) {
    beat.run(on || working);
    wanted.go(on, on ? 260 : 180, on ? Ease::Enter : Ease::Leave);
}

void FileCard::enterEvent(QEnterEvent *event) {
    hover.go(1, 320, Ease::Enter);
    QPushButton::enterEvent(event);
}

void FileCard::leaveEvent(QEvent *event) {
    hover.go(0, 200, Ease::Leave);
    QPushButton::leaveEvent(event);
}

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

// It rises when a file comes near, pops when it is taken, shivers when it cannot be read,
// and the bars of the sequencer play while a performance is being made.
void FileCard::paintIcon(QPainter &p) {
    const auto &t = theme();
    const bool empty = file.isEmpty();
    const double near = working ? 0 : hover.now();
    const double size = 30 * (empty ? 1 : stage(taken.now(), 0, 600, Ease::Pop)) * (1 + .07 * near);
    p.save();
    p.translate(38 + 7 * swing(shake.now(), 150, 620), height() / 2. - 4 * wanted.now() - 1.5 * near);
    p.rotate(-7 * near);
    const QRectF where(-size / 2, -size / 2, size, size);
    const auto color = problem ? t.alarm : empty ? t.muted : t.ink;
    if (!working) {
        drawShape(p, where, problem ? Shape::Alarm : shape, color);
    } else {
        p.translate(where.topLeft());
        p.scale(size / 24, size / 24);
        p.setPen(Qt::NoPen);
        const double bars[][3] = {{3, 5, 7}, {15, 5, 6}, {8, 9, 9}, {5, 13, 5}, {13, 13, 8}, {10, 17, 6}};
        const double moved = beat.steps(.62) * 6;
        for (const auto &b : bars) { // each one leaves at the left and comes back at the right
            const double x = 30 - std::fmod(30 - b[0] + moved, 30) - 3;
            p.setBrush(faded(color, std::min(x + b[2], 24 - x) / 5));
            p.drawRoundedRect(QRectF(x, b[1], b[2], 2.4), 1.2, 1.2);
        }
    }
    p.restore();
}

void FileCard::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto &t = theme();
    const bool empty = file.isEmpty();
    const QRectF frame = QRectF(rect()).adjusted(1, 1, -1, -1);

    p.setPen(Qt::NoPen);
    p.setBrush(t.fill);
    p.drawRoundedRect(frame, 10, 10);
    if (!working && isEnabled() && hover.now() > 0) {
        p.setBrush(faded(isDown() ? t.hover : t.fill, hover.now()));
        p.drawRoundedRect(frame, 10, 10);
    }
    p.setBrush(faded(t.chosen, wanted.now()));
    p.drawRoundedRect(frame, 10, 10);
    if (!empty && taken.now() < 900) { // the file lands where the icon is, and that spreads
        const double far = stage(taken.now(), 40, 820, Ease::Enter), gone = stage(taken.now(), 180, 700, Ease::Leave);
        QPainterPath card;
        card.addRoundedRect(frame, 10, 10);
        p.save();
        p.setClipPath(card);
        p.setBrush(faded(t.chosen, 1 - gone));
        p.drawEllipse(QPointF(38, height() / 2.), width() * far, width() * far);
        p.restore();
    }
    const bool open = (empty || wanted.now() > 0) && !keyboard;
    QPen edge(problem ? t.alarm : keyboard || wanted.now() > .5 ? t.ink : empty || hover.now() > .5 ? t.muted : t.line,
              1.2);
    if (open) {
        edge.setDashPattern({4, 4});
        if (wanted.now() > 0)
            edge.setDashOffset(-8 * beat.steps(.5)); // the dashes march, step by step
    }
    p.setPen(edge);
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(frame, 10, 10);
    paintIcon(p);

    const QRectF text = frame.adjusted(72, 14, -16, -14);
    auto font = this->font();
    const auto write = [&](double y, int pixels, bool bold, const QColor &color, const QString &words, double shown = 1) {
        font.setPixelSize(pixels);
        font.setBold(bold);
        p.setFont(font);
        p.setPen(color);
        p.setOpacity(shown);
        p.drawText(QRectF(text.x() - 14 * (1 - shown), text.y() + y, text.width(), pixels + 9),
                   Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetrics(font).elidedText(words, Qt::ElideMiddle, static_cast<int>(text.width())));
        p.setOpacity(1);
    };
    write(-3, 13, true, t.sign, empty ? QString(say("%1を選ぶ…", "Choose %1…")).arg(inside(title)) : title);
    if (empty) {
        write(20, 14, false, t.ink, say("クリックまたはドロップ", "Click here or drop a file"));
        write(44, 12, false, t.second, invitation);
    } else {
        p.setPen(isEnabled() ? t.second : t.muted);
        if (!working)
            p.drawText(text.adjusted(0, -3, corner ? -corner->width() : 0, 0), Qt::AlignRight | Qt::AlignTop,
                       say("選び直す…", "Change…"));
        write(21, 15, true, t.ink, file, stage(taken.now(), 60, 420, Ease::Enter));
        write(45, 12, false, problem ? t.alarm : t.second, detail, stage(taken.now(), 140, 420, Ease::Enter));
    }
    if (working) {
        const QRectF track(text.x(), frame.bottom() - 9, text.width(), 3);
        p.setPen(Qt::NoPen);
        p.setBrush(t.line);
        p.drawRoundedRect(track, 1.5, 1.5);
        QLinearGradient colors(track.topLeft(), track.topRight());
        colors.setColorAt(0, t.tempo);
        colors.setColorAt(1, t.velocity);
        p.setBrush(colors);
        const double end = track.width() * progress.now();
        p.drawRoundedRect(QRectF(track.topLeft(), QSizeF(end, 3)), 1.5, 1.5);
        const double breath = 2.6 + .9 * std::sin(beat.seconds() * 3.2);
        p.drawEllipse(QPointF(track.left() + end, track.center().y()), breath, breath);
    }
}

Seal::Seal() : drawn(this, 900, [this] { update(); }) { setFixedSize(36, 36); }

void Seal::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto &t = theme();
    const double ms = drawn.now(), round = stage(ms, 0, 420, Ease::Pop);
    const QPointF middle(18, 18);
    p.setPen(Qt::NoPen);
    p.setBrush(t.chosen);
    p.drawEllipse(middle, 10 * round, 10 * round);
    drawTick(p, {{13.4, 18.4}, {16.8, 21.6}, {23, 14.6}}, stage(ms, 200, 360, Ease::Enter), t.ink);
    for (int i = 0; i < 8; ++i) { // short strokes fly out and are gone, long and short in turns
        const double wait = 240 + 14 * i;
        const double tip = stage(ms, wait, 420, Ease::Enter), tail = stage(ms, wait + 90, 420, Ease::Enter);
        if (tip <= tail)
            continue;
        const double turn = (i + .5) * std::numbers::pi / 4, far = i % 2 ? 4.5 : 7;
        const QPointF way(std::cos(turn), std::sin(turn));
        p.setPen(QPen(i % 2 ? t.velocity : t.tempo, 2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(middle + way * (10.5 + far * tail), middle + way * (10.5 + far * tip));
    }
}

// Lets a screen reader tell what has changed.
void announce(QWidget *widget) {
    QAccessibleEvent event(widget, QAccessible::Alert);
    QAccessible::updateAccessibility(&event);
}

namespace {
// Waits for the window to be shown.
class Doorkeeper : public QObject {
  public:
    Doorkeeper(QWidget *window, std::function<void()> welcome) : QObject(window), then(std::move(welcome)) {
        window->installEventFilter(this);
    }

  protected:
    bool eventFilter(QObject *window, QEvent *event) override {
        if (event->type() == QEvent::Show && !event->spontaneous()) { // laid out, but not yet on the screen
            window->removeEventFilter(this);
            deleteLater();
            then();
        }
        return false;
    }

  private:
    std::function<void()> then;
};
} // namespace

void Entrance::prepare(QWidget *window, QList<QWidget *> parts, QList<QWidget *> live) {
    if (!animated())
        return;
    new Doorkeeper(window, [window, parts, live]() mutable {
        if (parts.isEmpty()) {
            for (auto child : window->findChildren<QWidget *>(Qt::FindDirectChildrenOnly))
                if (!child->isHidden() && !child->isWindow())
                    parts << child;
            std::ranges::stable_sort(parts, {}, [](QWidget *part) { return part->y(); });
        }
        new Entrance(window, parts, live);
    });
}

void Entrance::finish(QWidget *window) {
    for (auto child : window->findChildren<QWidget *>("entrance", Qt::FindDirectChildrenOnly))
        delete child;
}

Entrance::Entrance(QWidget *window, const QList<QWidget *> &all, const QList<QWidget *> &live)
    : QWidget(window), clock(this, 0, [this] { update(); }) {
    setObjectName("entrance");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setGeometry(window->rect());
    const auto place = [window](QWidget *part) { return QRect(part->mapTo(window, QPoint()), part->size()); };
    QRegion open;
    for (auto part : live)
        open += place(part);
    if (!open.isEmpty())
        setMask(QRegion(rect()) - open);
    const bool small = dynamic_cast<QDialog *>(window);
    double delay = 0;
    for (auto part : all) {
        QPixmap picture(part->size() * devicePixelRatioF());
        picture.setDevicePixelRatio(devicePixelRatioF());
        picture.fill(Qt::transparent);
        part->render(&picture, {}, {}, DrawChildren);
        QPainter cut(&picture);
        cut.setCompositionMode(QPainter::CompositionMode_Clear);
        for (auto other : live)
            cut.fillRect(place(other).translated(-place(part).topLeft()), Qt::black);
        cut.end();
        parts << Part{picture, place(part).topLeft(), QPoint(0, small ? 10 : 26), delay};
        delay += small ? 14 : 60;
    }
    window->installEventFilter(this);
    QWidget::show();
    raise();
    clock.run(static_cast<int>(delay) + partTime, [this] { deleteLater(); });
}

// Whoever changes the size, or does not want to wait, sees the window as it is.
bool Entrance::eventFilter(QObject *, QEvent *event) {
    if (event->type() == QEvent::Resize || event->type() == QEvent::KeyPress) {
        hide();
        deleteLater();
    }
    return false;
}

void Entrance::paintEvent(QPaintEvent *) {
    QPainter p(this);
    if (dynamic_cast<QDialog *>(parentWidget()))
        p.fillRect(rect(), theme().base);
    else
        paintBackdrop(p, parentWidget());
    for (const auto &part : parts) {
        const double shown = stage(clock.now(), part.delay, partTime, Ease::Enter);
        p.setOpacity(shown);
        p.drawPixmap(QPointF(part.at) + QPointF(part.from) * (1 - shown), part.picture);
    }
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
    p.setClipping(false);
    p.setPen(QPen(faded(theme().tempo, .7 * (1 - hole.now())), 2));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPointF(from), far * hole.now(), far * hole.now());
}
