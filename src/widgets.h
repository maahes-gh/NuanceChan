// The larger parts of the window, and what passes over it.
#pragma once
#include "buttons.h"
#include <QPixmap>

// The name of the program. Its letters take turns.
class Wordmark : public QWidget {
  public:
    Wordmark();
    void arrive(); // the letters rise, and the dot falls into its place
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;

  private:
    QFont letters;
    Motion rise, wave;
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
    bool isFramed() const { return keyboard; } // it has the focus, and shows it
    void setWanted(bool on); // a file that fits is being dragged over the window
    QPushButton *addButton(const QString &text); // in the upper right corner
    QSize sizeHint() const override { return {320, 96}; }

  protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

  private:
    void describe();
    void setWorking(bool on);
    void paintIcon(QPainter &painter);
    Shape shape;
    QString title, invitation, file, detail;
    bool problem = false;
    bool keyboard = false; // the focus came by key and needs a frame
    bool working = false;
    QPushButton *corner = nullptr;
    Motion hover, wanted, taken, shake, progress;
    Ticker beat; // while something is on its way
};

// A tick that is drawn when a score has been saved.
class Seal : public QWidget {
  public:
    Seal();
    void draw() { drawn.run(900); }

  protected:
    void paintEvent(QPaintEvent *event) override;

  private:
    Motion drawn;
};

void announce(QWidget *widget); // to a screen reader

// The parts of a window come in one after the other when it is shown for the first time.
class Entrance : public QWidget {
  public:
    // Without a list: all, from the top down. The live ones have a way of their own to come in.
    static void prepare(QWidget *window, QList<QWidget *> parts = {}, QList<QWidget *> live = {});
    static void finish(QWidget *window); // there is something newer to show

  protected:
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

  private:
    struct Part {
        QPixmap picture;
        QPoint at, from;
        double delay;
    };
    Entrance(QWidget *window, const QList<QWidget *> &parts, const QList<QWidget *> &live);
    QList<Part> parts;
    Motion clock;
};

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
