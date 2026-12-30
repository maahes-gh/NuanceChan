#include "window.h"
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
        problem = "メモリーが足りません。ほかのアプリを閉じてからやり直してください。";
    } catch (const std::exception &) {
        problem = "予期しない問題が起きました。別のファイルでも起きるか確かめてください。";
    }
    return T{};
}

QString length(double seconds) {
    const int all = qRound(seconds);
    return QString("%1分%2秒").arg(all / 60).arg(all % 60, 2, 10, QChar('0'));
}

// "12、40～43"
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
            groups << (first == i ? from : from + "～" + to);
        else
            ++more;
    }
    if (groups.isEmpty())
        return {};
    return groups.join("、") + "小節" + (more ? QString("、ほか%1か所").arg(more) : QString());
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

Window::Window(QNetworkAccessManager *network)
    : updates(network), listener(network), chart(new Chart),
      doneShown(this, 0, [this] { doneBar->setMaximumHeight(qRound(doneHeight * doneShown.now())); }) {
    setWindowTitle("NuanceChan");
    setAcceptDrops(true);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 14, 24, 18);
    layout->setSpacing(0);
    layout->addWidget(makeHeader());
    layout->addSpacing(12);

    auto cards = new QHBoxLayout;
    cards->setSpacing(16);
    scoreCard = new FileCard(Shape::Score, "楽譜", ".msczchan  /  .mscz  /  .mscx");
    performanceCard = new FileCard(Shape::Performance, "演奏のMIDI", ".mid  /  .midi");
    scoreCard->setObjectName("score");
    performanceCard->setObjectName("performance");
    linkButton = performanceCard->addButton("動画のリンク…");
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
    layout->addWidget(makeFooter());
    layout->addWidget(makeDone());

    connect(scoreCard, &QPushButton::clicked, this, [this] { choose(true); });
    connect(performanceCard, &QPushButton::clicked, this, [this] {
        if (!listener.hasVideo())
            choose(false);
    });
    followListener();
    connect(&loading, &QFutureWatcherBase::finished, this, [this] { loaded(); });
    connect(&working, &QFutureWatcherBase::finished, this, [this] { analysed(); });
    connect(&writing, &QFutureWatcherBase::finished, this, [this] { written(); });

    QSettings stored;
    velocityBox->setChecked(stored.value("velocity", true).toBool());
    tempoBox->setChecked(stored.value("tempo", true).toBool());
    pedalBox->setChecked(stored.value("pedal", true).toBool());
    tempoChoices->button(qBound(0, stored.value("tolerance", 1).toInt(), 2))->setChecked(true);
    repeatBox->setCurrentIndex(qBound(0, stored.value("repeats", 0).toInt(), 1));
    for (auto box : {velocityBox, tempoBox, pedalBox})
        connect(box, &QCheckBox::toggled, this, [this] { analyse(); });
    connect(tempoChoices, &QButtonGroup::idToggled, this, [this](int, bool on) {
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
    updates.start();
}

QWidget *Window::makeHeader() {
    auto header = new QWidget;
    auto row = new QHBoxLayout(header);
    row->setContentsMargins(0, 0, 0, 0);
    wordmark = new QLabel;
    wordmark->setAccessibleName("NuanceChan");
    themeButton = new IconButton(Shape::Sun, "明るい画面にする");
    themeButton->setObjectName("icon");
    connect(themeButton, &QPushButton::clicked, this, [this] { setDark(!theme().dark, true); });
    auto about = new IconButton(Shape::Info, "このアプリについて");
    about->setAccessibleDescription("バージョンと更新の確認");
    connect(about, &QPushButton::clicked, this, [this] { showAbout(); });
    row->addWidget(wordmark);
    row->addStretch();
    auto available = new QPushButton("更新あり");
    available->setObjectName("updateAvailable");
    available->hide();
    connect(available, &QPushButton::clicked, this, &Window::showAbout);
    connect(&updates, &Updates::changed, this, [this, available] {
        const bool newer = updates.state() == Updates::State::Available;
        if (newer) {
            const auto message = QString("バージョン%1が公開されています。").arg(updates.latest().version.toString());
            available->setToolTip(message);
            available->setAccessibleDescription(message);
        }
        available->setVisible(newer);
    });
    row->addWidget(available);
    chanButton = new QPushButton("MuseChanを指定…");
    chanButton->setObjectName("musechan");
    chanButton->setToolTip("保存した.msczchanを開くアプリを選びます。");
    connect(chanButton, &QPushButton::clicked, this, [this] { chooseMuseChan(); });
    row->addWidget(chanButton);
    clearButton = new QPushButton("選択をクリア");
    clearButton->setObjectName("clear");
    clearButton->setToolTip("楽譜とMIDIの選択を解除します。ファイルは残ります。");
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
    velocityBox = new Check("ベロシティ");
    tempoBox = new Check("テンポ");
    pedalBox = new Check("ペダル");
    velocityBox->setToolTip("強弱記号と松葉を再生から外し、演奏の強さを音符に書き込みます。");
    tempoBox->setToolTip("テンポ、rit.、フェルマータを再生から外し、見えないテンポ記号を書き込みます。");
    pedalBox->setToolTip("楽譜のペダルを再生から外し、見えないペダル線を書き込みます。");
    missingPedalBox = new Choice;
    missingPedalBox->setObjectName("missingPedal");
    missingPedalBox->addItems({"楽譜のまま", "再生から外す"});
    missingPedalBox->setAccessibleName("MIDIに記録がないときのペダル");
    repeatBox = new Choice;
    repeatBox->addItems({"平均", "1回目"});
    repeatBox->setToolTip("反復で2回以上弾いた音符に、どの演奏を書き込むかを選びます。");
    partBox = new Choice;
    partBox->setObjectName("part");
    partBox->setToolTip("演奏のMIDIと照合するパートを選びます。");
    partBox->setMaximumWidth(150);
    grid->addWidget(field("反映する項目", velocityBox), 0, 0);
    grid->addLayout(row, 0, 1);
    grid->setColumnStretch(1, 1);
    for (auto box : {velocityBox, tempoBox, pedalBox})
        row->addWidget(box);
    missingPedalLabel = field("ペダル", missingPedalBox);
    row->addWidget(missingPedalLabel);
    row->addWidget(missingPedalBox);
    row->addStretch();
    partLabel = field("パート", partBox);
    row->addWidget(partLabel);
    row->addWidget(partBox);
    auto lower = new QHBoxLayout;
    lower->setSpacing(12);
    tempoRow = new QWidget;
    tempoRow->setObjectName("tempoChoices");
    auto choices = new QHBoxLayout(tempoRow);
    choices->setContentsMargins(0, 0, 0, 0);
    choices->setSpacing(0);
    tempoChoices = new QButtonGroup(this);
    const QStringList labels{"細かい", "標準", "なめらか"};
    for (int i = 0; i < labels.size(); ++i) {
        auto button = new QRadioButton(labels[i]);
        button->setCursor(Qt::PointingHandCursor);
        button->setObjectName(QString("pace%1").arg(i));
        button->setAccessibleName("テンポの変化 " + labels[i]);
        tempoChoices->addButton(button, i);
        choices->addWidget(button);
    }
    grid->addWidget(field("テンポの変化", tempoChoices->button(0)), 1, 0);
    grid->addLayout(lower, 1, 1);
    lower->addWidget(tempoRow);
    tempoHint = new QLabel;
    tempoHint->setObjectName("detail");
    lower->addWidget(tempoHint);
    lower->addStretch();
    repeatLabel = field("反復", repeatBox);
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
    goal = new QPushButton("コピーを保存");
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
    auto another = new QPushButton("もう1部保存");
    another->setObjectName("another");
    connect(another, &QPushButton::clicked, this, [this] { write(); });
    auto folder = new QPushButton("保存先を開く");
    openButton = new QPushButton("保存した楽譜を開く");
    openButton->setObjectName("open");
    connect(folder, &QPushButton::clicked, this, [this] {
        QProcess explorer;
        explorer.setProgram("explorer.exe");
        explorer.setNativeArguments("/select,\"" + QDir::toNativeSeparators(output) + "\"");
        explorer.startDetached();
    });
    connect(openButton, &QPushButton::clicked, this, [this] { openSaved(); });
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
    QFont mark("Segoe UI", 18, QFont::Bold);
    mark.setLetterSpacing(QFont::AbsoluteSpacing, -.8);
    wordmark->ensurePolished(); // the style sheet would take the font away afterwards
    wordmark->setFont(mark);
    wordmark->setText(QString("NuanceChan<span style='color:%1'>.</span>").arg(theme().gold.name()));
    themeButton->setShape(dark ? Shape::Sun : Shape::Moon, dark ? "明るい画面にする" : "暗い画面にする");
    update();
    if (before)
        before->open();
}

void Window::choose(bool wantsScore) {
    QSettings stored;
    const auto path = QFileDialog::getOpenFileName(
        this, wantsScore ? "楽譜を選ぶ" : "演奏を選ぶ",
        stored.value("folder", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString(),
        wantsScore ? "MuseScore Studio・MuseChanの楽譜 (*.msczchan *.mscz *.mscx)" : "MIDI (*.mid *.midi)");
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
    scoreCard->invite();
    performanceCard->invite();
    showInvitation();
    scoreCard->setFocus(Qt::TabFocusReason);
}

QString Window::chooseMuseChan() {
    QSettings stored;
    const auto path = QFileDialog::getOpenFileName(this, "MuseChanの実行ファイルを選ぶ",
                                                   stored.value("musechan").toString(), "アプリ (*.exe)");
    if (!path.isEmpty())
        stored.setValue("musechan", path);
    return path;
}

void Window::openSaved() {
    if (isMuseChan(output)) {
        auto app = QSettings().value("musechan").toString();
        if (!QFileInfo(app).isFile())
            app = chooseMuseChan();
        if (app.isEmpty() || QProcess::startDetached(app, {output}))
            return;
        doneText->setText("「MuseChanを指定…」でアプリを選び直してください。");
    } else if (!QDesktopServices::openUrl(QUrl::fromLocalFile(output))) {
        doneText->setText("「保存先を開く」から楽譜を開いてください。");
    }
    announce(doneText);
}

void Window::take(const QStringList &files) {
    if (busy())
        return;
    const bool listening = listener.hasVideo();
    QString newScore, newPerformance;
    for (const auto &file : files) {
        if (newScore.isEmpty() && isScore(file))
            newScore = file;
        if (newPerformance.isEmpty() && !listening && isPerformance(file))
            newPerformance = file;
    }
    if (newScore.isEmpty() && newPerformance.isEmpty()) {
        if (!files.isEmpty() && !result && !listening)
            chart->clear("使えるのは楽譜(.msczchan、.mscz、.mscx)とMIDI(.mid、.midi)です。", true);
        return;
    }
    // One file is enough when the other one lies beside it. A pair of the same name
    // makes room for the next pair, but a file that was chosen by itself stays.
    const auto base = [](const QString &path) {
        const QFileInfo file(path);
        return file.absolutePath() + "/" + file.completeBaseName();
    };
    const bool pair = score && performance && base(score->path).compare(base(performance->path), Qt::CaseInsensitive) == 0;
    if (newPerformance.isEmpty() && !listening && (!performance || pair))
        newPerformance = partner(newScore, {".mid", ".midi"});
    if (newScore.isEmpty() && (!score || pair))
        newScore = partner(newPerformance, {".msczchan", ".mscz", ".mscx"});
    QSettings().setValue("folder", QFileInfo(newScore.isEmpty() ? newPerformance : newScore).path());
    load(newScore, newPerformance);
}

void Window::load(const QString &scorePath, const QString &performancePath) {
    stage = Stage::Loading;
    showDone(false);
    if (!performancePath.isEmpty() && (!performance || performancePath != performance->path)) {
        const QSignalBlocker quiet(missingPedalBox);
        missingPedalBox->setCurrentIndex(0);
    }
    if (!scorePath.isEmpty()) {
        // Keep the selection while the same score is being reloaded.
        if (!score || scorePath != score->path) {
            const QSignalBlocker quiet(partBox);
            partBox->clear();
        }
        score.reset();
        partBox->hide();
        partLabel->hide();
    }
    repeatBox->hide();
    repeatLabel->hide();
    if (!performancePath.isEmpty())
        performance.reset();
    result.reset();
    chart->clear("ファイルを読み込んでいます…");
    summary->clear();
    notes->clear();
    loading.setFuture(QtConcurrent::run([scorePath, performancePath] {
        Loaded files;
        if (!scorePath.isEmpty())
            files.score = attempt<decltype(files.score)>(files.scoreProblem, [&] { return openScore(scorePath); });
        if (!performancePath.isEmpty())
            files.performance = attempt<decltype(files.performance)>(
                files.performanceProblem, [&] { return openPerformance(performancePath); });
        return files;
    }));
    if (!scorePath.isEmpty())
        scoreCard->show(QFileInfo(scorePath).fileName(), "読み込んでいます…");
    if (!performancePath.isEmpty())
        performanceCard->show(QFileInfo(performancePath).fileName(), "読み込んでいます…");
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
                        QString("%1小節、%2音").arg(s.measures.size()).arg(sounding));
        fillParts();
    }
    if (files.performance) {
        performance = files.performance;
        const auto &p = performance->performance;
        performanceCard->show(QFileInfo(performance->path).fileName(),
                              QString("%1、%2音、ペダル%3")
                                  .arg(length(p.length()))
                                  .arg(p.sounds.size())
                                  .arg(p.hasPedal ? "あり" : "なし"));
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
    summary->clear();
    chart->clear(files.scoreProblem.isEmpty() ? files.performanceProblem : files.scoreProblem, true);
    announce(chart);
    updateButtons();
    takeHeard();
}

void Window::fillParts() {
    const QSignalBlocker quiet(partBox);
    const auto selected = partBox->currentData();
    const auto name = partBox->currentText();
    partBox->clear();
    partBox->addItem("すべて", -1);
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
    summary->setText(previous ? "設定を反映しています…" : "楽譜と演奏を照合しています…");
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
        showResult();
    } else {
        summary->clear();
        chart->clear(outcome.problem, true);
        announce(chart);
    }
    updateButtons();
}

