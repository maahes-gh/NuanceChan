#include "window.h"
#include "language.h"
#include "theme.h"
#include <QApplication>
#include <QBoxLayout>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QGridLayout>
#include <QKeyEvent>
#include <QMessageBox>
#include <QMimeData>
#include <QProcess>
#include <QRadioButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QtConcurrentRun>
#include <array>

using namespace nuance;

namespace {
constexpr double tolerances[] = {.01, .02, .05};
constexpr int doneHeight = 48;

// Runs a step that may find something wrong with the files.
template <class T, class Step> T attempt(QString &problem, Step step) {
    try {
        return step();
    } catch (const Problem &e) {
        problem = QString::fromUtf8(e.what());
    } catch (const std::bad_alloc &) {
        problem = say("メモリーが足りません。ほかのアプリを閉じてからやり直してください。",
                      "There is not enough memory. Close other apps and try again.");
    } catch (const std::exception &) {
        problem = say("予期しない問題が起きました。別のファイルでも起きるか確かめてください。",
                      "Something unexpected happened. Check whether it also happens with other files.");
    }
    return T{};
}

QString length(double seconds) {
    const int all = qRound(seconds);
    return QString(say("%1分%2秒", "%1:%2")).arg(all / 60).arg(all % 60, 2, 10, QChar('0'));
}

// "12、40～43小節", or "12, 40–43" in English
QString joinNumbers(const std::vector<Column> &bars, int limit) {
    QStringList groups;
    int more = 0;
    for (std::size_t i = 0; i < bars.size(); ++i) {
        if (!bars[i].poor())
            continue;
        const auto first = i;
        while (i + 1 < bars.size() && bars[i + 1].poor())
            ++i;
        const auto from = QString::number(bars[first].number), to = QString::number(bars[i].number);
        if (groups.size() < limit)
            groups << (first == i ? from : from + say("～", "–") + to);
        else
            ++more;
    }
    if (groups.isEmpty())
        return {};
    return groups.join(say("、", ", ")) + say("小節", "") +
           (more ? QString(say("、ほか%1か所", " and %1 more")).arg(more) : QString());
}

std::vector<Column> barsOf(const Score &score, const Result &result) {
    std::vector<Column> bars;
    bars.reserve(score.measures.size());
    for (std::size_t i = 0; i < score.measures.size(); ++i) {
        const auto &m = result.measures[i];
        bars.push_back({score.measures[i].number, m.bpm > 0, m.bpm, m.slow, m.fast,
                        m.velocity, m.soft, m.loud, m.strikes, m.matched});
    }
    return bars;
}

// Matched notes in percent, and how far playback is off in milliseconds
std::array<int, 3> numbersOf(const Result &r) {
    return {100 * r.matched / qMax(1, r.strikes), qRound(r.typicalError * 1000), qRound(r.largestError * 1000)};
}

// How far the dynamics were widened, or nothing if they stay
QString widthOf(const Touch &touch) {
    const int from[] = {qRound(touch.played.soft), qRound(touch.played.loud)},
              to[] = {qRound(touch.written.soft), qRound(touch.written.loud)};
    if (std::ranges::equal(from, to))
        return {};
    return QString(say("%1～%2を%3～%4に広げています", "%1–%2 widened to %3–%4"))
        .arg(from[0]).arg(from[1]).arg(to[0]).arg(to[1]);
}

QLabel *field(const QString &text, QWidget *buddy) {
    auto label = new QLabel(text);
    label->setObjectName("field");
    label->setBuddy(buddy);
    return label;
}

// The file with the same name that lies beside the chosen one.
QString partner(const QString &path, const QStringList &types) {
    const QFileInfo info(path);
    for (const auto &type : types)
        if (const auto file = info.path() + "/" + info.completeBaseName() + type; QFileInfo::exists(file))
            return file;
    return {};
}
} // namespace

