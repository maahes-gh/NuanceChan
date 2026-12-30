#include "window.h"
#include "theme.h"
#include <QAccessible>
#include <QApplication>
#include <QBoxLayout>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QMessageBox>
#include <QMimeData>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QtConcurrentRun>

using namespace nuance;

namespace {
// Lets a screen reader tell what has changed.
void announce(QWidget *widget) {
    QAccessibleEvent event(widget, QAccessible::Alert);
    QAccessible::updateAccessibility(&event);
}

constexpr double tolerances[] = {.01, .02, .05};
constexpr int doneHeight = 58;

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
    for (std::size_t i = 0; i < score.measures.size(); ++i) {
        const auto &m = result.measures[i];
        bars.push_back({score.measures[i].number, m.bpm > 0, m.bpm, m.velocity, m.soft, m.loud, m.strikes, m.matched});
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

Window::Window()
    : chart(new Chart), doneShown(this, 0, [this] { doneBar->setMaximumHeight(qRound(doneHeight * doneShown.now())); }) {
    setWindowTitle("NuanceChan");
    setAcceptDrops(true);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 16, 24, 20);
    layout->setSpacing(0);
    layout->addWidget(makeHeader());
    layout->addSpacing(12);

    auto cards = new QHBoxLayout;
    cards->setSpacing(16);
    scoreCard = new FileCard(Shape::Score, "楽譜", "MuseScoreの楽譜をここにドロップ");
    performanceCard = new FileCard(Shape::Performance, "演奏", "演奏のMIDIをここにドロップ");
    scoreCard->setObjectName("score");
    performanceCard->setObjectName("performance");
    cards->addWidget(scoreCard);
    cards->addWidget(performanceCard);
    layout->addLayout(cards);
    layout->addSpacing(16);
    chart->setObjectName("chart");
    layout->addWidget(chart, 1);
    layout->addSpacing(12);
    layout->addWidget(makeDone());
    layout->addWidget(makeSettings());
    layout->addSpacing(16);
    layout->addWidget(makeFooter());

    connect(scoreCard, &QPushButton::clicked, this, [this] { choose(true); });
    connect(performanceCard, &QPushButton::clicked, this, [this] { choose(false); });
    connect(&loading, &QFutureWatcherBase::finished, this, [this] { loaded(); });
    connect(&working, &QFutureWatcherBase::finished, this, [this] { analysed(); });
    connect(&writing, &QFutureWatcherBase::finished, this, [this] { written(); });

    QSettings stored;
    velocityBox->setChecked(stored.value("velocity", true).toBool());
    tempoBox->setChecked(stored.value("tempo", true).toBool());
    pedalBox->setChecked(stored.value("pedal", true).toBool());
    toleranceBox->setCurrentIndex(qBound(0, stored.value("tolerance", 1).toInt(), 2));
    repeatBox->setCurrentIndex(qBound(0, stored.value("repeats", 0).toInt(), 1));
    for (auto box : {velocityBox, tempoBox, pedalBox})
        connect(box, &QCheckBox::toggled, this, [this] { analyse(); });
    for (auto box : {toleranceBox, repeatBox, partBox})
        connect(box, &QComboBox::currentIndexChanged, this, [this] { analyse(); });

    resize(1000, 760);
    setMinimumSize(720, 620);
    restoreGeometry(stored.value("window").toByteArray());
    setDark(stored.value("dark", true).toBool(), false);
    showInvitation();
    scoreCard->setFocus(Qt::MouseFocusReason); // without a frame until a key is used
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
    connect(about, &QPushButton::clicked, this, [this] { showAbout(); });
    row->addWidget(wordmark);
    row->addStretch();
    row->addWidget(themeButton);
    row->addWidget(about);
    return header;
}

QWidget *Window::makeSettings() {
    settings = new QWidget;
    auto row = new QHBoxLayout(settings);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);
    velocityBox = new Check("ベロシティ");
    tempoBox = new Check("テンポ");
    pedalBox = new Check("ペダル");
    velocityBox->setToolTip("強弱記号と松葉を再生から外し、演奏の強さを音符に書き込みます。");
    tempoBox->setToolTip("テンポ、rit.、フェルマータを再生から外し、見えないテンポ記号を書き込みます。");
    pedalBox->setToolTip("楽譜のペダルを再生から外し、見えないペダル線を書き込みます。");
    toleranceBox = new Choice;
    toleranceBox->addItems({"細かい", "標準", "なめらか"});
    toleranceBox->setToolTip("再生のずれを抑えるほど、テンポ記号が増えます。\n細かい: 10ミリ秒まで\n"
                             "標準: 20ミリ秒まで\nなめらか: 50ミリ秒まで");
    repeatBox = new Choice;
    repeatBox->addItems({"平均", "1回目"});
    repeatBox->setToolTip("反復で2回以上弾いた音符に、どの演奏を書き込むかを選びます。");
    partBox = new Choice;
    partBox->setToolTip("演奏のMIDIと照合するパートを選びます。");
    partBox->setMaximumWidth(150);
    row->addWidget(field("書き込むもの", velocityBox));
    row->addSpacing(4);
    for (auto box : {velocityBox, tempoBox, pedalBox})
        row->addWidget(box);
    row->addStretch();
    const auto add = [&](const QString &text, Choice *box) {
        auto label = field(text, box);
        label->setContentsMargins(16, 0, 0, 0); // goes away together with the label
        row->addWidget(label);
        row->addWidget(box);
        return label;
    };
    add("テンポの細かさ", toleranceBox);
    repeatLabel = add("反復", repeatBox);
    partLabel = add("パート", partBox);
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
    notes->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    connect(notes, &QLabel::linkActivated, this, [this](const QString &link) {
        silencePedal = link == "silence";
        analyse();
    });
    row->addLayout(words, 1);
    auto finish = new QVBoxLayout;
    finish->setSpacing(6);
    goal = new QPushButton("楽譜に書き込む");
    goal->setObjectName("goal");
    connect(goal, &QPushButton::clicked, this, [this] { write(); });
    target = new QLabel;
    target->setObjectName("detail");
    target->setAlignment(Qt::AlignRight);
    finish->addWidget(goal, 0, Qt::AlignRight);
    finish->addWidget(target);
    row->addLayout(finish);
    footer->setMinimumHeight(78);
    return footer;
}

