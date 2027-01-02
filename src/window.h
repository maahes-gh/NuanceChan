// The one window of the program: two files in, one new score out.
#pragma once
#include "chart.h"
#include "io.h"
#include "listener.h"
#include "musechan.h"
#include "updates.h"
#include "widgets.h"
#include <QButtonGroup>
#include <QFutureWatcher>
#include <QLabel>
#include <memory>

class QBoxLayout;
class QDialog;
class QMimeData;
class QSystemTrayIcon;

QStringList filesOf(const QMimeData *data); // those on this PC

class Window : public QWidget {
  public:
    explicit Window(QNetworkAccessManager *network = nullptr, const Window *before = nullptr);
    void take(const QStringList &files); // from the command line or a drop
    bool busy() const { return stage != Stage::Idle; }

  protected:
    void paintEvent(QPaintEvent *event) override;
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void showEvent(QShowEvent *event) override;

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
    // Remain busy until the GUI has received the result, even for a very fast job.
    enum class Stage { Idle, Loading, Analysing, Saving };
    Stage stage = Stage::Idle;
    Updates updates;
    Listener listener;

    QWidget *makeHeader();
    QWidget *makeSettings();
    QWidget *makeFooter();
    QWidget *makeDone();
    void setDark(bool dark, bool curtain);
    void showAbout();
    void addTools(QDialog *dialog, QBoxLayout *layout);
    void addLanguage(QDialog *dialog, QBoxLayout *layout);
    void rebuild(); // in the other language
    void takeOver(const Window &before);
    void storeSettings() const;

    void followListener();
    void askLink(const QString &text);
    void askSound(const QString &file);
    void ask(const std::optional<Source> &sound, const QString &text);
    void hear(const Source &source, bool fresh);
    void showListening();
    void takeHeard();
    void showTrouble();
    void notify(const QString &title, const QString &text); // by Windows, unless the user is here

    void choose(bool score);
    void clearFiles();
    void openSaved();
    void lookForMuseChan();
    void chooseMuseChan();
    void load(const QString &newScore, const QString &newPerformance);
    void loaded();
    void analyse();
    void analysed();
    void write();
    void written();
    void refresh(); // reads files again that another program has changed

    void clearSummary();
    void showInvitation();
    void showResult();
    void showSummary(double part); // the numbers count up to their values
    void showNotes(const QString &low);
    void showDone(bool on);
    void updateButtons();
    void fillParts();
    void showPerformance();
    void placePerformance();
    nuance::Options options() const;

    FileCard *scoreCard, *performanceCard;
    IconButton *themeButton;
    Wordmark *wordmark;
    QLabel *summary, *notes, *target, *doneText;
    Chart *chart;
    Check *velocityBox, *tempoBox, *pedalBox;
    QButtonGroup *widthChoices, *tempoChoices;
    Segments *widthRow, *tempoRow;
    Choice *repeatBox, *partBox, *missingPedalBox;
    QLabel *partLabel, *repeatLabel, *missingPedalLabel, *widthHint, *tempoHint;
    Button *goal;
    QPushButton *openButton, *clearButton, *chanButton, *linkButton;
    QWidget *settings, *doneBar;
    QSystemTrayIcon *notice = nullptr; // lies beside the clock until the user comes back
    QWidget *paused = nullptr; // had the focus until it was switched off for the time of the work
    Qt::FocusReason pausedBy = Qt::OtherFocusReason;
    Seal *seal;
    Motion doneShown;
    bool unseen; // the window has not been shown yet

    QString scorePath, performancePath; // what was chosen, also if it cannot be read
    std::shared_ptr<const ScoreFile> score;
    std::shared_ptr<const PerformanceFile> performance;
    Analysis result;
    int told[3] = {}; // the numbers that are shown: matched, median, largest
    Motion counting;
    nuance::Options used;      // the options of the result
    bool again = false;        // the options changed while a result was being made
    QString output;            // the last score that was written
    QString heard;             // a performance out of a recording, as soon as it can be read
    QString trouble;           // why a recording gave no performance, until it is shown
    QString rough;             // the performance whose beats could not be found
    QString homeless;          // a performance out of a recording that waits for its score
    QString placed;            // ... and the last one that was stored beside its score
    std::optional<MuseChan> chan; // empty until it was looked for
    bool openSoon = false;        // it is wanted already
    QFutureWatcher<MuseChan> finding;
    QFutureWatcher<Loaded> loading;
    QFutureWatcher<Outcome<Analysis>> working;
    QFutureWatcher<Outcome<QString>> writing;
};