Window::Window(QNetworkAccessManager *network, const Window *before)
    : updates(network), listener(network), chart(new Chart),
      doneShown(this, 0, [this] { doneBar->setMaximumHeight(qRound(doneHeight * doneShown.now())); }), unseen(!before),
      counting(this, 1, [this] { showSummary(counting.now()); }) {
    setWindowTitle("NuanceChan");
    setAcceptDrops(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 14, 24, 18);
    layout->setSpacing(0);
    auto header = makeHeader();
    layout->addWidget(header);
    layout->addSpacing(12);

    auto cards = new QHBoxLayout;
    cards->setSpacing(16);
    scoreCard = new FileCard(Shape::Score, say("楽譜", "Score"), ".msczchan  /  .mscz  /  .mscx");
    performanceCard = new FileCard(Shape::Performance, say("演奏", "Performance"),
                                   say(".mid  /  .mp3  /  .wav  /  .mp4  など", ".mid  /  .mp3  /  .wav  /  .mp4  …"));
    scoreCard->setObjectName("score");
    performanceCard->setObjectName("performance");
    linkButton = performanceCard->addButton(say("動画のリンク…", "Video link…"));
    linkButton->setObjectName("link");
    cards->addWidget(scoreCard);
    cards->addWidget(performanceCard);
    layout->addLayout(cards);
    layout->addSpacing(12);
    layout->addWidget(makeSettings());
    layout->addSpacing(12);
    chart->setObjectName("chart");
    layout->addWidget(chart, 1);
    layout->addSpacing(10);
    auto footer = makeFooter();
    layout->addWidget(footer);
    layout->addWidget(makeDone());

    connect(scoreCard, &QPushButton::clicked, this, [this] { choose(true); });
    connect(performanceCard, &QPushButton::clicked, this, [this] {
        if (!listener.hasSource())
            choose(false);
    });
    followListener();
    connect(&finding, &QFutureWatcherBase::finished, this, [this] {
        chan = finding.result();
        updateButtons();
        if (std::exchange(openSoon, false))
            openSaved();
    });
    connect(&loading, &QFutureWatcherBase::finished, this, [this] { loaded(); });
    connect(&working, &QFutureWatcherBase::finished, this, [this] { analysed(); });
    connect(&writing, &QFutureWatcherBase::finished, this, [this] { written(); });

    QSettings stored;
    velocityBox->setChecked(stored.value("velocity", true).toBool());
    tempoBox->setChecked(stored.value("tempo", true).toBool());
    pedalBox->setChecked(stored.value("pedal", true).toBool());
    widthChoices->button(qBound(0, stored.value("widen", 0).toInt(), 3))->setChecked(true);
    tempoChoices->button(qBound(0, stored.value("tolerance", 1).toInt(), 2))->setChecked(true);
    repeatBox->setCurrentIndex(qBound(0, stored.value("repeats", 0).toInt(), 1));
    for (auto box : {velocityBox, tempoBox, pedalBox})
        connect(box, &QCheckBox::toggled, this, [this] { analyse(); });
    for (auto choices : {widthChoices, tempoChoices})
        connect(choices, &QButtonGroup::idToggled, this, [this](int, bool on) {
            if (on)
                analyse();
        });
    for (auto box : {missingPedalBox, repeatBox, partBox})
        connect(box, &QComboBox::currentIndexChanged, this, [this] { analyse(); });

    resize(1000, 760);
    setMinimumSize(720, 620);
    restoreGeometry(stored.value("window").toByteArray());
    setDark(stored.value("dark", true).toBool(), false);
    showInvitation();
    scoreCard->setFocus(Qt::MouseFocusReason); // without a frame until a key is used
    if (unseen)
        Entrance::prepare(this, {header, scoreCard, performanceCard, settings, footer}, {wordmark, chart});
    if (before)
        takeOver(*before);
    else
        updates.start();
}

void Window::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    if (std::exchange(unseen, false)) {
        wordmark->arrive();
        chart->arrive();
    }
}

// The texts are set when a window is built, so another language needs a new one.
void Window::rebuild() {
    storeSettings();
    auto next = new Window(nullptr, this);
    next->setAttribute(Qt::WA_DeleteOnClose);
    next->show();
    next->showAbout(); // where the language was changed
    next->findChild<QWidget *>("language")->setFocus();
    close();
}

void Window::takeOver(const Window &before) {
    updates.resume(before.updates);
    rough = before.rough;
    homeless = before.homeless;
    placed = before.placed;
    const auto midi = before.heard.isEmpty() ? before.performancePath : before.heard;
    if (before.scorePath.isEmpty() && midi.isEmpty())
        return;
    load(before.scorePath, midi);
    const QSignalBlocker quietParts(partBox), quietPedal(missingPedalBox);
    if (before.partBox->count()) // fillParts() looks for the same one
        partBox->addItem(before.partBox->currentText(), before.partBox->currentData());
    missingPedalBox->setCurrentIndex(before.missingPedalBox->currentIndex());
}

QWidget *Window::makeHeader() {
    auto header = new QWidget;
    auto row = new QHBoxLayout(header);
    row->setContentsMargins(0, 0, 0, 0);
    wordmark = new Wordmark;
    themeButton = new IconButton(Shape::Sun, {});
    themeButton->setObjectName("icon");
    connect(themeButton, &QPushButton::clicked, this, [this] { setDark(!theme().dark, true); });
    auto about = new IconButton(Shape::Info, say("このアプリについて", "About this app"));
    about->setAccessibleDescription(say("バージョンと更新の確認", "Version, updates and language"));
    connect(about, &QPushButton::clicked, this, [this] { showAbout(); });
    row->addWidget(wordmark);
    row->addStretch();
    auto available = new Button(say("更新あり", "Update available"));
    available->setObjectName("updateAvailable");
    available->hide();
    connect(available, &QPushButton::clicked, this, &Window::showAbout);
    connect(&updates, &Updates::changed, this, [this, available] {
        const bool newer = updates.state() == Updates::State::Available;
        if (newer) {
            const auto message = QString(say("バージョン%1が公開されています。", "Version %1 is available."))
                                     .arg(updates.latest().version.toString());
            available->setToolTip(message);
            available->setAccessibleDescription(message);
        }
        if (newer && available->isHidden())
            available->shine();
        available->setVisible(newer);
    });
    row->addWidget(available);
    chanButton = new Button(say("MuseChanを指定…", "Choose MuseChan…"));
    chanButton->setObjectName("musechan");
    chanButton->setToolTip(say("MuseChanが見つかりませんでした。.msczchanを開くアプリを選びます。",
                               "MuseChan was not found. Choose the app that opens .msczchan files."));
    connect(chanButton, &QPushButton::clicked, this, [this] { chooseMuseChan(); });
    row->addWidget(chanButton);
    clearButton = new Button(say("選択をクリア", "Clear files"));
    clearButton->setObjectName("clear");
    clearButton->setToolTip(say("楽譜と演奏の選択を解除します。ファイルは残ります。",
                                "Takes the score and the performance out of the window. The files stay on the disk."));
    connect(clearButton, &QPushButton::clicked, this, [this] { clearFiles(); });
    row->addWidget(clearButton);
    row->addWidget(themeButton);
    row->addWidget(about);
    return header;
}