void Window::showInvitation() {
    summary->clear();
    notes->clear();
    if (listener.hasVideo())
        chart->clear(score ? "採譜が終わると、自動で楽譜と照合します。" : "採譜を待つあいだに、同じ曲の楽譜を選べます。");
    else
        chart->clear(score         ? "同じ曲を演奏したMIDIか、動画のリンクを選んでください。"
                     : performance ? "MuseScore StudioかMuseChanの楽譜を選んでください。"
                                   : "楽譜とMIDIを選ぶと、自動で音符を照合します。");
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
    chart->setBars(std::move(bars), used.tempo ? static_cast<int>(r.tempos.size()) : 0);
    auto order = r.alignment.order;
    std::ranges::sort(order);
    const bool repeats = std::ranges::adjacent_find(order) != order.end();
    repeatBox->setVisible(repeats);
    repeatLabel->setVisible(repeats);

    auto text = QString("<b>%1%</b>の音を照合しました。").arg(100 * r.matched / qMax(1, r.strikes));
    if (used.tempo)
        text += QString("　再生のずれ　中央値 <b>%1 ms</b>　最大 <b>%2 ms</b>")
                    .arg(qRound(r.typicalError * 1000))
                    .arg(qRound(r.largestError * 1000));
    summary->setText(text);
    announce(summary);
}

