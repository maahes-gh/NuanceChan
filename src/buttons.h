// What is clicked, and how it answers.
#pragma once
#include "motion.h"
#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QWheelEvent>

// Light spreads from where the pointer comes in, and a ring from where it is pressed.
class Button : public QPushButton {
  public:
    explicit Button(const QString &text = {});
    void shine(); // once, when it has just become useful

  protected:
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

  private:
    QPointF entered, touched;
    Motion spread, glow, ring, gleam;
};

// Line drawings on a grid of 24 x 24.
enum class Shape { Score, Performance, Sun, Moon, Info, Alarm };
void drawShape(QPainter &painter, const QRectF &where, Shape shape, const QColor &color);
void drawTick(QPainter &painter, const QPolygonF &points, double part, const QColor &color); // up to this part

class IconButton : public Button {
  public:
    IconButton(Shape shape, const QString &tip);
    void setShape(Shape shape, const QString &tip); // the sun turns into the moon and back

  protected:
    void paintEvent(QPaintEvent *event) override;

  private:
    Shape shape;
    Motion night;
};

// A box with an arrow that the style sheet cannot draw.
class Choice : public QComboBox {
  public:
    Choice();
    void showPopup() override;
    void hidePopup() override;

  protected:
    void paintEvent(QPaintEvent *event) override;
    void wheelEvent(QWheelEvent *event) override { event->ignore(); }

  private:
    Motion open;
};

class Check : public QCheckBox {
  public:
    explicit Check(const QString &text, bool checked = false);
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *event) override;
    bool hitButton(const QPoint &) const override { return true; }

  private:
    Motion tick;
};

// Buttons side by side, of which one is chosen. What marks it slides over to the next one.
class Segments : public QWidget {
  public:
    Segments();
    void add(QAbstractButton *button);

  protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

  private:
    void follow(bool slowly);
    QList<QAbstractButton *> all;
    Motion left, right; // the edges of the mark; the one in front is faster
};