QWidget *Window::makeSettings() {
    settings = new QWidget;
    auto grid = new QGridLayout(settings);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(16);
    grid->setVerticalSpacing(6);
    auto row = new QHBoxLayout;
    row->setSpacing(14);
    velocityBox = new Check(say("ベロシティ", "Velocity"));
    tempoBox = new Check(say("テンポ", "Tempo"));
    pedalBox = new Check(say("ペダル", "Pedal"));
    velocityBox->setToolTip(say("強弱記号と松葉を再生から外し、演奏の強さを音符に書き込みます。",
                                "Silences the dynamics and hairpins and gives each note the velocity of the "
                                "performance."));
    tempoBox->setToolTip(say("テンポ、rit.、フェルマータを再生から外し、見えないテンポ記号を書き込みます。",
                             "Silences the tempo marks, rit. and fermatas and adds invisible tempo marks."));
    pedalBox->setToolTip(say("楽譜のペダルを再生から外し、見えないペダル線を書き込みます。",
                             "Silences the pedal of the score and adds invisible pedal lines."));
    missingPedalBox = new Choice;
    missingPedalBox->setObjectName("missingPedal");
    missingPedalBox->addItems({say("楽譜のまま", "Keep the score's"), say("再生から外す", "Silence the score's")});
    missingPedalBox->setAccessibleName(say("MIDIに記録がないときのペダル", "Pedal when the MIDI has none"));
    repeatBox = new Choice;
    repeatBox->addItems({say("平均", "Average"), say("1回目", "First time")});
    repeatBox->setToolTip(say("反復で2回以上弾いた音符に、どの演奏を書き込むかを選びます。",
                              "Which performance to use for notes that are played more than once."));
    partBox = new Choice;
    partBox->setObjectName("part");
    partBox->setToolTip(say("演奏のMIDIと照合するパートを選びます。", "The part to match with the performance."));
    partBox->setMaximumWidth(150);
    grid->addWidget(field(say("反映する項目", "Apply"), velocityBox), 0, 0);
    grid->addLayout(row, 0, 1);
    grid->setColumnStretch(1, 1);
    for (auto box : {velocityBox, tempoBox, pedalBox})
        row->addWidget(box);
    missingPedalLabel = field(say("ペダル", "Pedal"), missingPedalBox);
    row->addWidget(missingPedalLabel);
    row->addWidget(missingPedalBox);
    row->addStretch();
    partLabel = field(say("パート", "Part"), partBox);
    row->addWidget(partLabel);
    row->addWidget(partBox);
    // A line with choices side by side and a word about the chosen one. Each has the number that
    // is stored. The further to the right, the more detail or contrast.
    using Labels = std::initializer_list<std::pair<int, QString>>;
    const auto line = [&](const QString &title, const QString &name, const Labels &labels, Segments *&segments,
                          QButtonGroup *&choices, QLabel *&hint) {
        auto box = new QHBoxLayout;
        box->setSpacing(12);
        segments = new Segments;
        choices = new QButtonGroup(this);
        for (const auto &[i, label] : labels) {
            auto button = new QRadioButton(label);
            button->setCursor(Qt::PointingHandCursor);
            button->setObjectName(name + QString::number(i));
            button->setAccessibleName(title + " " + label);
            choices->addButton(button, i);
            segments->add(button);
        }
        hint = new QLabel;
        hint->setObjectName("detail");
        box->addWidget(segments);
        box->addWidget(hint);
        box->addStretch();
        const int at = grid->rowCount();
        grid->addWidget(field(title, choices->buttons().front()), at, 0);
        grid->addLayout(box, at, 1);
        return box;
    };
    line(say("強弱の幅", "Wider dynamics"), "width",
         {{0, say("そのまま", "Off")},
          {1, say("少し広く", "Slight")},
          {2, say("広く", "Medium")},
          {3, say("とても広く", "Strong")}},
         widthRow, widthChoices, widthHint);
    auto lower = line(say("テンポの変化", "Tempo changes"), "pace",
                      {{2, say("なめらか", "Smooth")}, {1, say("標準", "Standard")}, {0, say("細かい", "Fine")}},
                      tempoRow, tempoChoices, tempoHint);
    repeatLabel = field(say("反復", "Repeats"), repeatBox);
    lower->addWidget(repeatLabel);
    lower->addWidget(repeatBox);
    return settings;
}

QWidget *Window::makeFooter() {
    auto footer = new QWidget;
    auto row = new QHBoxLayout(footer);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(24);
    auto words = new QVBoxLayout;
    words->setSpacing(4);
    summary = new QLabel;
    summary->setObjectName("summary");
    notes = new QLabel;
    notes->setObjectName("detail");
    for (auto label : {summary, notes}) {
        label->setWordWrap(true);
        label->setTextFormat(Qt::RichText);
        words->addWidget(label);
    }
    row->addLayout(words, 1);
    auto finish = new QVBoxLayout;
    finish->setSpacing(6);
    goal = new Button(say("コピーを保存", "Save a copy"));
    goal->setObjectName("goal");
    connect(goal, &QPushButton::clicked, this, [this] { write(); });
    target = new QLabel;
    target->setTextFormat(Qt::PlainText);
    target->setObjectName("detail");
    target->setAlignment(Qt::AlignRight);
    finish->addWidget(goal, 0, Qt::AlignRight);
    finish->addWidget(target);
    row->addLayout(finish);
    return footer;
}