// Slides in between the chart and the settings when a score has been written.
QWidget *Window::makeDone() {
    doneBar = new QWidget;
    auto row = new QHBoxLayout(doneBar);
    row->setContentsMargins(0, 0, 0, 16);
    row->setSpacing(8);
    doneText = new QLabel;
    doneText->setObjectName("summary");
    doneText->setTextFormat(Qt::PlainText);
    auto folder = new QPushButton("フォルダーを開く");
    openButton = new QPushButton("楽譜を開く");
    openButton->setObjectName("primary");
    connect(folder, &QPushButton::clicked, this, [this] {
        QProcess explorer;
        explorer.setProgram("explorer.exe");
        explorer.setNativeArguments("/select,\"" + QDir::toNativeSeparators(output) + "\"");
        explorer.startDetached();
    });
    connect(openButton, &QPushButton::clicked, this, [this] {
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(output)))
            doneText->setText("楽譜を開けませんでした。フォルダーからMuseScoreで開いてください。");
    });
    row->addWidget(doneText, 1);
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
    showNotes(); // its links have a colour of their own
    update();
    if (before)
        before->open();
}

void Window::showAbout() {
    QMessageBox box(this);
    box.setWindowTitle("NuanceChanについて");
    box.setTextFormat(Qt::RichText);
    box.setText(QString("<b>NuanceChan %1</b><br>作者: Maahes").arg(QApplication::applicationVersion()));
    box.setInformativeText("GNU GPL バージョン3のもとで配布する自由ソフトウェアです。保証はありません。"
                           "画面の表示にQt(LGPL バージョン3)を使っています。"
                           "ライセンスの全文は、インストール先のlicensesフォルダーにあります。");
    auto close = box.addButton("閉じる", QMessageBox::AcceptRole);
    close->setObjectName("primary");
    box.setDefaultButton(close);
    box.exec();
}