void Window::showNotes(const QString &low) {
    QStringList lines;
    if (!low.isEmpty())
        lines << "照合できた音が少ない小節　" + low;
    if (!performance->performance.hasPedal)
        lines << (result->writesPedal ? "楽譜のペダルを再生から外します。"
                                      : "MIDIにペダルの記録がないため、楽譜のペダルを残します。");
    if (performance->path == rough)
        lines << "この動画からは拍を読み取れませんでした。ペダルは聞き取ったままの位置です。";
    if (score->swing)
        lines << "楽譜にスウィングの設定があります。設定を外さないと、再生が演奏からずれます。";
    notes->setText(lines.join("<br>"));
}

void Window::updateButtons() {
    const bool missing = performance && !performance->performance.hasPedal;
    pedalBox->setVisible(!missing);
    missingPedalBox->setVisible(missing);
    missingPedalLabel->setVisible(missing);
    const bool something = velocityBox->isChecked() || tempoBox->isChecked() ||
                           (missing ? missingPedalBox->currentIndex() != 0 : pedalBox->isChecked());
    const QStringList hints{"短い音の間の変化も拾います。", "打鍵の小さなずれを抑えます。", "数拍にわたる変化を残します。"};
    tempoRow->setEnabled(tempoBox->isChecked());
    tempoHint->setText(tempoBox->isChecked() ? hints.value(tempoChoices->checkedId()) : "楽譜のテンポを使います。");
    chanButton->setVisible(score && isMuseChan(score->path));
    clearButton->setVisible(scoreCard->hasFile() || performanceCard->hasFile());
    clearButton->setEnabled(!busy() && !listener.hasVideo());
    scoreCard->setEnabled(!busy());
    performanceCard->setEnabled(!busy());
    goal->setEnabled(result && !busy() && something);
    goal->setText(stage == Stage::Saving ? "保存しています…" : "コピーを保存");
    settings->setEnabled(stage != Stage::Saving && stage != Stage::Loading);
    const auto path = result && something && !busy() && output.isEmpty() ? freeName(score->path) : QString();
    const auto name = path.isEmpty() ? QString() : QFileInfo(path).fileName();
    target->setText(!something ? "反映する項目を選んでください。"
                    : name.isEmpty() ? "元の楽譜と同じフォルダーに保存します。"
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
        QMessageBox box(QMessageBox::Warning, "書き込めませんでした", outcome.problem, QMessageBox::NoButton, this);
        box.addButton("閉じる", QMessageBox::AcceptRole)->setObjectName("primary");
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
        // The end tells what has happened, so a long name gives way in its middle.
        const auto room = width() - 420;
        const auto name = QFileInfo(output).fileName();
        doneText->setText(doneText->fontMetrics().elidedText("保存しました　" + name, Qt::ElideMiddle, room));
        doneText->setToolTip(QDir::toNativeSeparators(output));
        openButton->setText(isMuseChan(output) ? "MuseChanで開く" : "保存した楽譜を開く");
        openButton->setToolTip(isMuseChan(output) ? "初回はMuseChanの実行ファイルを選びます。" : "");
        doneBar->show();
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

void Window::paintEvent(QPaintEvent *) { paintBackdrop(this); }

void Window::changeEvent(QEvent *event) {
    if (event->type() == QEvent::ActivationChange && isActiveWindow())
        QTimer::singleShot(0, this, [this] { refresh(); });
    QWidget::changeEvent(event);
}

void Window::closeEvent(QCloseEvent *event) {
    if (listener.hasVideo()) {
        QMessageBox box(QMessageBox::NoIcon, "採譜の途中です", "閉じると、ここまでの採譜は残りません。",
                        QMessageBox::NoButton, this);
        box.addButton("採譜を続ける", QMessageBox::RejectRole)->setObjectName("primary");
        auto leave = box.addButton("やめて閉じる", QMessageBox::DestructiveRole);
        box.exec();
        if (box.clickedButton() != leave)
            return event->ignore();
        listener.cancel();
    }
    writing.waitForFinished(); // a score that is being stored is not given up
    QSettings stored;
    stored.setValue("window", saveGeometry());
    stored.setValue("dark", theme().dark);
    stored.setValue("velocity", velocityBox->isChecked());
    stored.setValue("tempo", tempoBox->isChecked());
    stored.setValue("pedal", pedalBox->isChecked());
    stored.setValue("tolerance", tempoChoices->checkedId());
    stored.setValue("repeats", repeatBox->currentIndex());
    QWidget::closeEvent(event);
}

static QStringList filesOf(const QMimeData *data) {
    QStringList files;
    for (const auto &url : data->urls())
        if (url.isLocalFile())
            files << url.toLocalFile();
    return files;
}

void Window::dragEnterEvent(QDragEnterEvent *event) {
    const auto files = filesOf(event->mimeData());
    const bool forScore = std::ranges::any_of(files, isScore),
               forPerformance = !listener.hasVideo() &&
                                (std::ranges::any_of(files, isPerformance) || readLink(event->mimeData()->text()));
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
