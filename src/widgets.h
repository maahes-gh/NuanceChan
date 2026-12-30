// Small parts of the window.
#pragma once
#include "motion.h"
#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QWheelEvent>
#include <QWidget>

// Line drawings on a grid of 24 x 24.
enum class Shape { Score, Performance, Sun, Moon, Info, Alarm };
void drawShape(QPainter &painter, const QRectF &where, Shape shape, const QColor &color);

class IconButton : public QPushButton {
  public:
    IconButton(Shape shape, const QString &tip);
    void setShape(Shape shape, const QString &tip);

  protected:
    void paintEvent(QPaintEvent *event) override;

  private:
    Shape shape;
};

// A box with an arrow that the style sheet cannot draw.
class Choice : public QComboBox {
  protected:
    void paintEvent(QPaintEvent *event) override;
    void wheelEvent(QWheelEvent *event) override { event->ignore(); }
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

// Where a file goes in: an invitation first, then the name of the file.
class FileCard : public QPushButton {
  public:
    FileCard(Shape shape, const QString &title, const QString &invitation);
    void invite();
    void show(const QString &file, const QString &detail);
    bool hasFile() const { return !file.isEmpty(); }
    void showProblem();
    void work(const QString &name, const QString &about, double part); // a file is being made
    bool isWorking() const { return working; }
    void setWanted(bool on); // a file that fits is being dragged over the window
    QPushButton *addButton(const QString &text); // in the upper right corner
    QSize sizeHint() const override { return {320, 96}; }

  protected:
    void paintEvent(QPaintEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

  private:
    void describe();
    void setWorking(bool on);
    Shape shape;
    QString title, invitation, file, detail;
    bool problem = false;
    bool keyboard = false; // the focus came by key and needs a frame
    bool working = false;
    QPushButton *corner = nullptr;
    Motion wanted, taken, progress;
};

void announce(QWidget *widget); // to a screen reader

// Shows how the window looked before and opens a hole in it, from one point on.
class Curtain : public QWidget {
  public:
    Curtain(QWidget *window, QPoint from);
    void open();

  protected:
    void paintEvent(QPaintEvent *event) override;

  private:
    QPixmap before;
    QPoint from;
    Motion hole;
};
