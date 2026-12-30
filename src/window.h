// The one window of the program: two files in, one new score out.
#pragma once
#include "chart.h"
#include "io.h"
#include "listener.h"
#include "updates.h"
#include "widgets.h"
#include <QButtonGroup>
#include <QFutureWatcher>
#include <QLabel>
#include <memory>

class QBoxLayout;
class QDialog;

class Window : public QWidget {
  public:
    explicit Window(QNetworkAccessManager *network = nullptr);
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

    void followListener();
    void askLink(const QString &text);
    void listen(const Video &video);
    void showListening();
    void takeHeard();
    void showTrouble();

    void choose(bool score);
    void clearFiles();
    void openSaved();
    QString chooseMuseChan();
    void load(const QString &scorePath, const QString &performancePath);
    void loaded();
    void analyse();
    void analysed();
    void write();
    void written();
    void refresh(); // reads files again that another program has changed

    void showInvitation();
    void showResult();
    void showNotes(const QString &low);
    void showDone(bool on);
    void updateButtons();
    void fillParts();
    nuance::Options options() const;

    FileCard *scoreCard, *performanceCard;
    IconButton *themeButton;
    QLabel *wordmark, *summary, *notes, *target, *doneText;
    Chart *chart;
    Check *velocityBox, *tempoBox, *pedalBox;
    QButtonGroup *tempoChoices;
    QWidget *tempoRow;
    Choice *repeatBox, *partBox, *missingPedalBox;
    QLabel *partLabel, *repeatLabel, *missingPedalLabel, *tempoHint;
    QPushButton *goal, *openButton, *clearButton, *chanButton, *linkButton;
    QWidget *settings, *doneBar;
    Motion doneShown;

    std::shared_ptr<const ScoreFile> score;
    std::shared_ptr<const PerformanceFile> performance;
    Analysis result;
    nuance::Options used;      // the options of the result
    bool again = false;        // the options changed while a result was being made
    QString output;            // the last score that was written
    QString heard;             // a performance out of a video, as soon as it can be read
    QString trouble;           // why a video gave no performance, until it is shown
    QString rough;             // the performance whose beats could not be found
    QFutureWatcher<Loaded> loading;
    QFutureWatcher<Outcome<Analysis>> working;
    QFutureWatcher<Outcome<QString>> writing;
};
