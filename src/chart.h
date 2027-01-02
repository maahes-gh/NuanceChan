// The heart of the window: the performance over the measures of the score.
#pragma once
#include "motion.h"
#include <QStringList>
#include <QWidget>
#include <vector>

struct Column { // one measure
    int number = 0;
    bool played = false;
    double bpm = 0, slow = 0, fast = 0;
    double velocity = 0, soft = 0, loud = 0;
    int strikes = 0, matched = 0;
    double fraction() const { return strikes ? double(matched) / strikes : 0; }
    bool poor() const; // too little was found to rely on it
};

class Chart : public QWidget {
  public:
    explicit Chart(QWidget *parent = nullptr);
    // The curves move to their new shape.
    void setBars(std::vector<Column> bars, int tempoMarks, const QString &wider = {});
    enum class Mood { Still, Busy, Problem };
    void clear(const QString &text, Mood mood = Mood::Still); // back to the string, with a word below it
    void setBusy(bool on); // the old curves fade, or the string swings, while new ones are made
    void arrive();         // the string is drawn when the window opens
    void pluck(double at, double height);
    QSize minimumSizeHint() const override { return {420, 230}; }

  protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

  private:
    struct Scale {
        double low = 0, high = 1, step = 1;
    };
    static Scale scaleFor(double low, double high);
    enum class Row { Tempo, Velocity, Matches };
    double grown(std::size_t bar, Row row) const;
    double risen(double y) const;
    double x(double bar) const;
    void point(int bar);
    double string(double at) const; // how far it is from its rest, "at" from 0 to 1
    void paintMessage(QPainter &painter);
    void paintPanel(QPainter &painter, const QRectF &area, const QString &title, const Scale &scale,
                    const QColor &color);
    void paintTempo(QPainter &painter, const QRectF &area);
    void paintVelocity(QPainter &painter, const QRectF &area);
    void paintMatches(QPainter &painter, const QRectF &area);
    void paintNumbers(QPainter &painter, const QRectF &area);
    void paintPointer(QPainter &painter, const QRectF &top, const QRectF &middle, const QRectF &bottom);
    static QStringList describe(const Column &bar);

    std::vector<Column> bars, before; // before: the shape that the curves come from
    Scale tempo, velocity;
    QString message, widened; // how far the dynamics were widened
    int marks = 0;
    bool problem = false;
    int pointed = -1;
    bool keyboard = false; // the focus came by key and needs a frame
    QRectF plot;
    struct Pluck {
        double since, at, height;
    };
    std::vector<Pluck> plucks;
    double rest = 0, brushed = -1; // where the string is, and where the pointer was
    bool divided = false;           // the string became the two curves
    Motion unfold, fade, busy, drawn, words, glide, near;
    Ticker time;
};