void Window::choose(bool wantsScore) {
    QSettings stored;
    const auto path = QFileDialog::getOpenFileName(
        this, wantsScore ? "楽譜を選ぶ" : "演奏を選ぶ",
        stored.value("folder", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString(),
        wantsScore ? "MuseScoreの楽譜 (*.mscz *.mscx)" : "MIDI (*.mid *.midi)");
    if (!path.isEmpty())
        take({path});
}

void Window::take(const QStringList &files) {
    if (busy())
        return;
    QString newScore, newPerformance;
    for (const auto &file : files) {
        if (newScore.isEmpty() && isScore(file))
            newScore = file;
        if (newPerformance.isEmpty() && isPerformance(file))
            newPerformance = file;
    }
    if (newScore.isEmpty() && newPerformance.isEmpty()) {
        if (!files.isEmpty() && !result)
            chart->clear("使えるのは、MuseScoreの楽譜(.mscz、.mscx)とMIDI(.mid、.midi)です。", true);
        return;
    }
    // One file is enough when the other one lies beside it. A pair of the same name
    // makes room for the next pair, but a file that was chosen by itself stays.
    const bool pair = score && performance &&
                      QFileInfo(score->path).completeBaseName() == QFileInfo(performance->path).completeBaseName();
    if (newPerformance.isEmpty() && (!performance || pair))
        newPerformance = partner(newScore, {".mid", ".midi"});
    if (newScore.isEmpty() && (!score || pair))
        newScore = partner(newPerformance, {".mscz", ".mscx"});
    QSettings().setValue("folder", QFileInfo(newScore.isEmpty() ? newPerformance : newScore).path());
    load(newScore, newPerformance);
}

void Window::load(const QString &scorePath, const QString &performancePath) {
    showDone(false);
    if (!scorePath.isEmpty())
        score.reset();
    if (!performancePath.isEmpty())
        performance.reset();
    result.reset();
    chart->setBusy(true);
    summary->setText("ファイルを読み込んでいます…");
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
        silencePedal = false;
        if (score && performance)
            analyse();
        else
            showInvitation();
        return;
    }
    if (!files.scoreProblem.isEmpty())
        scoreCard->showProblem(scoreCard->toolTip());
    if (!files.performanceProblem.isEmpty())
        performanceCard->showProblem(performanceCard->toolTip());
    summary->clear();
    chart->clear(files.scoreProblem.isEmpty() ? files.performanceProblem : files.scoreProblem, true);
    announce(chart);
    updateButtons();
}

void Window::fillParts() {
    const QSignalBlocker quiet(partBox);
    partBox->clear();
    partBox->addItem("すべて", -1);
    const auto &parts = score->score->parts;
    for (std::size_t i = 0; i < parts.size(); ++i)
        if (!parts[i].drums)
            partBox->addItem(QString::fromStdString(parts[i].name), static_cast<int>(i));
    const bool several = partBox->count() > 2;
    partBox->setVisible(several);
    partLabel->setVisible(several);
}

Options Window::options() const {
    Options o;
    o.velocity = velocityBox->isChecked();
    o.tempo = tempoBox->isChecked();
    o.pedal = !pedalBox->isChecked() ? Options::Pedals::Never
              : silencePedal         ? Options::Pedals::Always
                                     : Options::Pedals::WhenPlayed;
    o.tolerance = tolerances[qMax(0, toleranceBox->currentIndex())];
    o.firstTimeOnly = repeatBox->currentIndex() == 1;
    o.part = partBox->currentData().isValid() ? partBox->currentData().toInt() : -1;
    return o;
}

void Window::analyse() {
    if (!score || !performance || loading.isRunning() || writing.isRunning())
        return;
    showDone(false);
    if (working.isRunning()) {
        again = true;
        return;
    }
    again = false;
    used = options();
    chart->setBusy(true);
    summary->setText("楽譜と演奏を照合しています…");
    notes->clear();
    working.setFuture(QtConcurrent::run([score = score, performance = performance, o = used] {
        Outcome<Analysis> outcome;
        outcome.value = attempt<Analysis>(outcome.problem, [&] {
            return std::make_shared<const Result>(nuance::analyse(*score->score, performance->performance, o));
        });
        return outcome;
    }));
    updateButtons();
}

