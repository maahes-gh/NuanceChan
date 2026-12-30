// The one window of the program: two files in, one new score out.
#pragma once
#include "chart.h"
#include "io.h"
#include "widgets.h"
#include <QFutureWatcher>
#include <QLabel>
#include <memory>

class Window : public QWidget {
  public:
    Window();
    void take(const QStringList &files); // from the command line or a drop
    bool busy() const { return loading.isRunning() || working.isRunning() || writing.isRunning(); }

  protected:
    void paintEvent(QPaintEvent *event) override;
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

  private:
    // What the threads hand back: a value, or a text that tells what is wrong.
    template <class T> struct Outcome {
        T value{};
        QString problem;
    };
    struct Loaded {
        std::shared_ptr<const ScoreFile> score;
        std::shared_ptr<const PerformanceFile> performance;
        QString scoreProblem, performanceProblem;
    };
    using Analysis = std::shared_ptr<const nuance::Result>;

    QWidget *makeHeader();
    QWidget *makeSettings();
    QWidget *makeFooter();
    QWidget *makeDone();
    void setDark(bool dark, bool curtain);
    void showAbout();

    void choose(bool score);
    void load(const QString &scorePath, const QString &performancePath);
    void loaded();
    void analyse();
    void analysed();
    void write();
    void written();
    void refresh(); // reads files again that another program has changed

    void showInvitation();
    void showResult();
    void showNotes();
    void showDone(bool on);
    void updateButtons();
    void fillParts();
    nuance::Options options() const;

    FileCard *scoreCard, *performanceCard;
    IconButton *themeButton;
    QLabel *wordmark, *summary, *notes, *target, *doneText;
    Chart *chart;
    Check *velocityBox, *tempoBox, *pedalBox;
    Choice *toleranceBox, *repeatBox, *partBox;
    QLabel *partLabel, *repeatLabel;
    QPushButton *goal, *openButton;
    QWidget *settings, *doneBar;
    Motion doneShown;

    std::shared_ptr<const ScoreFile> score;
    std::shared_ptr<const PerformanceFile> performance;
    Analysis result;
    nuance::Options used;      // the options of the result
    bool again = false;        // the options changed while a result was being made
    bool silencePedal = false; // also without a pedal in the performance
    QString output;            // the last score that was written
    QFutureWatcher<Loaded> loading;
    QFutureWatcher<Outcome<Analysis>> working;
    QFutureWatcher<Outcome<QString>> writing;
};