// The saved file and its actions stay together, below the analysis.
QWidget *Window::makeDone() {
    doneBar = new QWidget;
    auto row = new QHBoxLayout(doneBar);
    row->setContentsMargins(0, 8, 0, 0);
    row->setSpacing(8);
    doneText = new QLabel;
    doneText->setObjectName("summary");
    doneText->setTextFormat(Qt::PlainText);
    doneText->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto another = new Button(say("もう1部保存", "Save another"));
    another->setObjectName("another");
    connect(another, &QPushButton::clicked, this, [this] { write(); });
    auto folder = new Button(say("保存先を開く", "Show in folder"));
    openButton = new Button(say("保存した楽譜を開く", "Open the saved score"));
    openButton->setObjectName("open");
    connect(folder, &QPushButton::clicked, this, [this] {
        QProcess explorer;
        explorer.setProgram("explorer.exe");
        explorer.setNativeArguments("/select,\"" + QDir::toNativeSeparators(output) + "\"");
        explorer.startDetached();
    });
    connect(openButton, &QPushButton::clicked, this, [this] { openSaved(); });
    seal = new Seal;
    row->addWidget(seal);
    row->addWidget(doneText, 1);
    row->addWidget(another);
    row->addWidget(folder);
    row->addWidget(openButton);
    doneBar->setMaximumHeight(0);
    doneBar->hide();
    return doneBar;
}

void Window::setDark(bool dark, bool curtain) {
    Curtain *before = nullptr;
    if (curtain && animated())
        before = new Curtain(this, themeButton->mapTo(this, themeButton->rect().center()));
    setTheme(dark);
    themeButton->setShape(dark ? Shape::Sun : Shape::Moon,
                          dark ? say("明るい画面にする", "Light mode") : say("暗い画面にする", "Dark mode"));
    update();
    if (before)
        before->open();
}