void Window::analysed() {
    if (again) {
        analyse();
        return;
    }
    const auto outcome = working.result();
    result = outcome.value;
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
    chart->clear(score         ? "演奏のMIDIを加えると、楽譜と照合します。"
                 : performance ? "MuseScoreの楽譜を加えると、演奏と照合します。"
                               : "楽譜どおりの平らな再生に、演奏の強弱と揺れを移します。");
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
    chart->setBars(barsOf(*score->score, r));
    auto order = r.alignment.order;
    std::ranges::sort(order);
    const bool repeats = std::ranges::adjacent_find(order) != order.end();
    repeatBox->setVisible(repeats);
    repeatLabel->setVisible(repeats);

    auto text = QString("<b>%1%</b>の音を演奏と照合しました。").arg(100 * r.matched / qMax(1, r.strikes));
    if (used.tempo)
        text += QString("再生のずれは、ふだん<b>%1ミリ秒</b>、最大<b>%2ミリ秒</b>になります。")
                    .arg(qRound(r.typicalError * 1000))
                    .arg(qRound(r.largestError * 1000));
    summary->setText(text);
    announce(summary);
    showNotes();
}

void Window::showNotes() {
    if (!result) {
        notes->clear();
        return;
    }
    QStringList lines;
    const auto low = joinNumbers(barsOf(*score->score, *result), 6);
    if (!low.isEmpty())
        lines << "照合できた音が少ない所: " + low;
    const auto link = [](const QString &name, const QString &text) {
        return QString("<a href='%1' style='color:%2'>%3</a>").arg(name, theme().sign.name(), text);
    };
    if (used.pedal == Options::Pedals::WhenPlayed && !result->writesPedal)
        lines << "MIDIにペダルの記録がないため、楽譜のペダルを残します。" + link("silence", "残さず再生から外す");
    else if (used.pedal == Options::Pedals::Always && result->pedals.empty())
        lines << "楽譜のペダルを再生から外します。" + link("keep", "ペダルを残す");
    if (score->swing)
        lines << "楽譜にスウィングの設定があります。設定を外さないと、再生が演奏からずれます。";
    notes->setText(lines.join("<br>"));
}

void Window::updateButtons() {
    const bool something = velocityBox->isChecked() || tempoBox->isChecked() || pedalBox->isChecked();
    goal->setEnabled(result && !busy() && something);
    goal->setText(writing.isRunning() ? "書き込んでいます…" : "楽譜に書き込む");
    settings->setEnabled(!writing.isRunning());
    const auto name = result ? QFileInfo(freeName(score->path)).fileName() : QString();
    target->setText(!result ? "" : target->fontMetrics().elidedText("保存先: " + name, Qt::ElideMiddle, 300));
    target->setToolTip(name);
}

void Window::write() {
    if (!result || busy())
        return;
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
    if (on) {
        // The end tells what has happened, so a long name gives way in its middle.
        const auto room = width() - 420;
        const auto name = QFileInfo(output).fileName();
        doneText->setText(QString("「%1」に書き込みました。")
                              .arg(doneText->fontMetrics().elidedText(name, Qt::ElideMiddle, room)));
        doneText->setToolTip(name);
        doneBar->show();
        openButton->setFocus(Qt::OtherFocusReason);
        doneShown.go(1, 420, Ease::Enter);
        announce(doneText);
    } else if (doneShown.now() > 0) {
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
    writing.waitForFinished(); // a score that is being stored is not given up
    QSettings stored;
    stored.setValue("window", saveGeometry());
    stored.setValue("dark", theme().dark);
    stored.setValue("velocity", velocityBox->isChecked());
    stored.setValue("tempo", tempoBox->isChecked());
    stored.setValue("pedal", pedalBox->isChecked());
    stored.setValue("tolerance", toleranceBox->currentIndex());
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
               forPerformance = std::ranges::any_of(files, isPerformance);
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
    QTimer::singleShot(0, this, [this, files = filesOf(event->mimeData())] { take(files); });
    event->acceptProposedAction();
}