void Window::choose(bool wantsScore) {
    QSettings stored;
    const auto path = QFileDialog::getOpenFileName(
        this, wantsScore ? say("楽譜を選ぶ", "Choose a score") : say("演奏を選ぶ", "Choose a performance"),
        stored.value("folder", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString(),
        wantsScore ? say("MuseScore Studio・MuseChanの楽譜 (*.msczchan *.mscz *.mscx)",
                         "Scores of MuseScore Studio and MuseChan (*.msczchan *.mscz *.mscx)")
                   : say("MIDI、録音、動画 (*.mid *.midi *.mp3 *.wav *.m4a *.aac *.flac *.ogg *.opus *.wma *.aif *.aiff "
                         "*.mp4 *.webm *.mkv *.mov *.m4v *.avi *.wmv);;すべてのファイル (*)",
                         "MIDI, recordings and videos (*.mid *.midi *.mp3 *.wav *.m4a *.aac *.flac *.ogg *.opus *.wma "
                         "*.aif *.aiff *.mp4 *.webm *.mkv *.mov *.m4v *.avi *.wmv);;All files (*)"));
    if (!path.isEmpty())
        take({path});
}

void Window::clearFiles() {
    if (busy())
        return;
    showDone(false);
    score.reset();
    performance.reset();
    result.reset();
    scorePath.clear();
    performancePath.clear();
    scoreCard->invite();
    performanceCard->invite();
    showInvitation();
    scoreCard->setFocus(Qt::TabFocusReason);
}

void Window::lookForMuseChan() {
    if (!finding.isRunning() && !(chan && QFileInfo(chan->program).isFile()))
        finding.setFuture(QtConcurrent::run(findMuseChan));
}

// Only when it was not found by itself.
void Window::chooseMuseChan() {
    QSettings stored;
    const auto path =
        QFileDialog::getOpenFileName(this, say("MuseChanの実行ファイルを選ぶ", "Choose the MuseChan program"),
                                     stored.value("musechan").toString(), say("アプリ (*.exe)", "Programs (*.exe)"));
    if (path.isEmpty())
        return;
    stored.setValue("musechan", path);
    chan = MuseChan{path, false};
}

void Window::openSaved() {
    if (isMuseChan(output)) {
        if (!chan) {
            openSoon = true;
            return lookForMuseChan();
        }
        if (!QFileInfo(chan->program).isFile())
            chooseMuseChan();
        if (!QFileInfo(chan->program).isFile() || QProcess::startDetached(chan->program, {output}))
            return;
        chan->found = false; // another one can be chosen now
        updateButtons();
        doneText->setText(say("「MuseChanを指定…」でアプリを選び直してください。",
                              "Choose the app again with \"Choose MuseChan…\"."));
    } else if (!QDesktopServices::openUrl(QUrl::fromLocalFile(output))) {
        doneText->setText(say("「保存先を開く」から楽譜を開いてください。", "Open the score from \"Show in folder\"."));
    }
    announce(doneText);
}

void Window::take(const QStringList &files) {
    if (busy())
        return;
    const bool listening = listener.hasSource();
    QString newScore, newPerformance, sound;
    for (const auto &file : files) {
        if (newScore.isEmpty() && isScore(file))
            newScore = file;
        if (newPerformance.isEmpty() && !listening && isPerformance(file))
            newPerformance = file;
        if (sound.isEmpty() && !listening && isSound(file))
            sound = file;
    }
    if (!newPerformance.isEmpty())
        sound.clear(); // the MIDI is what would be made of it
    if (newScore.isEmpty() && newPerformance.isEmpty() && sound.isEmpty()) {
        if (!files.isEmpty() && !result && !listening)
            chart->clear(say("使えるのは楽譜(.msczchan、.mscz、.mscx)と、演奏のMIDI、録音、動画です。",
                             "You can use scores (.msczchan, .mscz, .mscx) and performances as MIDI, audio or video."),
                         Chart::Mood::Problem);
        return;
    }
    // One file is enough when the other one lies beside it. A pair of the same name
    // makes room for the next pair, but a file that was chosen by itself stays.
    const auto base = [](const QString &path) {
        const QFileInfo file(path);
        return file.absolutePath() + "/" + file.completeBaseName();
    };
    const bool pair = score && performance && base(score->path).compare(base(performance->path), Qt::CaseInsensitive) == 0;
    if (newPerformance.isEmpty() && sound.isEmpty() && !listening && (!performance || pair))
        newPerformance = partner(newScore, {".mid", ".midi"});
    const auto played = newPerformance.isEmpty() ? sound : newPerformance;
    if (newScore.isEmpty() && (!score || pair))
        newScore = partner(played, {".msczchan", ".mscz", ".mscx"});
    QSettings().setValue("folder", QFileInfo(newScore.isEmpty() ? played : newScore).path());
    if (!sound.isEmpty())
        askSound(sound);
    if (!newScore.isEmpty() || !newPerformance.isEmpty())
        load(newScore, newPerformance);
}

void Window::load(const QString &newScore, const QString &newPerformance) {
    stage = Stage::Loading;
    showDone(false);
    if (!newScore.isEmpty())
        scorePath = newScore;
    if (!newPerformance.isEmpty())
        performancePath = newPerformance;
    if (!newPerformance.isEmpty() && (!performance || newPerformance != performance->path)) {
        const QSignalBlocker quiet(missingPedalBox);
        missingPedalBox->setCurrentIndex(0);
    }
    if (!newScore.isEmpty()) {
        // Keep the selection while the same score is being reloaded.
        if (!score || newScore != score->path) {
            const QSignalBlocker quiet(partBox);
            partBox->clear();
        }
        score.reset();
        partBox->hide();
        partLabel->hide();
    }
    repeatBox->hide();
    repeatLabel->hide();
    if (!newPerformance.isEmpty())
        performance.reset();
    result.reset();
    Entrance::finish(this);
    chart->clear(say("ファイルを読み込んでいます…", "Reading the files…"), Chart::Mood::Busy);
    chart->pluck(newScore.isEmpty() ? .75 : .25, 20);
    clearSummary();
    notes->clear();
    loading.setFuture(QtConcurrent::run([newScore, newPerformance] {
        Loaded files;
        if (!newScore.isEmpty())
            files.score = attempt<decltype(files.score)>(files.scoreProblem, [&] { return openScore(newScore); });
        if (!newPerformance.isEmpty())
            files.performance = attempt<decltype(files.performance)>(
                files.performanceProblem, [&] { return openPerformance(newPerformance); });
        return files;
    }));
    if (!newScore.isEmpty())
        scoreCard->show(QFileInfo(newScore).fileName(), say("読み込んでいます…", "Reading…"));
    if (!newPerformance.isEmpty())
        performanceCard->show(QFileInfo(newPerformance).fileName(), say("読み込んでいます…", "Reading…"));
    updateButtons();
}

void Window::loaded() {
    stage = Stage::Idle;
    const auto files = loading.result();
    if (files.score) {
        score = files.score;
        const auto &s = *score->score;
        const auto sounding = std::ranges::count_if(s.notes, [](const Note &n) { return !n.tied; });
        scoreCard->show(QFileInfo(score->path).fileName(),
                        nuance::english
                            ? counted(qsizetype(s.measures.size()), "measure") + ", " + counted(sounding, "note")
                            : QString("%1小節、%2音").arg(s.measures.size()).arg(sounding));
        fillParts();
        if (isMuseChan(score->path))
            lookForMuseChan();
    }
    if (files.performance) {
        performance = files.performance;
        showPerformance();
    }
    if (files.scoreProblem.isEmpty() && files.performanceProblem.isEmpty()) {
        if (!heard.isEmpty())
            takeHeard();
        else if (!trouble.isEmpty())
            showTrouble();
        else if (score && performance)
            analyse();
        else
            showInvitation();
        return;
    }
    if (!files.scoreProblem.isEmpty())
        scoreCard->showProblem();
    trouble.clear();
    if (!files.performanceProblem.isEmpty())
        performanceCard->showProblem();
    clearSummary();
    chart->clear(files.scoreProblem.isEmpty() ? files.performanceProblem : files.scoreProblem, Chart::Mood::Problem);
    announce(chart);
    updateButtons();
    takeHeard();
}

void Window::showPerformance() {
    const auto &p = performance->performance;
    performanceCard->show(QFileInfo(performance->path).fileName(),
                          length(p.length()) + say("、", ", ") +
                              (nuance::english ? counted(qsizetype(p.sounds.size()), "note")
                                               : QString("%1音").arg(p.sounds.size())) +
                              (p.hasPedal ? say("、ペダルあり", ", with pedal") : say("、ペダルなし", ", no pedal")));
}

// A performance out of a recording belongs to the score that it fits.
void Window::placePerformance() {
    if (performance->path != homeless)
        return homeless.clear();
    if (2 * result->matched < result->strikes)
        return; // the score may be of another piece
    homeless.clear();
    auto moved = std::make_shared<PerformanceFile>(*performance);
    moved->path = putBeside(performance->path, score->path);
    if (moved->path == performance->path)
        return;
    if (rough == performance->path)
        rough = moved->path;
    performancePath = placed = moved->path;
    performance = std::move(moved);
    showPerformance();
}

void Window::fillParts() {
    const QSignalBlocker quiet(partBox);
    const auto selected = partBox->currentData();
    const auto name = partBox->currentText();
    partBox->clear();
    partBox->addItem(say("すべて", "All"), -1);
    const auto &parts = score->score->parts;
    for (std::size_t i = 0; i < parts.size(); ++i)
        if (!parts[i].drums)
            partBox->addItem(QString::fromStdString(parts[i].name), static_cast<int>(i));
    const bool several = partBox->count() > 2;
    if (several && selected.isValid() && selected.toInt() >= 0) {
        const int index = partBox->findData(selected);
        if (index > 0 && partBox->itemText(index) == name)
            partBox->setCurrentIndex(index);
    }
    partBox->setVisible(several);
    partLabel->setVisible(several);
}

Options Window::options() const {
    Options o;
    o.velocity = velocityBox->isChecked();
    o.widen = widthChoices->checkedId();
    o.tempo = tempoBox->isChecked();
    if (performance && !performance->performance.hasPedal)
        o.pedal = missingPedalBox->currentIndex() ? Options::Pedals::Always : Options::Pedals::Never;
    else if (!pedalBox->isChecked())
        o.pedal = Options::Pedals::Never;
    o.tolerance = tolerances[tempoChoices->checkedId()];
    o.firstTimeOnly = repeatBox->currentIndex() == 1;
    o.part = partBox->currentData().isValid() ? partBox->currentData().toInt() : -1;
    return o;
}

void Window::analyse() {
    if (!score || !performance || stage == Stage::Loading || stage == Stage::Saving) {
        updateButtons();
        return;
    }
    showDone(false);
    if (stage == Stage::Analysing) {
        again = true;
        updateButtons();
        return;
    }
    stage = Stage::Analysing;
    again = false;
    const auto next = options();
    const auto previous = used.part == next.part ? result : nullptr;
    result.reset();
    used = next;
    chart->setBusy(true);
    counting.stop();
    summary->setText(previous ? say("設定を反映しています…", "Applying the settings…")
                              : say("楽譜と演奏を照合しています…", "Matching the score and the performance…"));
    notes->clear();
    working.setFuture(QtConcurrent::run([score = score, performance = performance, o = used, previous] {
        Outcome<Analysis> outcome;
        outcome.value = attempt<Analysis>(outcome.problem, [&] {
            const auto &s = *score->score;
            const auto &p = performance->performance;
            return std::make_shared<const Result>(previous ? interpret(s, p, o, previous->alignment)
                                                          : nuance::analyse(s, p, o));
        });
        return outcome;
    }));
    updateButtons();
}

void Window::analysed() {
    stage = Stage::Idle;
    const auto outcome = working.result();
    result = outcome.value;
    if (again) {
        analyse();
        return;
    }
    if (result) {
        if (!told[0]) // not after a change of the settings
            goal->shine();
        placePerformance();
        showResult();
    } else {
        clearSummary();
        chart->clear(outcome.problem, Chart::Mood::Problem);
        announce(chart);
    }
    updateButtons();
}

void Window::clearSummary() {
    counting.stop();
    std::ranges::fill(told, 0);
    summary->clear();
}

void Window::showInvitation() {
    clearSummary();
    notes->clear();
    if (listener.hasSource() || !heard.isEmpty())
        chart->clear(score ? say("採譜が終わると、自動で楽譜と照合します。",
                                 "The transcription will be matched with the score as soon as it is ready.")
                           : say("採譜を待つあいだに、同じ曲の楽譜を選べます。",
                                 "While you wait, you can choose a score of the same piece."),
                     Chart::Mood::Busy);
    else
        chart->clear(score         ? say("同じ曲を演奏したMIDI、録音、動画のどれかを選んでください。",
                                         "Choose a performance of the same piece: a MIDI, a recording or a video.")
                     : performance ? say("MuseScore StudioかMuseChanの楽譜を選んでください。",
                                         "Choose a score of MuseScore Studio or MuseChan.")
                                   : say("楽譜と演奏を選ぶと、自動で音符を照合します。",
                                         "Choose a score and a performance, and their notes are matched for you."));
    repeatBox->hide();
    repeatLabel->hide();
    if (!score) {
        partBox->hide();
        partLabel->hide();
    }
    updateButtons();
}

void Window::showResult() {
    const auto &r = *result;
    auto bars = barsOf(*score->score, r);
    showNotes(joinNumbers(bars, 6));
    chart->setBars(std::move(bars), used.tempo ? static_cast<int>(r.tempos.size()) : 0, widthOf(r.touch));
    auto order = r.alignment.order;
    std::ranges::sort(order);
    const bool repeats = std::ranges::adjacent_find(order) != order.end();
    repeatBox->setVisible(repeats);
    repeatLabel->setVisible(repeats);

    showSummary(1);
    announce(summary);
    counting.set(0);
    counting.go(1, 760, Ease::Enter, [this] {
        const auto last = numbersOf(*result);
        std::ranges::copy(last, told);
    });
}

void Window::showSummary(double part) {
    if (!result)
        return;
    const auto last = numbersOf(*result);
    // As wide as at the end, so that the words around the number stand still
    const auto number = [&](std::size_t i) {
        const auto width = QString::number(last[i]).size();
        return QString::number(qRound(std::lerp(double(told[i]), double(last[i]), part)))
            .rightJustified(width, QChar(0x2007));
    };
    auto text = QString(say("<b>%1%</b>の音を照合しました。", "<b>%1%</b> of the notes matched.")).arg(number(0));
    if (used.tempo)
        text += QString(say("　再生のずれ　中央値 <b>%1 ms</b>　最大 <b>%2 ms</b>",
                            " Playback is off by a median of <b>%1 ms</b>, at most <b>%2 ms</b>."))
                    .arg(number(1), number(2));
    summary->setText(text);
}

void Window::showNotes(const QString &low) {
    QStringList lines;
    if (!low.isEmpty())
        lines << say("照合できた音が少ない小節　", "Measures with few matched notes: ") + low;
    if (!performance->performance.hasPedal)
        lines << (result->writesPedal
                      ? say("楽譜のペダルを再生から外します。", "The pedal of the score will be silent.")
                      : say("MIDIにペダルの記録がないため、楽譜のペダルを残します。",
                            "The MIDI has no pedal, so the pedal of the score stays."));
    if (performance->path == placed && QFileInfo(placed).dir() == QFileInfo(score->path).dir())
        lines << QString(say("採譜したMIDIを楽譜と同じフォルダーに保存しました　%1",
                             "The transcribed MIDI was saved next to the score: %1"))
                     .arg(QFileInfo(placed).fileName().toHtmlEscaped());
    if (performance->path == rough)
        lines << say("拍を読み取れませんでした。ペダルは聞き取ったままの位置です。",
                     "No beat was found. The pedal stays where it was heard.");
    if (score->swing)
        lines << say("楽譜にスウィングの設定があります。設定を外さないと、再生が演奏からずれます。",
                     "The score is set to swing. Playback will differ from the performance until you turn it off.");
    notes->setText(lines.join("<br>"));
}

void Window::updateButtons() {
    const auto held = focusWidget();
    const auto card = dynamic_cast<FileCard *>(held);
    const auto reason = card && !card->isFramed() ? Qt::MouseFocusReason : Qt::OtherFocusReason;
    const bool missing = performance && !performance->performance.hasPedal;
    pedalBox->setVisible(!missing);
    missingPedalBox->setVisible(missing);
    missingPedalLabel->setVisible(missing);
    const bool something = velocityBox->isChecked() || tempoBox->isChecked() ||
                           (missing ? missingPedalBox->currentIndex() != 0 : pedalBox->isChecked());
    const QStringList hints{say("短い音の間の変化も拾います。", "Follows short notes."),
                            say("打鍵の小さなずれを抑えます。", "Evens out small slips."),
                            say("数拍にわたる変化を残します。", "Spans several beats.")};
    widthRow->setEnabled(velocityBox->isChecked());
    widthHint->setText(!velocityBox->isChecked()   ? say("楽譜の強弱記号を使います。", "As in the score.")
                       : widthChoices->checkedId() ? say("小さなばらつきは目立たせません。", "Small slips stay small.")
                                                   : say("演奏の強弱のままです。", "Just as it was played."));
    tempoRow->setEnabled(tempoBox->isChecked());
    tempoHint->setText(tempoBox->isChecked() ? hints.value(tempoChoices->checkedId())
                                             : say("楽譜のテンポを使います。", "As in the score."));
    chanButton->setVisible(score && isMuseChan(score->path) && chan && !chan->found);
    clearButton->setVisible(scoreCard->hasFile() || performanceCard->hasFile());
    clearButton->setEnabled(!busy() && !listener.hasSource());
    scoreCard->setEnabled(!busy());
    performanceCard->setEnabled(!busy());
    goal->setEnabled(result && !busy() && something);
    goal->setText(stage == Stage::Saving ? say("保存しています…", "Saving…") : say("コピーを保存", "Save a copy"));
    settings->setEnabled(stage != Stage::Saving && stage != Stage::Loading);
    // Qt would hand the focus on to a button that has nothing to do with it. The window keeps it meanwhile.
    if (held && !held->isEnabled()) {
        paused = held;
        pausedBy = reason;
        setFocus(Qt::OtherFocusReason);
    } else if (paused && paused->isEnabled()) {
        if ((!focusWidget() || focusWidget() == this) && paused->isVisible())
            paused->setFocus(pausedBy); // a card has a frame only if it had one
        paused = nullptr;
    }
    const auto path = result && something && !busy() && output.isEmpty() ? freeName(score->path) : QString();
    const auto name = path.isEmpty() ? QString() : QFileInfo(path).fileName();
    target->setText(!something ? say("反映する項目を選んでください。", "Choose what to apply.")
                    : name.isEmpty() ? say("元の楽譜と同じフォルダーに保存します。", "Saves next to the score.")
                                     : target->fontMetrics().elidedText(name, Qt::ElideMiddle, 230));
    target->setToolTip(QDir::toNativeSeparators(path));
    goal->setToolTip(path.isEmpty() ? target->text() : QDir::toNativeSeparators(path));
}

void Window::write() {
    if (!result || busy() || !goal->isEnabled())
        return;
    stage = Stage::Saving;
    showDone(false);
    const auto path = freeName(score->path);
    writing.setFuture(QtConcurrent::run([score = score, result = result, o = used, path] {
        Outcome<QString> outcome;
        outcome.value = attempt<QString>(outcome.problem, [&] {
            saveScore(*score, nuance::write(*score->score, *result, o), path);
            return path;
        });
        return outcome;
    }));
    updateButtons();
}

void Window::written() {
    stage = Stage::Idle;
    const auto outcome = writing.result();
    output = outcome.value;
    if (output.isEmpty()) {
        QMessageBox box(QMessageBox::Warning, say("書き込めませんでした", "The copy was not saved"), outcome.problem,
                        QMessageBox::NoButton, this);
        box.addButton(say("閉じる", "Close"), QMessageBox::AcceptRole)->setObjectName("primary");
        box.exec();
    } else {
        showDone(true);
    }
    updateButtons();
}

void Window::showDone(bool on) {
    goal->setVisible(!on);
    target->setVisible(!on);
    doneBar->setEnabled(on);
    if (on) {
        openButton->setText(isMuseChan(output) ? say("MuseChanで開く", "Open in MuseChan")
                                               : say("保存した楽譜を開く", "Open the saved score"));
        // The end tells what has happened, so a long name gives way in its middle.
        auto room = width() - 48 - seal->width() - 8;
        for (auto button : doneBar->findChildren<QPushButton *>())
            room -= button->sizeHint().width() + 8;
        const auto name = QFileInfo(output).fileName();
        doneText->setText(
            doneText->fontMetrics().elidedText(say("保存しました　", "Saved: ") + name, Qt::ElideMiddle, room));
        doneText->setToolTip(QDir::toNativeSeparators(output));
        openButton->setToolTip(!isMuseChan(output) || !chan ? QString()
                               : chan->program.isEmpty()
                                   ? say("初回はMuseChanの実行ファイルを選びます。",
                                         "The first time, you choose the MuseChan program.")
                                   : QDir::toNativeSeparators(chan->program));
        doneBar->show();
        seal->draw();
        openButton->setFocus(Qt::OtherFocusReason);
        doneShown.go(1, 420, Ease::Enter);
        announce(doneText);
    } else {
        output.clear();
        if (!doneBar->isHidden())
            doneShown.go(0, 200, Ease::Leave, [this] { doneBar->hide(); });
    }
}

void Window::refresh() {
    if (busy())
        return;
    const auto changed = [](const auto &file) {
        const QFileInfo now(file ? file->path : QString());
        return file && now.exists() && now.lastModified() != file->changed;
    };
    const auto newScore = changed(score) ? score->path : QString();
    const auto newPerformance = changed(performance) ? performance->path : QString();
    if (!newScore.isEmpty() || !newPerformance.isEmpty())
        load(newScore, newPerformance);
}

void Window::paintEvent(QPaintEvent *) {
    QPainter p(this);
    paintBackdrop(p, this);
}

void Window::changeEvent(QEvent *event) {
    if (event->type() == QEvent::ActivationChange && isActiveWindow())
        QTimer::singleShot(0, this, [this] { refresh(); });
    QWidget::changeEvent(event);
}

void Window::closeEvent(QCloseEvent *event) {
    if (listener.hasSource()) {
        QMessageBox box(QMessageBox::NoIcon, say("採譜の途中です", "Transcription in progress"),
                        say("閉じると、ここまでの採譜は残りません。", "If you close now, the transcription is lost."),
                        QMessageBox::NoButton, this);
        box.addButton(say("採譜を続ける", "Continue"), QMessageBox::RejectRole)->setObjectName("primary");
        auto leave = box.addButton(say("やめて閉じる", "Stop and close"), QMessageBox::DestructiveRole);
        box.exec();
        if (box.clickedButton() != leave)
            return event->ignore();
        listener.cancel();
    }
    writing.waitForFinished(); // a score that is being stored is not given up
    storeSettings();
    QWidget::closeEvent(event);
}

void Window::storeSettings() const {
    QSettings stored;
    stored.setValue("window", saveGeometry());
    stored.setValue("dark", theme().dark);
    stored.setValue("velocity", velocityBox->isChecked());
    stored.setValue("tempo", tempoBox->isChecked());
    stored.setValue("pedal", pedalBox->isChecked());
    stored.setValue("widen", widthChoices->checkedId());
    stored.setValue("tolerance", tempoChoices->checkedId());
    stored.setValue("repeats", repeatBox->currentIndex());
}

QStringList filesOf(const QMimeData *data) {
    QStringList files;
    for (const auto &url : data->urls())
        if (url.isLocalFile())
            files << url.toLocalFile();
    return files;
}

void Window::dragEnterEvent(QDragEnterEvent *event) {
    const auto files = filesOf(event->mimeData());
    const bool forScore = std::ranges::any_of(files, isScore),
               forPerformance = !listener.hasSource() &&
                                (std::ranges::any_of(files, isPerformance) || std::ranges::any_of(files, isSound) ||
                                 readLink(event->mimeData()->text()));
    if (busy() || (!forScore && !forPerformance))
        return;
    scoreCard->setWanted(forScore);
    performanceCard->setWanted(forPerformance);
    event->acceptProposedAction();
}

void Window::dragLeaveEvent(QDragLeaveEvent *) {
    scoreCard->setWanted(false);
    performanceCard->setWanted(false);
}

void Window::dropEvent(QDropEvent *event) {
    dragLeaveEvent(nullptr);
    // The program that the file comes from must not wait for this one.
    QTimer::singleShot(0, this, [this, files = filesOf(event->mimeData()), text = event->mimeData()->text()] {
        if (files.isEmpty())
            askLink(text);
        else
            take(files);
    });
    event->acceptProposedAction();
}
