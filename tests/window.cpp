// Uses the window the way a person does: files in, settings, a new score out.
// With a folder as argument, it stores pictures of what it sees. With SPEAK=en in the
// environment, the window speaks English.
#include "language.h"
#include "piece.h"
#include "theme.h"
#include "widgets.h"
#include "window.h"
#include <QAnimationDriver>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDir>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPainter>
#include <QPointer>
#include <QProcess>
#include <QRadioButton>
#include <QSettings>
#include <QSslSocket>
#include <QSystemTrayIcon>
#include <QTemporaryDir>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <private/qzipreader_p.h>
#include <private/qzipwriter_p.h>
#include <qpa/qwindowsysteminterface.h>
#include <algorithm>
#include <cstring>
#include <iostream>

using namespace nuance;

namespace {
int failures = 0;
#define CHECK(what)                                                                                                    \
    if (!(what)) {                                                                                                     \
        ++failures;                                                                                                    \
        std::cerr << "line " << __LINE__ << ": " #what "\n";                                                           \
    }

QString pictures;

void pause(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

// Until the threads are done and nothing moves any more.
void settle(Window &window) {
    const auto moving = [&] {
        return std::ranges::any_of(window.findChildren<QVariantAnimation *>(),
                                   [](auto motion) { return motion->state() == QVariantAnimation::Running; });
    };
    QElapsedTimer clock;
    clock.start();
    do
        pause(20);
    while ((window.busy() || moving()) && clock.elapsed() < 20000);
    CHECK(!window.busy() && !moving());
}

// The English window must not show anything in Japanese.
void checkLanguage(const QWidget &window) {
    if (!english)
        return;
    static const QRegularExpression japanese("[\\x{3000}-\\x{30ff}\\x{4e00}-\\x{9fff}]");
    auto all = window.findChildren<QWidget *>();
    all << const_cast<QWidget *>(&window);
    for (auto widget : all) {
        QStringList texts{widget->windowTitle(), widget->toolTip(), widget->accessibleName(),
                          widget->accessibleDescription()};
        for (const char *name : {"text", "placeholderText"})
            texts << widget->property(name).toString();
        if (auto box = qobject_cast<QComboBox *>(widget); box && box->objectName() != "language")
            for (int i = 0; i < box->count(); ++i)
                texts << box->itemText(i);
        for (const auto &text : texts)
            if (text.contains(japanese) && text != "言語 / Language") {
                ++failures;
                std::cerr << "not in English: " << text.toUtf8().constData() << "\n";
            }
    }
}

void picture(QWidget &window, const QString &name) {
    checkLanguage(window);
    // Everything has room in the smallest window. Offscreen there are no real fonts to measure.
    if (dynamic_cast<Window *>(&window) && QGuiApplication::platformName() == "windows") {
        CHECK(window.layout()->totalMinimumSize().width() <= window.minimumWidth());
    }
    if (!pictures.isEmpty())
        window.grab().save(pictures + "/" + name + ".png");
}

// For what happens beside the work on the files.
template <class Condition> bool until(Condition done) {
    QElapsedTimer clock;
    clock.start();
    while (!done()) {
        if (clock.elapsed() > 20000)
            return false;
        pause(10);
    }
    return true;
}

void store(const QString &path, const QByteArray &data) {
    QFile file(path);
    CHECK(file.open(QFile::WriteOnly) && file.write(data) == data.size());
}

template <class T> T *part(Window &window, const char *name) {
    auto found = window.findChild<T *>(name);
    CHECK(found);
    return found;
}

QString words(Window &window) {
    QString all;
    for (auto label : window.findChildren<QLabel *>())
        all += label->text() + "\n";
    return all + window.findChild<QWidget *>("chart")->accessibleDescription();
}

struct Files {
    QTemporaryDir folder;
    QString at(const QString &name) const { return folder.filePath(name); }
    // A score as MuseScore stores it, with a file that must survive.
    void score(const QString &name, const std::string &text, const QByteArray &style = "<museScore/>") const {
        QZipWriter zip(at(name));
        zip.addFile("META-INF/container.xml", "<container/>");
        zip.addFile("score_style.mss", style);
        zip.addFile(QString::fromUtf8("夕方の散歩.mscx"), QByteArray::fromStdString(text));
        zip.addFile("Excerpts/1_Piano/1_Piano.mscx", "<part/>");
        zip.close();
    }
    void midi(const QString &name, const std::string &text, Player player) const {
        const Score score(text);
        const auto played = perform(score, planOf(score), player);
        const auto data = buildMidi(played.notes, played.pedal);
        store(at(name), QByteArray(reinterpret_cast<const char *>(data.data()), qsizetype(data.size())));
    }
};

void names() {
    FileCard card(Shape::Performance, "a", "b");
    card.work("<img src='x'> Etude", "", 0);
    CHECK(card.toolTip().contains("&lt;img"));
    Files files;
    store(files.at("a.b.mscz"), "x");
    CHECK(freeName(files.at("a.b.mscz")) == files.at("a.b (演奏).mscz"));
    store(files.at("a.b (演奏).mscz"), "x");
    CHECK(freeName(files.at("a.b.mscz")) == files.at("a.b (演奏 2).mscz"));
    CHECK(freeName(files.at("a.b (演奏).mscz")) == files.at("a.b (演奏 2).mscz"));
    english = true;
    CHECK(freeName(files.at("a.b (演奏 2).mscz")) == files.at("a.b (performance).mscz"));
    store(files.at("a.b (performance).mscz"), "x");
    CHECK(freeName(files.at("a.b.mscz")) == files.at("a.b (performance 2).mscz"));
    english = false;
    CHECK(freeName(files.at("a.b (performance 2).mscz")) == files.at("a.b (演奏 2).mscz"));

    CHECK(isSound("a.MP3") && isSound("a.b.mp4") && !isSound("mp3") && !isSound("a.mid") && !isSound("a.mscz"));
    store(files.at("夕方.wav"), "one");
    const auto sound = readSound(files.at("夕方.wav"));
    CHECK(sound.isFile() && sound.place.toLocalFile() == files.at("夕方.wav"));
    QDir(files.at("")).mkdir("moved");
    CHECK(QFile::rename(files.at("夕方.wav"), files.at("moved/夕方.wav")));
    CHECK(readSound(files.at("moved/夕方.wav")).id == sound.id);
    store(files.at("moved/夕方.wav"), "other");
    CHECK(readSound(files.at("moved/夕方.wav")).id != sound.id);
}

// MuseChan has the name and the place of the MuseScore that it replaces.
void findingMuseChan() {
    QTemporaryDir apps;
    QSettings().setValue("programs", apps.path());
    CHECK(findMuseChan().program.isEmpty());
    const auto put = [&](const char *place, const QByteArray &text) {
        const auto path = apps.filePath(place);
        CHECK(QDir().mkpath(QFileInfo(path).path()));
        store(path, text);
        return path;
    };
    const auto three = put("MuseScore 3/bin/MuseScore3.exe", "MZ the original");
    const auto four = put("MuseScore 4/bin/MuseScore4.exe", QByteArray(3'000'000, 'x') + "MuseScore, .mscz");
    CHECK(findMuseChan().program.isEmpty() && !findMuseChan().found); // both are the original
    for (int before : {0, (1 << 20) - 4, (1 << 20) - 1, 1 << 20, (2 << 20) - 9}) { // also across two parts
        put("MuseScore 4/bin/MuseScore4.exe", QByteArray(before, 'x') + "msczchan" + QByteArray(9, 'y'));
        CHECK(findMuseChan().program == four && findMuseChan().found);
        put("MuseScore 4/bin/MuseScore4.exe",
            QByteArray(before, 'x') + QByteArray(reinterpret_cast<const char *>(u"msczchan"), 16));
        CHECK(findMuseChan().program == four);
    }
    const auto own = put("own/Chan.exe", "msczchan");
    QSettings().setValue("musechan", own);
    CHECK(findMuseChan().program == own); // what was chosen comes first
    store(own, "something else");
    CHECK(findMuseChan().program == four); // unless it cannot open the files
    put("MuseScore 4/bin/MuseScore4.exe", "the original again");
    CHECK(findMuseChan().program == own && !findMuseChan().found);
    CHECK(QFile::remove(own) && findMuseChan().program.isEmpty());
    CHECK(QFile::exists(three));
}

// A single file brings its partner along, and one click writes the new score.
void wholeWay() {
    Files files;
    const auto text = buildScore(samplePiece(), "4.70", "Evening Walk");
    files.score("Evening Walk.mscz", text);
    files.midi("Evening Walk.mid", text,
               {.seed = 7, .beat = .62, .rubato = .16, .missing = .02, .wrong = .01, .pedal = true});
    if (!pictures.isEmpty())
        for (const char *name : {"Evening Walk.mscz", "Evening Walk.mid"}) {
            QFile::remove(pictures + "/" + name);
            QFile::copy(files.at(name), pictures + "/" + name);
        }
    Window window;
    window.show();
    pause(300);
    picture(window, "1-empty");
    auto goal = part<QPushButton>(window, "goal");
    CHECK(!goal->isEnabled());
    window.take({files.at("Evening Walk.mscz")});
    while (window.busy())
        pause(10);
    pause(420);
    picture(window, "2-rising");
    settle(window);
    picture(window, "3-result");
    CHECK(goal->isEnabled());
    CHECK(words(window).contains(say("照合しました", "of the notes matched")));
    CHECK(!words(window).contains(say("ペダルの記録がない", "has no pedal")));

    // The arrows lead through the measures.
    auto chart = window.findChild<QWidget *>("chart");
    const auto key = [&](int code) {
        QKeyEvent event(QEvent::KeyPress, code, Qt::NoModifier);
        QApplication::sendEvent(chart, &event);
    };
    key(Qt::Key_Home);
    CHECK(chart->accessibleDescription().startsWith(say("1小節", "Measure 1")));
    for (int i = 0; i < 11; ++i)
        key(Qt::Key_Right);
    CHECK(chart->accessibleDescription().startsWith(say("12小節", "Measure 12")));
    pause(animated() ? 500 : 20);
    picture(window, "4-pointer");
    key(Qt::Key_End);
    CHECK(chart->accessibleDescription().startsWith(say("32小節", "Measure 32")));
    key(Qt::Key_Escape);
    CHECK(chart->accessibleDescription().contains(say("矢印キー", "arrow keys")));

    goal->click();
    settle(window);
    picture(window, "5-done");
    const auto output = files.at(say("Evening Walk (演奏).mscz", "Evening Walk (performance).mscz"));
    CHECK(QFile::exists(output));
    CHECK(openScore(files.at("Evening Walk.mscz"))->score->document.text() == text); // the original is untouched
    const auto made = openScore(output);
    CHECK(made->inner == QString::fromUtf8("夕方の散歩.mscx"));
    CHECK(made->score->notes.size() == openScore(files.at("Evening Walk.mscz"))->score->notes.size());
    CHECK(QString::fromStdString(made->score->document.text()).contains("<velocity>"));
    CHECK(made->archive.contains("Excerpts/1_Piano/1_Piano.mscx"));
    CHECK(!goal->isVisible());
    part<QPushButton>(window, "another")->click();
    settle(window);
    CHECK(QFile::exists(files.at(say("Evening Walk (演奏 2).mscz", "Evening Walk (performance 2).mscz"))));

    for (auto button : window.findChildren<QPushButton *>())
        if (button->toolTip() == say("明るい画面にする", "Light mode")) {
            button->click();
            pause(animated() ? 420 : 20);
            picture(window, "6-curtain");
            break;
        }
    settle(window);
    CHECK(!theme().dark);
    picture(window, "7-light");
    part<QRadioButton>(window, "pace2")->click();
    settle(window);
    picture(window, "light-result");
    key(Qt::Key_Home);
    for (int i = 0; i < 19; ++i)
        key(Qt::Key_Right);
    CHECK(chart->accessibleDescription().startsWith(say("20小節", "Measure 20")));
    pause(animated() ? 500 : 20);
    picture(window, "light-detail");
}

void museChan() {
    Files files;
    QTemporaryDir apps;
    const auto program = apps.filePath("MuseScore 4/bin/MuseScore4.exe");
    QSettings().setValue("programs", apps.path());
    const auto text = buildScore(samplePiece(), "4.70", "Evening Walk");
    const QString song = say("曲", "Evening Walk"), copy = song + say(" (演奏", " (performance");
    const auto source = files.at(song + ".msczchan");
    const auto output = files.at(copy + ").msczchan");
    const QByteArray style = "<museScore><Style><custom>123</custom></Style></museScore>";
    files.score(song + ".msczchan", text, style);
    files.score(song + ".mscz", text);
    files.midi(song + ".mid", text, {.seed = 7, .beat = .62, .rubato = .16, .pedal = true});
    CHECK(isScore("曲.MSCZCHAN") && !isScore("曲.msczchan.bak"));
    CHECK(freeName(source) == output);
    const auto original = openScore(source);
    Window window;
    window.resize(720, 620);
    window.show();
    window.take({files.at(song + ".mid")});
    settle(window);
    auto score = part<QPushButton>(window, "score");
    CHECK(score->toolTip() == song + ".msczchan"); // prefer the native format if both exist
    auto ask = part<QPushButton>(window, "musechan");
    CHECK(until([&] { return ask->isVisible(); })); // there is no MuseChan yet
    auto fine = part<QRadioButton>(window, "pace0");
    auto smooth = part<QRadioButton>(window, "pace2");
    fine->click();
    smooth->click();
    fine->click(); // changing one's mind during calculation keeps the last choice
    settle(window);
    CHECK(fine->isChecked() && words(window).contains(say("短い音", "short notes")));
    const auto chart = part<QWidget>(window, "chart");
    const auto previous = chart->accessibleName();
    CHECK(smooth->x() < part<QRadioButton>(window, "pace1")->x()); // more detail to the right
    CHECK(part<QRadioButton>(window, "pace1")->x() < fine->x());
    smooth->setFocus(Qt::TabFocusReason);
    QKeyEvent key(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier);
    QApplication::sendEvent(smooth, &key);
    QApplication::sendEvent(smooth, &release);
    settle(window);
    CHECK(smooth->isChecked() && !fine->isChecked());
    CHECK(chart->accessibleName() != previous);
    CHECK(words(window).contains(say("数拍", "several beats")));
    CHECK(window.size() == QSize(720, 620));
    picture(window, "chan");
    auto goal = part<QPushButton>(window, "goal");
    goal->click();
    settle(window);
    auto open = part<QPushButton>(window, "open");
    CHECK(open->text() == say("MuseChanで開く", "Open in MuseChan"));
    const auto name = open->parentWidget()->findChild<QLabel *>();
    CHECK(name->fontMetrics().horizontalAdvance(name->text()) <= name->width());
    CHECK(openScore(source)->archive == original->archive);
    CHECK(!QFile::exists(files.at(copy + ").mscz")));
    const auto made = openScore(output);
    CHECK(made->inner == original->inner);
    CHECK(made->score->notes.size() == original->score->notes.size());
    CHECK(made->score->document.text().find("<velocity>") != std::string::npos);
    CHECK(!made->score->leftovers.empty());
    QZipReader archive(output);
    CHECK(archive.fileData("score_style.mss") == style);
    CHECK(archive.fileData("Excerpts/1_Piano/1_Piano.mscx") == "<part/>");
    CHECK(archive.fileData("META-INF/container.xml") == "<container/>");
    archive.close();
    CHECK(freeName(output) == files.at(copy + " 2).msczchan"));
    bool refused = false;
    try {
        saveScore(*original, "<test/>", source);
    } catch (const Problem &) {
        refused = true;
    }
    CHECK(refused && openScore(source)->archive == original->archive);
    if (!pictures.isEmpty()) {
        QFile::copy(source, pictures + "/original.msczchan");
        QFile::copy(output, pictures + "/result.msczchan");
    }
    part<QPushButton>(window, "clear")->click();
    settle(window);
    CHECK(score->toolTip().isEmpty() && !goal->isEnabled());
    CHECK(!ask->isVisible());

    // It is found by itself. This very program plays its part, see main().
    CHECK(QDir().mkpath(QFileInfo(program).path()));
    CHECK(QFile::copy(QCoreApplication::applicationFilePath(), program));
    CHECK(QFile::remove(output));
    window.take({source});
    settle(window);
    CHECK(goal->isEnabled() && smooth->isChecked() && !ask->isVisible());
    goal->click();
    settle(window);
    CHECK(until([&] { return open->toolTip() == QDir::toNativeSeparators(program); }) && !ask->isVisible());
    picture(window, "chan-done");
    open->click();
    const auto opened = [&] {
        QFile file(program + ".txt");
        return file.open(QFile::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    };
    CHECK(until([&] { return !opened().isEmpty(); }));
    CHECK(opened() == output);
    CHECK(until([&] { return QFile::remove(program); })); // it has ended
}

// Settings change the result at once, and a pedal that is missing is explained.
void settings() {
    Files files;
    const auto text = buildScore(samplePiece());
    files.score("a.mscz", text, "<Style><swingUnit>eighth</swingUnit></Style>");
    files.midi("b.mid", text, {.seed = 3});
    Window window;
    window.show();
    window.take({files.at("b.mid"), files.at("a.mscz")});
    settle(window);
    CHECK(words(window).contains(say("ペダルの記録がない", "has no pedal")));
    CHECK(words(window).contains(say("スウィング", "swing")));
    auto pedal = part<QComboBox>(window, "missingPedal");
    CHECK(pedal->isVisible() && pedal->currentIndex() == 0);
    picture(window, "8-notes");
    auto goal = part<QPushButton>(window, "goal");
    const auto boxes = window.findChildren<QCheckBox *>();
    CHECK(boxes.size() == 3);
    for (auto box : boxes)
        box->setChecked(false);
    settle(window);
    CHECK(!goal->isEnabled());
    CHECK(!part<QRadioButton>(window, "pace2")->isEnabled());
    pedal->setCurrentIndex(1);
    settle(window);
    CHECK(goal->isEnabled() &&
          words(window).contains(say("ペダルを再生から外します", "pedal of the score will be silent")));
    pedal->setCurrentIndex(0);
    CHECK(!part<QRadioButton>(window, "width2")->isEnabled());
    boxes[0]->setChecked(true);
    settle(window);

    // Each step of the dynamics is wider than the one before, and the chart says how far.
    const auto chart = window.findChild<QWidget *>("chart");
    const auto width = [&] {
        static const QRegularExpression numbers(say("を(\\d+)～(\\d+)に", "widened to (\\d+)–(\\d+)"));
        const auto found = numbers.match(chart->accessibleName());
        return found.hasMatch() ? found.captured(2).toInt() - found.captured(1).toInt() : 0;
    };
    CHECK(width() == 0 && part<QRadioButton>(window, "width0")->isChecked());
    int last = 0;
    for (const char *step : {"width1", "width2", "width3"}) {
        part<QRadioButton>(window, step)->click();
        settle(window);
        CHECK(width() > last);
        last = width();
        picture(window, QString("8-") + step);
    }
    goal->click();
    settle(window);
    const auto made = QString::fromStdString(
        openScore(files.at(say("a (演奏).mscz", "a (performance).mscz")))->score->document.text());
    CHECK(made.contains("<velocity>"));
    Options wide; // the same that the core makes of it
    wide.widen = 3;
    wide.tempo = false;
    wide.pedal = Options::Pedals::Never;
    const auto score = openScore(files.at("a.mscz"));
    CHECK(made.toStdString() ==
          write(*score->score, analyse(*score->score, openPerformance(files.at("b.mid"))->performance, wide), wide));
    CHECK(!made.contains("<visible>0</visible>")); // neither tempo marks nor pedal lines
}

// Every file that does not fit is met with a reason.
void problems() {
    Files files;
    store(files.at("text.mid"), "hello");
    store(files.at("broken.mscz"), "PK hello");
    store(files.at("old.mscx"), QByteArray::fromStdString(buildScore(samplePiece(), "4.20")));
    store(files.at("picture.png"), "x");
    files.score("low.mscz", buildScore({{{"40/1"}, "", ""}, {{"41/1"}, "", ""}, {{"42/1"}, "", ""}}));
    files.midi("high.mid", buildScore({{{"90/1"}, "", ""}, {{"91/1"}, "", ""}, {{"92/1"}, "", ""}}), {});
    Window window;
    window.show();
    const auto says = [&](const QStringList &names, const char *part) {
        QStringList paths;
        for (const auto &name : names)
            paths << files.at(name);
        window.take(paths);
        settle(window);
        CHECK(words(window).contains(part));
        if (!words(window).contains(part))
            std::cerr << "expected: " << part << "\nfound: " << words(window).toStdString() << "\n";
        CHECK(!window.findChild<QPushButton *>("goal")->isEnabled());
        checkLanguage(window);
    };
    says({"picture.png"}, say("使えるのは", "You can use"));
    says({"text.mid"}, say("MIDIファイルではありません", "not a MIDI file"));
    says({"broken.mscz"}, say("壊れています", "damaged"));
    picture(window, "9-problem");
    says({"old.mscx"}, say("4.5以降", "4.5 or later"));
    says({"nowhere.mid"}, say("開けません", "cannot be opened"));
    says({"low.mscz", "high.mid"}, say("同じ音がほとんど見つかりません", "hardly any notes"));
}

// With the animations of Windows turned off, everything is in its place at once.
void still() {
    qApp->setProperty("still", true);
    wholeWay();
    problems();
    Window window;
    window.show();
    CHECK(!window.findChild<QWidget *>("entrance"));
    for (auto motion : window.findChildren<QAbstractAnimation *>())
        CHECK(motion->state() != QAbstractAnimation::Running);
}

// After one song, the next score alone is enough again.
void nextSong() {
    Files files;
    const auto text = buildScore(samplePiece());
    for (const char *name : {"a", "b"}) {
        files.score(QString(name) + ".mscz", text);
        files.midi(QString(name) + ".mid", text, {});
    }
    files.midi("own.mid", text, {});
    Window window;
    window.show();
    const auto shown = [&] { return window.findChild<QPushButton *>("performance")->toolTip(); };
    window.take({files.at("a.mscz")});
    settle(window);
    window.take({files.at("b.mscz")});
    settle(window);
    CHECK(shown() == "b.mid");
    window.take({files.at("own.mid")});
    settle(window);
    window.take({files.at("a.mscz")});
    settle(window);
    CHECK(shown() == "own.mid"); // it was chosen by itself
}

// A score that is stored again in MuseScore is read again.
void changes() {
    Files files;
    const auto ensemble = [](const std::vector<Bar> &bars) {
        auto text = buildScore(bars);
        const auto from = text.find("<Part ");
        text.replace(from, text.find("</Part>") + 7 - from,
                     "<Part id=\"1\"><Staff></Staff><trackName>Right</trackName></Part>"
                     "<Part id=\"2\"><Staff></Staff><trackName>Left</trackName></Part>");
        return text;
    };
    const auto text = ensemble(samplePiece());
    files.score("a.mscz", text);
    files.midi("a.mid", text, {});
    Window window;
    window.show();
    window.take({files.at("a.mscz")});
    settle(window);
    auto parts = part<QComboBox>(window, "part");
    parts->setCurrentIndex(parts->findText("Left"));
    settle(window);
    CHECK(part<QPushButton>(window, "goal")->isEnabled());
    auto bars = samplePiece();
    bars.pop_back();
    pause(30);
    files.score("a.mscz", ensemble(bars));
    window.activateWindow();
    QEvent event(QEvent::ActivationChange);
    QApplication::sendEvent(&window, &event);
    settle(window);
    CHECK(window.findChild<QPushButton *>("score")->accessibleDescription().startsWith("31小節"));
    CHECK(parts->currentText() == "Left");
    CHECK(part<QPushButton>(window, "goal")->isEnabled());
    files.score("b.mscz", text);
    window.take({files.at("b.mscz"), files.at("a.mid")});
    settle(window);
    CHECK(parts->currentIndex() == 0);
}

void motion() {
    QObject parent;
    int paints = 0, completed = 0;
    Motion value(&parent, 0, [&] { ++paints; });
    value.go(1, 0, Ease::Enter, [&] { ++completed; });
    CHECK(value.now() == 1 && paints == 1 && completed == 1);
    CHECK(value.state() == QVariantAnimation::Stopped);
    CHECK(eased(Ease::Unfold, .2) < .1 && eased(Ease::Unfold, .8) > .9);
    for (auto ease : {Ease::Enter, Ease::Leave, Ease::Reveal, Ease::Unfold, Ease::Glide, Ease::Pop, Ease::Clock}) {
        CHECK(std::abs(eased(ease, 0)) < 1e-9 && std::abs(eased(ease, 1) - 1) < 1e-9);
        CHECK(eased(ease, -3) == eased(ease, 0) && eased(ease, 7) == eased(ease, 1));
        for (int i = 0; i < 1000; ++i) // no jumps
            CHECK(std::abs(eased(ease, (i + 1) / 1000.) - eased(ease, i / 1000.)) < .03);
    }
    CHECK(stage(100, 100, 50, Ease::Enter) == 0 && stage(150, 100, 50, Ease::Enter) == 1);
    CHECK(swing(0, 100, 400) == 1 && swing(400, 100, 400) == 0 && swing(-1, 100, 400) == 0);
    CHECK(swing(50, 100, 400) < 0 && swing(100, 100, 400) > 0);
    Column bar;
    CHECK(bar.fraction() == 0);
    bar.played = true;
    bar.matched = 3;
    bar.strikes = 5;
    CHECK(bar.fraction() == .6 && !bar.poor());
    bar.strikes = 10;
    CHECK(bar.fraction() == .3 && bar.poor());

    // Only a new song comes out of the string. New settings move the curves from where they are.
    Chart chart;
    chart.resize(600, 400);
    chart.clear("string");
    chart.grab();
    bar.bpm = bar.slow = bar.fast = 90;
    bar.velocity = bar.soft = bar.loud = 60;
    std::vector<Column> bars(4, bar);
    bars[1].bpm = bars[1].fast = 120;
    chart.setBars(bars, 1);
    pause(animated() ? 1600 : 20);
    const auto before = chart.grab().toImage();
    chart.setBars(bars, 1);
    CHECK(chart.grab().toImage() == before);
}

QDialog *about(Window &window, int wait = 20) {
    for (auto button : window.findChildren<QPushButton *>())
        if (button->accessibleName() == say("このアプリについて", "About this app"))
            button->click();
    if (wait)
        pause(wait);
    auto dialog = window.findChild<QDialog *>();
    CHECK(dialog && dialog->isVisible());
    return dialog;
}

// Supply release data in memory. No test contacts GitHub or opens a browser.
class Reply : public QNetworkReply {
  public:
    Reply(QObject *parent, const QNetworkRequest &request) : QNetworkReply(parent) {
        setRequest(request);
        setUrl(request.url());
        setOperation(QNetworkAccessManager::GetOperation);
        open(ReadOnly);
    }
    void finish(QByteArray data, int status = 200) {
        body = std::move(data);
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        setFinished(true);
        emit finished();
    }
    void abort() override {
        setError(OperationCanceledError, "timeout");
        finish({});
    }
    qint64 bytesAvailable() const override { return body.size() + QNetworkReply::bytesAvailable(); }

  private:
    QByteArray body;
    qint64 readData(char *out, qint64 capacity) override {
        if (body.isEmpty())
            return -1;
        const auto count = std::min<qint64>(capacity, body.size());
        std::memcpy(out, body.constData(), size_t(count));
        body.remove(0, count);
        return count;
    }
};

class Releases : public QNetworkAccessManager {
  public:
    int requests = 0;
    QPointer<Reply> reply;

  private:
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request, QIODevice *data) override {
        CHECK(op == GetOperation && !data);
        CHECK(request.url() == QUrl("https://api.github.com/repos/maahes-gh/NuanceChan/releases/latest"));
        CHECK(request.rawHeader("User-Agent") == "NuanceChan");
        CHECK(request.attribute(QNetworkRequest::RedirectPolicyAttribute) == QNetworkRequest::ManualRedirectPolicy);
        ++requests;
        reply = new Reply(this, request);
        return reply;
    }
};

void updates() {
    CHECK(QSslSocket::availableBackends().contains("schannel"));
    for (const auto &bad : {"", "[]", "not JSON", R"({"tag_name":"1.0-beta"})", R"({"tag_name":"v1.0/other"})",
                            R"({"tag_name":"v1.0","draft":true})", R"({"tag_name":"v2","prerelease":true})"})
        CHECK(!readRelease(bad));
    const auto newer = R"({"tag_name":"v1.10.0","html_url":"https://example.invalid/other"})";
    const auto page = projectPage + "/releases/tag/v1.10.0";
    const auto release = readRelease(newer);
    CHECK(release && release->page == QUrl(page));
    QCoreApplication::setApplicationVersion("1.9.0");
    Releases server;
    {
        Window first(&server);
        first.show();
        auto dialog = about(first);
        CHECK(server.requests == 0);
        auto check = part<QPushButton>(first, "checkUpdates");
        auto state = part<QLabel>(first, "updateState");
        auto automatic = part<QCheckBox>(first, "automaticUpdates");
        CHECK(automatic->isChecked());
        picture(*dialog, "about");
        check->click();
        CHECK(!check->isEnabled() && server.requests == 1 && !first.busy());
        server.reply->finish(R"({"tag_name":"1.9"})");
        CHECK(state->text().contains("最新") && check->isEnabled());
        check->click();
        server.reply->finish(newer, 403);
        CHECK(state->text().contains("確認できません") && check->isEnabled());
        picture(*dialog, "failure");
        automatic->click();
        CHECK(!QSettings().value("checkUpdates", true).toBool());
        dialog->reject();
    }
    {
        Window manual(&server);
        manual.show();
        auto dialog = about(manual);
        CHECK(server.requests == 2);
        part<QCheckBox>(manual, "automaticUpdates")->click();
        part<QPushButton>(manual, "checkUpdates")->click();
        dialog->reject();
        pause(20);
        server.reply->finish(newer);
        auto badge = part<QPushButton>(manual, "updateAvailable");
        CHECK(badge->isVisible() && badge->toolTip().contains("1.10.0"));
        badge->click();
        pause(20);
        CHECK(part<QLabel>(manual, "updateState")->text().contains("1.10.0"));
        CHECK(part<QPushButton>(manual, "primary")->toolTip() == page);
        picture(*manual.findChild<QDialog *>(), "available");
    }
    {
        QSettings().setValue("dark", false);
        Window next(&server);
        next.show();
        CHECK(server.requests == 4 && !next.busy());
        if (!server.reply)
            return;
        server.reply->abort();
        CHECK(!next.findChild<QDialog *>() && !part<QPushButton>(next, "updateAvailable")->isVisible());
        auto dialog = about(next);
        auto check = part<QPushButton>(next, "checkUpdates");
        check->click();
        server.reply->finish("{}", 404);
        CHECK(part<QLabel>(next, "updateState")->text().contains("公開版が見つかりません"));
        picture(*dialog, "not-published");
        check->click();
        server.reply->finish(newer);
        pause(20);
        picture(*dialog, "available-light");
        dialog->reject();
        next.resize(720, 620);
        Files files;
        const auto text = buildScore(samplePiece());
        files.score("曲.msczchan", text);
        files.midi("曲.mid", text, {});
        next.take({files.at("曲.msczchan")});
        settle(next);
        CHECK(next.size() == QSize(720, 620));
        CHECK(part<QPushButton>(next, "goal")->isEnabled());
        CHECK(server.requests == 6);
        picture(next, "badge");
    }
}

// The other language comes with a new window that goes on where the first one was.
void language() {
    const auto system = QLocale::system().uiLanguages().value(0).startsWith("ja");
    chooseLanguage();
    CHECK(english != system);
    QSettings().setValue("language", "ja");
    chooseLanguage();
    CHECK(!english);

    Files files;
    auto text = buildScore(samplePiece());
    const auto from = text.find("<Part ");
    text.replace(from, text.find("</Part>") + 7 - from,
                 "<Part id=\"1\"><Staff></Staff><trackName>Right</trackName></Part>"
                 "<Part id=\"2\"><Staff></Staff><trackName>Left</trackName></Part>");
    files.score("a.mscz", text);
    files.midi("b.mid", text, {});
    store(files.at("broken.mscz"), "PK hello");
    QCoreApplication::setApplicationVersion("1.9.0");
    QSettings().setValue("firstRunDone", true);
    Releases server;
    Window first(&server);
    first.resize(740, 640);
    first.show();
    server.reply->finish(R"({"tag_name":"v1.10.0"})");
    first.take({files.at("a.mscz"), files.at("b.mid")});
    settle(first);
    auto parts = part<QComboBox>(first, "part");
    parts->setCurrentIndex(parts->findText("Left"));
    part<QComboBox>(first, "missingPedal")->setCurrentIndex(1);
    part<QRadioButton>(first, "pace2")->click();
    part<QRadioButton>(first, "width1")->click();
    settle(first);

    // The window that is there after another language was chosen in this one.
    const auto change = [](Window &window, const char *code) {
        const QPointer<Window> old = &window; // it may be gone when it is closed
        about(window);
        auto box = part<QComboBox>(window, "language");
        box->setCurrentIndex(box->findData(code));
        QElapsedTimer clock;
        clock.start();
        while (old && old->isVisible() && clock.elapsed() < 10000)
            pause(20);
        CHECK(!old || !old->isVisible());
        Window *next = nullptr;
        for (auto widget : QApplication::topLevelWidgets())
            if (auto found = dynamic_cast<Window *>(widget); found && found->isVisible())
                next = found;
        CHECK(next);
        settle(*next);
        CHECK(next->findChild<QDialog *>()->isVisible());
        return next;
    };
    QPointer<Window> second = change(first, "en");
    CHECK(english && QSettings().value("language") == "en" && server.requests == 1);
    checkLanguage(*second);
    picture(*second, "changed");
    CHECK(second->size() == QSize(740, 640));
    CHECK(second->findChild<QPushButton *>("score")->toolTip() == "a.mscz");
    CHECK(second->findChild<QPushButton *>("performance")->accessibleDescription().contains("no pedal"));
    CHECK(part<QComboBox>(*second, "part")->currentText() == "Left");
    CHECK(part<QComboBox>(*second, "missingPedal")->currentIndex() == 1);
    CHECK(part<QRadioButton>(*second, "pace2")->isChecked());
    CHECK(part<QRadioButton>(*second, "width1")->isChecked());
    CHECK(part<QPushButton>(*second, "goal")->isEnabled());
    CHECK(part<QPushButton>(*second, "updateAvailable")->isVisible());
    second->findChild<QDialog *>()->reject();
    pause(20);

    // A problem is told again, now in the other language.
    second->take({files.at("broken.mscz")});
    settle(*second);
    CHECK(words(*second).contains("damaged"));
    QPointer<Window> third = change(*second, "ja");
    pause(20);
    CHECK(!english && !second);
    CHECK(words(*third).contains("壊れています"));
    third->findChild<QDialog *>()->reject();
    pause(20);
    third->take({files.at("a.mscz")});
    settle(*third);
    CHECK(part<QLabel>(*third, "summary")->text().contains("照合しました"));
    third->close();
    pause(20);
    CHECK(!third);
}

void links() {
    const auto page = [](const char *text) {
        const auto video = readLink(QString::fromUtf8(text));
        return video ? video->place.toString() : QString();
    };
    const QString tube = "https://www.youtube.com/watch?v=abcDEF_-123", nico = "https://www.nicovideo.jp/watch/sm12345";
    for (const char *text :
         {"https://www.youtube.com/watch?v=abcDEF_-123", "youtu.be/abcDEF_-123?t=5", "https://youtube.com/shorts/abcDEF_-123",
          "http://m.youtube.com/watch?app=desktop&v=abcDEF_-123&list=PLx", "https://www.youtube.com/live/abcDEF_-123?si=x",
          "https://music.youtube.com/watch?v=abcDEF_-123#x", "夕方の散歩 https://youtu.be/abcDEF_-123 を弾いた",
          "https://www.youtube-nocookie.com/embed/abcDEF_-123"})
        CHECK(page(text) == tube);
    for (const char *text : {"https://www.nicovideo.jp/watch/sm12345?ref=x", "https://sp.nicovideo.jp/watch/sm12345",
                             "https://nico.ms/sm12345", "NICO.MS/SM12345"})
        CHECK(page(text) == nico);
    CHECK(page("https://www.nicovideo.jp/watch/1234567890") == "https://www.nicovideo.jp/watch/1234567890");
    for (const char *text :
         {"", "https://www.youtube.com/playlist?list=PLabcdefghijk",
          "https://www.youtube.com/@someone", "https://www.youtube.com/watch?v=short", "https://youtu.be/abcDEF_-1234",
          "https://www.nicovideo.jp/user/12345", "--exec=calc", "https://www.nicovideo.jp/watch/sm12345x",
          "https://x.com/", "https://example.com", "http://localhost/a.mp4", "http://192.168.0.1/a.mp4", "file:///C:/a.mp4",
          "javascript:alert(1)", "a.mid", "夕方の散歩"})
        CHECK(page(text).isEmpty());

    // Every other site is left to yt-dlp.
    const auto name = [](const char *text) { return readLink(QString::fromUtf8(text)).value_or(Source{}).id; };
    CHECK(page("https://x.com/someone/status/123?s=20&t=abc") == "https://x.com/someone/status/123");
    for (const char *text : {"https://x.com/someone/status/123", "twitter.com/someone/status/123?s=20",
                             "弾いてみた https://mobile.twitter.com/someone/status/123/ です"})
        CHECK(name(text) == "x.com_someone_status_123");
    CHECK(page("https://www.instagram.com/reel/AbC_-1/?igsh=xyz") == "https://www.instagram.com/reel/AbC_-1/");
    CHECK(name("https://www.instagram.com/reel/AbC_-1/?igsh=xyz") == "instagram.com_reel_AbC_-1");
    CHECK(page("https://vimeo.com/123/abc?h=1&utm_source=x") == "https://vimeo.com/123/abc?h=1");
    CHECK(page("(https://vimeo.com/123).") == "https://vimeo.com/123");
    CHECK(name("https://example.com/watch?v=1") != name("https://example.com/watch?v=2"));
    CHECK(page("https://me:secret@example.com/a#__youtubedl_smuggle=x") == "https://example.com/a");
    const auto much = "https://example.com/" + QByteArray(300, 'a');
    CHECK(name(much).size() < 62 && name(much) != name(much + "b"));
}

// Plays the part of uv, yt-dlp and the transcription: this very program is copied to
// the places where they belong. What happens depends on the number of the video.
int pretend(const QStringList &words) {
    const auto say = [](const QByteArray &line) {
        std::cout << line.constData() << std::endl;
        return true;
    };
    if (words.first().endsWith("uv.exe")) {
        QDir packages(qEnvironmentVariable("UV_CACHE_DIR") + "/../fetch/Lib/site-packages");
        packages.rename("yt_dlp-2026.1.1.dist-info", "yt_dlp-2026.2.2.dist-info");
        return words.contains("--upgrade") && packages.exists("yt_dlp-2026.2.2.dist-info") ? 0 : 1;
    }
    const auto after = [&](const QString &word) { return words.value(words.indexOf(word) + 1); };
    if (words.contains("yt_dlp")) {
        const auto id = words.last().section(QRegularExpression("[=/]"), -1);
        if (id.startsWith("page"))
            return say("ERROR: Unsupported URL: https://example.com/page"), 1;
        if (id.startsWith("private"))
            return say("ERROR: [youtube] Private video. Sign in if you've been granted access"), 1;
        if (id.startsWith("picture"))
            return say("ERROR: [Instagram] 1: Requested format is not available. Use --list-formats"), 1;
        if (id.startsWith("live"))
            return 0;
        if (id.startsWith("broken") ||
            (id.startsWith("stale") && !QDir(QCoreApplication::applicationDirPath() +
                                             "/../Lib/site-packages/yt_dlp-2026.2.2.dist-info").exists()))
            return say("ERROR: [youtube] nsig extraction failed"), 1;
        say(qgetenv("SPEAK") == "en" ? R"(@"Evening Walk")" : R"(@"\u5915\u65b9\u306e\u6563\u6b69: Evening / Walk")");
        say("@50/NA");
        say("@500/1000");
        if (id.startsWith("hanging")) {
            QProcess child; // must not outlive its parent
            child.start(QCoreApplication::applicationFilePath(), {"wait"});
            child.waitForStarted();
            say("@" + QByteArray::number(child.processId()) + "/1");
            QThread::sleep(50);
        }
        const auto sound = after("--output").replace("%(autonumber)s", "00001");
        if (id.startsWith("half")) // the sound of one video broke off
            return store(QString(sound).replace("%(ext)s", "webm.part"), "x"), say("ERROR: HTTP Error 404: Not Found"), 1;
        store(QString(sound).replace("%(ext)s", "webm"), id.toUtf8());
        return 101; // what yt-dlp says after the one video that was allowed
    }
    if (words.contains("wait")) {
        QThread::sleep(50);
        return 0;
    }
    const auto from = std::ranges::find_if(words, [](auto &word) { return word.endsWith("transcribe.py"); }) - words.begin();
    QFile script(words[from]), sound(words[from + 1]);
    if (!script.open(QFile::ReadOnly) || !script.readAll().contains("import") || !sound.open(QFile::ReadOnly))
        return 1;
    const auto id = sound.readAll();
    if (id.startsWith("silent"))
        return say(R"({"problem": "silent"})"), 0;
    if (id.startsWith("mute") || id.startsWith("long"))
        return say("{\"problem\": \"" + id.left(4) + "\"}"), 0;
    if (id.startsWith("crash"))
        return 3;
    say("UserWarning: something harmless");
    for (int i = 0; id.startsWith("film") && i < 20; ++i) { // slow enough to be watched
        say("{\"step\": \"hear\", \"part\": " + QByteArray::number(i / 20.) + "}");
        QThread::msleep(130);
    }
    if (!id.startsWith("film")) {
        say(R"({"step": "hear", "part": 0.5})");
        QThread::msleep(300);
    }
    say(R"({"step": "understand", "part": 0.5})");
    if (!QFile::copy(qEnvironmentVariable("TEST_MIDI"), words[from + 3]))
        return 1;
    say(id.startsWith("rough") ? R"({"done": "heard"})" : R"({"done": "score"})");
    return 0;
}

// A folder with pretended tools, and the settings that lead there.
struct Tools {
    QTemporaryDir folder, songs;
    Tools(bool complete = true) {
        QSettings().setValue("tools", folder.path());
        QSettings().setValue("performances", songs.path());
        if (!complete)
            return;
        const QDir place(folder.path());
        for (const char *name : {"fetch/Scripts", "listen/Scripts", "model", "fetch/Lib/site-packages/yt_dlp-2026.1.1.dist-info",
                                 "listen/Lib/site-packages/transkun-2.0.1.dist-info",
                                 "listen/Lib/site-packages/imageio_ffmpeg/binaries"})
            CHECK(place.mkpath(name));
        for (const char *name : {"uv.exe", "fetch/Scripts/python.exe", "listen/Scripts/python.exe"})
            CHECK(QFile::copy(QCoreApplication::applicationFilePath(), place.filePath(name)));
        store(place.filePath("listen/Lib/site-packages/imageio_ffmpeg/binaries/ffmpeg-win.exe"), "x");
        store(place.filePath("ready"), toolsNeeded());
    }
};

// Until the signal of the end has come.
struct End {
    QString midi, problem, message;
    bool tidy = false, over = false;
    explicit End(Listener &listener) {
        QObject::connect(&listener, &Listener::finished, [this](const QString &file, bool good) {
            midi = file;
            tidy = good;
            over = true;
        });
        QObject::connect(&listener, &Listener::failed, [this](const QString &text) { problem = text, over = true; });
        QObject::connect(&listener, &Listener::maintained, [this](const QString &text) { message = text, over = true; });
    }
    void wait() {
        QElapsedTimer clock;
        clock.start();
        while (!over && clock.elapsed() < 20000)
            pause(10);
        CHECK(over);
        over = false;
    }
};

bool running(qint64 id) {
    QProcess list;
    list.start("tasklist", {"/FI", QString("PID eq %1").arg(id), "/NH"});
    list.waitForFinished();
    return list.readAllStandardOutput().contains("python.exe");
}

class Mirror : public QNetworkAccessManager {
  public:
    QByteArray body;
    int status = 200, requests = 0;

  private:
    QNetworkReply *createRequest(Operation, const QNetworkRequest &request, QIODevice *) override {
        ++requests;
        auto reply = new Reply(this, request);
        QTimer::singleShot(0, reply, [this, reply] { reply->finish(body, status); });
        return reply;
    }
};

void tools() {
    {
        QTemporaryDir folder;
        const QDir torch(folder.filePath("listen/Lib/site-packages/torch"));
        for (const auto &path : {torch.filePath("lib"), torch.filePath("include/a"), folder.filePath("cache/b")})
            CHECK(QDir().mkpath(path));
        for (const char *name : {"lib/c10.dll", "lib/c10.lib", "include/a/tensor.h", "version.py"})
            store(torch.filePath(name), "x");
        dropBallast(folder.path());
        CHECK(torch.entryList(QDir::AllEntries | QDir::NoDotAndDotDot) == QStringList({"lib", "version.py"}));
        CHECK(QDir(torch.filePath("lib")).entryList(QDir::Files) == QStringList({"c10.dll"}));
        CHECK(!QFileInfo::exists(folder.filePath("cache")));
    }
    {
        Tools nothing(false);
        Mirror server;
        server.body = "something else";
        Listener listener(&server);
        End end(listener);
        CHECK(!listener.ready() && !listener.installed() && listener.versions().isEmpty());
        listener.listen(*readLink("youtu.be/abcDEF_-123"));
        CHECK(listener.hasSource() && listener.report().contains("準備"));
        end.wait();
        CHECK(end.problem.contains("違います") && server.requests == 1);
        CHECK(!listener.busy() && !listener.installed());
        server.body = QByteArray(20'000'000, 'x'); // more than announced
        listener.listen(*readLink("youtu.be/abcDEF_-123"));
        end.wait();
        CHECK(!end.problem.isEmpty() && !listener.installed());
    }
    Tools all;
    Listener listener;
    End end(listener);
    const auto listen = [&](const char *id) {
        end.midi.clear();
        end.problem.clear();
        listener.listen(*readLink(QString(QString(id).contains('/') ? "https://" : "youtu.be/") + id));
        end.wait();
        CHECK(!listener.busy());
        CHECK(QDir(all.folder.path()).entryList({"work-*"}, QDir::Dirs).isEmpty()); // no sound stays behind
    };
    CHECK(listener.ready() && listener.versions() == "yt-dlp 2026.1.1、Transkun 2.0.1");
    listen("private0000");
    CHECK(end.problem.contains("ログイン"));
    listen("live0000000");
    CHECK(end.problem.contains("配信中"));
    listen("silent00000");
    CHECK(end.problem.contains("聞き取れません"));
    listen("crash000000");
    CHECK(end.problem.contains("採譜できません"));

    Files files;
    files.midi("a.mid", buildScore(samplePiece()), {.pedal = true});
    qputenv("TEST_MIDI", files.at("a.mid").toUtf8());
    listen("normal00000");
    CHECK(end.problem.isEmpty() && end.tidy);
    CHECK(QFileInfo(end.midi).fileName() == QString::fromUtf8("夕方の散歩 Evening Walk [normal00000].mid"));
    CHECK(heardBefore(*readLink("youtu.be/normal00000")) == end.midi);
    CHECK(heardBefore(*readLink("youtu.be/another0000")).isEmpty());
    listen("normal00000"); // nothing is overwritten
    CHECK(end.midi.endsWith("(2).mid") && heardBefore(*readLink("youtu.be/normal00000")) == end.midi);
    listen("rough000000");
    CHECK(!end.midi.isEmpty() && !end.tidy);
    listen("stale000000"); // a newer yt-dlp is fetched by itself
    CHECK(end.problem.isEmpty() && !end.midi.isEmpty());
    CHECK(listener.versions().contains("2026.2.2"));
    listen("x.com/someone/status/123?s=20");
    CHECK(QFileInfo(end.midi).fileName().endsWith("[x.com_someone_status_123].mid"));
    CHECK(heardBefore(*readLink("https://twitter.com/someone/status/123")) == end.midi);
    listen("example.com/page");
    CHECK(end.problem.contains("取り出せません"));
    listen("half0000000");
    CHECK(end.problem.contains("見つかりません"));
    listen("instagram.com/p/picture");
    CHECK(end.problem.contains("音声が入っていない"));
    listen("mute0000000");
    CHECK(end.problem.contains("音声が入っていない"));
    listen("long0000000");
    CHECK(end.problem.contains("1時間"));
    listen("broken00000");
    CHECK(end.problem.contains("最新にしても"));

    // A file on this PC is only read.
    const auto play = [&](const QString &file, const QByteArray &sound) {
        store(files.at(file), sound);
        end.midi.clear();
        end.problem.clear();
        const auto source = readSound(files.at(file));
        listener.listen(source);
        CHECK(listener.hasSource() && listener.title() == QFileInfo(file).completeBaseName());
        CHECK(listener.report().contains("聞き取って"));
        end.wait();
        QFile after(files.at(file));
        CHECK(after.open(QFile::ReadOnly) && after.readAll() == sound);
        CHECK(QDir(all.folder.path()).entryList({"work-*"}, QDir::Dirs).isEmpty());
        CHECK(heardBefore(source) == end.midi);
        return source.id;
    };
    const auto id = play("夕方の 録音 #1.mp3", "normal");
    CHECK(end.problem.isEmpty() && end.tidy && QFileInfo(end.midi).fileName() == "夕方の 録音 #1 [" + id + "].mid");
    play("b.wav", "long");
    CHECK(end.problem.contains("1時間"));
    play("c.mp4", "mute");
    CHECK(end.problem.contains("音声が入っていない"));

    // Two windows do not use the tools at once, and giving up ends every program.
    double most = 0;
    QObject::connect(&listener, &Listener::changed, [&] { most = std::max(most, listener.part()); });
    listener.listen(*readLink("youtu.be/hanging0000"));
    QElapsedTimer clock;
    clock.start();
    while (most < .05 && clock.elapsed() < 10000)
        pause(20);
    QProcess list;
    list.start("powershell", {"-NoProfile", "-Command",
                              "(Get-CimInstance Win32_Process -Filter \"Name='python.exe'\" | Where-Object { "
                              "$_.CommandLine -match ' wait$' -and $_.ExecutablePath -match '" +
                                  QFileInfo(all.folder.path()).fileName() + "' }).ProcessId"}); // other tests have such a child too
    list.waitForFinished();
    const auto child = list.readAllStandardOutput().trimmed().toLongLong();
    CHECK(child && running(child));
    {
        Listener other;
        End second(other);
        other.update();
        second.wait();
        CHECK(second.problem.contains("別のNuanceChan"));
    }
    listener.cancel();
    pause(200);
    CHECK(!listener.busy() && !running(child));

    listener.update();
    CHECK(listener.busy() && !listener.hasSource());
    end.wait();
    CHECK(end.message.contains("最新"));
    store(all.folder.filePath("own.txt"), "x");
    listener.remove();
    end.wait();
    CHECK(end.message.contains("削除しました") && !listener.installed() && !listener.ready());
    CHECK(QDir(all.folder.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot) == QStringList{"own.txt"});
}

// From the link to the comparison with the score.
void video() {
    Tools all;
    Files files;
    const auto text = buildScore(samplePiece());
    files.score("Evening Walk.mscz", text);
    files.midi("a.mid", text, {.pedal = true});
    files.midi("other.mid", text, {});
    qputenv("TEST_MIDI", files.at("a.mid").toUtf8());
    if (qEnvironmentVariableIsSet("LIGHT")) // for the pictures
        QSettings().setValue("dark", false);
    Window window;
    window.resize(720, 620);
    window.show();
    auto link = part<QPushButton>(window, "link");
    auto card = part<QPushButton>(window, "performance");
    const QString offer(say("動画のリンク…", "Video link…"));
    CHECK(link->text() == offer);
    const auto open = [&](const QString &address) {
        link->click();
        pause(20);
        auto dialog = window.findChild<QDialog *>();
        CHECK(dialog && dialog->isVisible());
        dialog->findChild<QLineEdit *>()->setText(address);
        return dialog;
    };
    const auto wait = [&] {
        QElapsedTimer clock;
        clock.start();
        while (link->text() == say("やめる", "Stop") && clock.elapsed() < 20000)
            pause(10);
        CHECK(link->text() == offer);
        settle(window);
    };
    QApplication::clipboard()->setText("https://youtu.be/normal00000?t=3");
    auto dialog = open("https://www.youtube.com/@someone");
    dialog->findChild<QPushButton *>("primary")->click();
    CHECK(dialog->isVisible() && dialog->findChild<QLabel *>("alarm"));
    picture(*dialog, "link-problem");
    dialog->reject();
    pause(20);
    QKeyEvent paste(QEvent::KeyPress, Qt::Key_V, Qt::ControlModifier);
    QApplication::sendEvent(&window, &paste);
    pause(20);
    dialog = window.findChild<QDialog *>();
    CHECK(dialog && dialog->findChild<QLineEdit *>()->text() == "https://www.youtube.com/watch?v=normal00000");
    picture(*dialog, "link");
    dialog->findChild<QPushButton *>("primary")->click();
    CHECK(link->text() == say("やめる", "Stop") && !window.busy());
    window.take({files.at("other.mid"), files.at("Evening Walk.mscz")}); // the score is taken, the MIDI file has to wait
    while (!card->accessibleDescription().contains(say("聞き取って", "Listening")) &&
           link->text() == say("やめる", "Stop"))
        pause(10);
    pause(pictures.isEmpty() ? 150 : 700); // for a picture the wave is drawn to its end
    CHECK(!window.focusWidget() || window.focusWidget()->objectName() != "icon"); // it does not wander off
    picture(window, "listening");
    wait();
    CHECK(card->toolTip() == "Evening Walk.mid"); // beside the score, and named like it
    CHECK(QFile::exists(files.at("Evening Walk.mid")) && QDir(all.songs.path()).entryList({"*.mid"}).isEmpty());
    CHECK(words(window).contains(say("同じフォルダーに保存しました", "saved next to the score")));
    CHECK(part<QPushButton>(window, "goal")->isEnabled());
    CHECK(!dynamic_cast<FileCard *>(card)->isFramed());
    picture(window, "listened");

    // The second time the file is there already.
    dialog = open("youtu.be/normal00000");
    CHECK(dialog->findChild<QPushButton *>("again")->isVisible());
    picture(*dialog, "link-again");
    dialog->findChild<QPushButton *>("primary")->click();
    settle(window);
    CHECK(link->text() != say("やめる", "Stop") && part<QPushButton>(window, "goal")->isEnabled());
    CHECK(card->toolTip() == "Evening Walk.mid" && !QFile::exists(files.at("Evening Walk (2).mid")));

    // Without a score, or with one of another piece, the file waits in the folder of its own.
    {
        Window other;
        other.show();
        const auto name = [&] { return part<QPushButton>(other, "performance")->toolTip(); };
        const auto far = buildScore({{{"40/1"}, "", ""}, {{"41/1"}, "", ""}, {{"42/1"}, "", ""}});
        files.score("Far.mscz", far);
        files.score("Night.mscz", text);
        store(files.at("Night.midi"), "another one");
        part<QPushButton>(other, "link")->click();
        pause(20);
        auto question = other.findChild<QDialog *>();
        question->findChild<QLineEdit *>()->setText("youtu.be/another0000");
        question->findChild<QPushButton *>("primary")->click();
        QElapsedTimer clock;
        clock.start();
        while (!name().endsWith("[another0000].mid") && clock.elapsed() < 20000)
            pause(10);
        settle(other);
        CHECK(QFile::exists(all.songs.filePath(name())));
        other.take({files.at("Far.mscz")});
        settle(other);
        CHECK(name().endsWith("[another0000].mid") && !QFile::exists(files.at("Far.mid")));
        // Even when a few bars are the same.
        auto half = samplePiece();
        std::string high;
        for (int i = 0; i < 16; ++i)
            high += "100/16 ";
        for (size_t i = 6; i < half.size(); ++i)
            half[i].staves.front() = high;
        files.score("Half.mscz", buildScore(half));
        other.take({files.at("Half.mscz")});
        settle(other);
        CHECK(part<QPushButton>(other, "goal")->isEnabled());
        CHECK(name().endsWith("[another0000].mid") && !QFile::exists(files.at("Half.mid")));
        other.take({files.at("Night.mscz")});
        settle(other);
        CHECK(name() == "Night (2).mid" && heardBefore(*readLink("youtu.be/another0000")) == files.at("Night (2).mid"));
        const auto beside = [&] {
            return words(other).contains(say("同じフォルダーに保存しました", "saved next to the score"));
        };
        CHECK(beside());
        QDir(files.at("")).mkdir("elsewhere");
        files.score("elsewhere/Dawn.mscz", text);
        other.take({files.at("elsewhere/Dawn.mscz")});
        settle(other);
        CHECK(name() == "Night (2).mid" && !beside());

        // While a score is being stored, another window could not tell how it ended.
        part<QPushButton>(other, "goal")->click();
        CHECK(other.busy() && !about(other, 0)->findChild<QComboBox *>("language")->isEnabled());
        settle(other);
        CHECK(part<QComboBox>(other, "language")->isEnabled());
        other.findChild<QDialog *>()->reject();
        pause(20);
        other.close();
    }

    // Files of an earlier version are only known by their names, and a score can lie in the same folder.
    {
        const auto old = readLink("youtu.be/earlier0000");
        store(all.songs.filePath("Dusk [earlier0000].mid"), "x");
        const auto song = all.songs.filePath("Dusk.mscz"), named = all.songs.filePath("Dusk.mid");
        CHECK(putBeside(heardBefore(*old), song) == named && heardBefore(*old) == named);
        CHECK(putBeside(named, song) == named && putBeside(named, files.at("Night.mscz")) == named);
    }

    CHECK(!QSettings().value("folder").toString().contains(all.songs.path())); // files are chosen where they were before

    dialog = open("youtu.be/rough000000");
    dialog->findChild<QPushButton *>("primary")->click();
    wait();
    CHECK(words(window).contains(say("拍を読み取れません", "No beat")));
    dialog = open("youtu.be/private0000");
    dialog->findChild<QPushButton *>("primary")->click();
    wait();
    CHECK(words(window).contains(say("ログイン", "login")) && card->toolTip().isEmpty());
    CHECK(!part<QPushButton>(window, "goal")->isEnabled());

    // The reason is still told when a score was being read at that moment.
    dialog = open("youtu.be/private0000");
    dialog->findChild<QPushButton *>("primary")->click();
    QThread::msleep(1500); // the answer is there, but not read yet
    window.take({files.at("Evening Walk.mscz")});
    CHECK(window.busy());
    wait();
    CHECK(words(window).contains(say("ログイン", "login")));

    dialog = open("youtu.be/hanging0000");
    dialog->findChild<QPushButton *>("primary")->click();
    pause(200);
    const auto answer = [&](const char *button) {
        QTimer::singleShot(100, &window, [&window, button] {
            auto box = window.findChild<QMessageBox *>();
            CHECK(box);
            for (auto one : box->buttons())
                if (one->text() == QString::fromUtf8(button))
                    one->click();
        });
        window.close();
    };
    answer(say("採譜を続ける", "Continue"));
    CHECK(window.isVisible() && link->text() == say("やめる", "Stop"));
    about(window);
    auto language = part<QComboBox>(window, "language");
    CHECK(!language->isEnabled()); // another window would end the transcription
    window.findChild<QDialog *>()->reject();
    pause(20);
    link->click();
    CHECK(link->text() != say("やめる", "Stop") && card->toolTip().isEmpty());

    about(window);
    CHECK(part<QComboBox>(window, "language")->isEnabled());
    auto state = part<QLabel>(window, "toolState");
    CHECK(state->text().contains("yt-dlp 2026.1.1"));
    part<QPushButton>(window, "renewTools")->click();
    while (!state->text().contains(say("更新しました", "was updated")))
        pause(10);
    CHECK(state->text().contains("yt-dlp 2026.2.2"));
    picture(*window.findChild<QDialog *>(), "about-tools");
    window.findChild<QDialog *>()->reject();
    pause(20);
    dialog = open("youtu.be/hanging0000");
    dialog->findChild<QPushButton *>("primary")->click();
    pause(100);
    answer(say("やめて閉じる", "Stop and close"));
    CHECK(!window.isVisible());
}

// A recording on this PC goes the same way as a video. Its score lies beside it.
void sound() {
    Tools all;
    Files files;
    const auto text = buildScore(samplePiece());
    files.score("Evening Walk.mscz", text);
    files.midi("Evening Walk.mid", text, {.pedal = true});
    qputenv("TEST_MIDI", files.at("Evening Walk.mid").toUtf8());
    {
        Window other;
        other.show();
        auto place = part<QPushButton>(other, "performance");
        auto stop = part<QPushButton>(other, "link");
        QDir(files.at("")).mkdir("own");
        files.score("own/Morning.mscz", text);
        store(files.at("own/Morning.mp3"), "normal");
        const auto done = [&] {
            CHECK(until([&] { return stop->text() != say("やめる", "Stop") && !other.busy(); }));
            settle(other);
        };
        other.take({files.at("own/Morning.mp3")});
        CHECK(stop->text() == say("やめる", "Stop") && !other.findChild<QDialog *>()); // there is nothing to ask
        CHECK(place->accessibleName().contains("Morning"));
        done();
        CHECK(place->toolTip() == "Morning.mid" && part<QPushButton>(other, "goal")->isEnabled());
        CHECK(QFile::exists(files.at("own/Morning.mid")) && QFile::exists(files.at("own/Morning.mp3")));
        CHECK(QSettings().value("folder") == files.at("own"));
        // The next time there is a choice.
        other.take({files.at("own/Morning.mp3")});
        auto question = other.findChild<QDialog *>();
        CHECK(question && question->isVisible() && !question->findChild<QLineEdit *>()->isVisible());
        CHECK(question->findChild<QPushButton *>("again")->isVisible());
        settle(other);
        picture(*question, "sound-again");
        question->findChild<QPushButton *>("primary")->click();
        done();
        CHECK(place->toolTip() == "Morning.mid" && !QFile::exists(files.at("own/Morning (2).mid")));
        // A MIDI is preferred to the sound that it was made of, and both files can come at once.
        other.take({files.at("own/Morning.mp3"), files.at("own/Morning.mid"), files.at("own/Morning.mscz")});
        CHECK(stop->text() != say("やめる", "Stop"));
        settle(other);
        store(files.at("own/Noon.wav"), "normal");
        other.take({files.at("Evening Walk.mscz"), files.at("own/Noon.wav")});
        CHECK(stop->text() == say("やめる", "Stop") && other.busy());
        done();
        CHECK(place->toolTip() == "Evening Walk (2).mid" && part<QPushButton>(other, "goal")->isEnabled());
        // Copied in the Explorer
        store(files.at("own/Silent.flac"), "silent");
        auto copied = new QMimeData;
        copied->setUrls({QUrl::fromLocalFile(files.at("own/Silent.flac"))});
        QApplication::clipboard()->setMimeData(copied);
        QKeyEvent paste(QEvent::KeyPress, Qt::Key_V, Qt::ControlModifier);
        QApplication::sendEvent(&other, &paste);
        CHECK(stop->text() == say("やめる", "Stop"));
        done();
        CHECK(words(other).contains(say("聞き取れません", "No notes")) && place->toolTip().isEmpty());
        other.close();
    }
    {
        // Before the tools are there, it says how much they need.
        Tools nothing(false);
        Window other;
        other.show();
        store(files.at("own/New.wav"), "normal");
        other.take({files.at("own/New.wav")});
        auto question = other.findChild<QDialog *>();
        CHECK(question && question->findChild<QPushButton *>("primary")->text() ==
                              say("準備して採譜する", "Set up and transcribe"));
        pause(50);
        picture(*question, "sound");
        question->reject();
        CHECK(part<QPushButton>(other, "link")->text() != say("やめる", "Stop"));
        other.close();
    }
}

// The end of a transcription is told by Windows, but only while the user is away.
void notice() {
    Tools all;
    Files files;
    const auto text = buildScore(samplePiece());
    files.score("Evening Walk.mscz", text);
    files.midi("a.mid", text, {.pedal = true});
    qputenv("TEST_MIDI", files.at("a.mid").toUtf8());
    for (const char *name : {"Dawn.mp3", "Morning.mp3", "Noon.mp3"})
        store(files.at(name), "normal");
    store(files.at("Night.mp3"), "silent");
    Window window;
    window.show();
    window.activateWindow();
    CHECK(until([&] { return QApplication::activeWindow() == &window; }));
    window.take({files.at("Evening Walk.mscz")});
    settle(window);
    const auto told = [&] {
        const auto icon = window.findChild<QSystemTrayIcon *>();
        return icon && icon->isVisible() ? icon->toolTip() : QString();
    };
    const auto hear = [&](const char *name, auto leave) {
        window.take({files.at(name)});
        auto stop = part<QPushButton>(window, "link");
        CHECK(stop->text() == say("やめる", "Stop") && told().isEmpty());
        leave();
        CHECK(until([&] { return stop->text() != say("やめる", "Stop") && !window.busy(); }));
        settle(window);
    };
    const auto comeBack = [&] {
        CHECK(until([&] { return QApplication::activeWindow() == &window; }));
        CHECK(!window.isMinimized() && told().isEmpty());
    };
    hear("Dawn.mp3", [] {});
    CHECK(told().isEmpty());

    hear("Morning.mp3", [&] { window.showMinimized(); });
    CHECK(told() == say("採譜が終わりました", "Transcription finished"));
    CHECK(part<QPushButton>(window, "goal")->isEnabled()); // the score was matched meanwhile
    emit window.findChild<QSystemTrayIcon *>()->messageClicked();
    comeBack();

    const auto goAway = [&] {
        QWindowSystemInterface::handleFocusWindowChanged(nullptr);
        CHECK(until([] { return !QApplication::activeWindow(); }));
    };
    hear("Noon.mp3", goAway);
    CHECK(told() == say("採譜が終わりました", "Transcription finished"));
    window.activateWindow(); // without the notification
    comeBack();

    hear("Night.mp3", goAway);
    CHECK(told() == say("採譜できませんでした", "Transcription failed"));
    emit window.findChild<QSystemTrayIcon *>()->activated(QSystemTrayIcon::Trigger);
    comeBack();
}

// The real tools and a real video. Needs the network and some minutes, so it only runs
// when it is asked for: window-test real <folder for the tools and the result> <link>,
// or "update" or "remove" in place of the link.
void real() {
    const auto link = QCoreApplication::arguments().value(3);
    QSettings().setValue("tools", pictures + "/tools");
    QSettings().setValue("performances", pictures);
    QNetworkAccessManager network;
    Listener listener(&network);
    QString last;
    QElapsedTimer clock;
    clock.start();
    QObject::connect(&listener, &Listener::changed, [&] {
        if (const auto now = listener.report(); now != last)
            std::cout << clock.elapsed() / 1000 << " s  " << now.toUtf8().constData() << std::endl;
        last = listener.report();
    });
    End end(listener);
    if (link == "update")
        listener.update();
    else if (link == "remove")
        listener.remove();
    else
        listener.listen(readLink(link).value_or(Source{}));
    while (!end.over)
        pause(50);
    std::cout << clock.elapsed() / 1000 << " s  " << end.midi.toUtf8().constData() << end.problem.toUtf8().constData()
              << end.message.toUtf8().constData()
              << (end.tidy ? "  tidy" : "") << "\n" << listener.versions().toUtf8().constData() << std::endl;
    CHECK(end.problem.isEmpty());
}

// The window at work, one picture for every 50 ms, with a pointer that acts like a hand.
// The animations follow the pictures and not the clock, so that none of them stutters.
class Film : public QAnimationDriver {
  public:
    Film(Window &window, const QString &name) : window(window), name(name), at(window.width() + 30, window.height() * .8) {
        keeper.setDuration(1000);
        keeper.setLoopCount(-1); // the time must not stop between two animations
        install();
        keeper.start();
        real.start();
    }
    ~Film() override {
        keeper.stop();
        uninstall();
        saving.waitForDone();
    }
    qint64 elapsed() const override { return frames * 50; }

    void wait(int ms) {
        for (; ms > 0; ms -= 50)
            shoot();
    }
    void go(QPointF to, int ms) {
        const auto from = at;
        for (int i = 1, steps = ms / 50; i <= steps; ++i) {
            at = from + (to - from) * eased(Ease::Glide, double(i) / steps);
            if (carried.isEmpty())
                mouse(QEvent::MouseMove, Qt::NoButton, Qt::NoButton);
            shoot();
        }
    }
    void go(QWidget *to, int ms) { go(QPointF(to->mapTo(&window, to->rect().center())) + QPointF(8, 4), ms); }
    void click(QWidget *on, int ms) {
        go(on, ms);
        wait(150);
        mouse(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
        wait(100);
        mouse(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton);
    }
    void leave() { go(QPointF(window.width() + 30, window.height() * .8), 900); } // to where it came from
    void bring(const QStringList &files, QWidget *to) {
        QMimeData data;
        QList<QUrl> places;
        for (const auto &file : files)
            places << QUrl::fromLocalFile(file);
        data.setUrls(places);
        carried = files;
        QDragEnterEvent enter(at.toPoint(), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&window, &enter);
        go(to, 1100);
        wait(300);
        QDropEvent drop(at, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&window, &drop);
        carried.clear();
    }

  private:
    void mouse(QEvent::Type type, Qt::MouseButton button, Qt::MouseButtons buttons) {
        QMouseEvent event(type, at, at, window.mapToGlobal(at), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(window.windowHandle(), &event);
    }
    void shoot() {
        ++frames;
        advance();
        pause(int(qMax<qint64>(1, elapsed() - real.elapsed()))); // the threads and the tools need real time
        auto image = window.grab().toImage();
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(at);
        p.setFont(window.font());
        for (int i = 0; i < carried.size(); ++i) {
            const auto file = QFileInfo(carried[i]).fileName();
            const QRectF chip(14, 20 + 32 * i, p.fontMetrics().horizontalAdvance(file) + 24, 28);
            p.setPen(theme().line);
            p.setBrush(theme().chosen);
            p.drawRoundedRect(chip, 6, 6);
            p.setPen(theme().ink);
            p.drawText(chip, Qt::AlignCenter, file);
        }
        p.setPen(QPen(Qt::black, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::white);
        p.drawPolygon(QPolygonF{{0, 0}, {0, 17}, {3.9, 13.4}, {6.5, 19.3}, {9.2, 18.1}, {6.7, 12.4}, {12, 12}});
        saving.start([image, file = QString("%1/%2-%3.png").arg(pictures, name).arg(frames, 3, 10, QChar('0'))] {
            image.save(file);
        });
    }

    Window &window;
    const QString name;
    QPointF at; // the pointer
    QStringList carried;
    QVariantAnimation keeper;
    QElapsedTimer real;
    QThreadPool saving;
    int frames = 0;
};

// The pictures of the films in the README: window-test film <folder>. The music is made up.
void film() {
    Tools tools;
    Files files;
    const auto text = buildScore(samplePiece(), "4.70", "Evening Walk");
    const auto score = files.at("Evening Walk.mscz"), midi = files.at("Evening Walk.mid");
    files.score("Evening Walk.mscz", text);
    const Player player{.seed = 7, .beat = .62, .rubato = .16, .missing = .02, .wrong = .01, .pedal = true};
    files.midi("Evening Walk.mid", text, player);
    const auto open = [](Window &window, QSize size) {
        window.setAttribute(Qt::WA_ShowWithoutActivating);
        window.setWindowFlag(Qt::FramelessWindowHint); // can be higher than the screen
        window.resize(size);
        window.move(-4000, -4000); // away from the real pointer
        window.show();
        settle(window);
        pause(2500); // the string comes to rest
    };
    {
        Window window;
        open(window, {840, 720});
        Film film(window, "write");
        film.wait(500);
        film.bring({score, midi}, part<QWidget>(window, "performance"));
        film.wait(2900);
        film.click(part<QWidget>(window, "goal"), 800);
        film.wait(600);
        film.leave();
        film.wait(2000);
        CHECK(QFile::remove(files.at(say("Evening Walk (演奏).mscz", "Evening Walk (performance).mscz"))));
    }
    {
        Window window;
        open(window, {840, 760});
        window.take({score, midi});
        settle(window);
        Film film(window, "width");
        film.wait(900);
        for (const char *step : {"width1", "width2", "width3"}) {
            film.click(part<QWidget>(window, step), 800);
            film.wait(1400);
        }
        film.wait(600);
        film.click(part<QWidget>(window, "width0"), 800);
        film.leave();
        film.wait(700);
    }
    QSettings().setValue("dark", false);
    {
        Window window;
        open(window, {840, 860});
        files.midi("Evening Walk.mid", text, {.seed = 7, .beat = .62, .rubato = .16, .spread = .03, .pedal = true});
        window.take({score, midi});
        settle(window);
        part<QRadioButton>(window, "pace0")->click();
        settle(window);
        Film film(window, "tempo");
        film.wait(900);
        for (const char *pace : {"pace1", "pace2"}) {
            film.click(part<QWidget>(window, pace), 800);
            film.wait(1500);
        }
        const auto chart = part<QWidget>(window, "chart");
        const auto measure = [&](double number) {
            return QPointF(chart->mapTo(&window, QPoint(44, 0))) +
                   QPointF((chart->width() - 56) * (number - .5) / 32, chart->height() * .36);
        };
        film.go(measure(12), 800);
        film.go(measure(20), 1400);
        film.wait(1800);
        CHECK(chart->accessibleDescription().startsWith(say("20小節", "Measure 20")));
        film.leave();
        film.wait(500);
    }
    QSettings().setValue("dark", true);
    {
        files.midi("heard.mid", text, player);
        qputenv("TEST_MIDI", files.at("heard.mid").toUtf8());
        CHECK(QFile::remove(midi));
        const auto sound = files.at("Evening Walk.mp3");
        store(sound, "film");
        Window window;
        open(window, {720, 620});
        window.take({score});
        settle(window);
        Film film(window, "listen");
        film.wait(500);
        film.bring({sound}, part<QWidget>(window, "performance"));
        film.leave();
        const auto goal = part<QWidget>(window, "goal");
        for (int i = 0; i < 200 && !goal->isEnabled(); ++i)
            film.wait(50);
        film.wait(3600);
        CHECK(goal->isEnabled());
    }
}
} // namespace

int main(int argc, char **argv) {
    if (const auto name = QString::fromLocal8Bit(argv[0]); name.endsWith("python.exe") || name.endsWith("uv.exe")) {
        QCoreApplication tool(argc, argv);
        return pretend(tool.arguments());
    }
    if (QString::fromLocal8Bit(argv[0]).endsWith("MuseScore4.exe")) {
        QCoreApplication program(argc, argv);
        store(program.applicationFilePath() + ".txt", program.arguments().value(1).toUtf8());
        return 0;
    }
    QApplication app(argc, argv);
    const std::pair<const char *, void (*)()> all[] = {
        {"names", names}, {"finding-musechan", findingMuseChan}, {"motion", motion}, {"whole-way", wholeWay}, {"musechan", museChan}, {"settings", settings},
        {"problems", problems}, {"next-song", nextSong}, {"changes", changes}, {"updates", updates},
        {"language", language}, {"links", links}, {"tools", tools}, {"video", video}, {"still", still}, {"sound", sound},
        {"notice", notice}};
    const auto wanted = app.arguments().value(1);
    pictures = app.arguments().value(2);
    // Isolate each run, including first-launch and update preferences.
    QTemporaryDir preferences;
    if (!preferences.isValid())
        return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, preferences.path());
    app.setOrganizationName("NuanceChan-test");
    app.setApplicationName(wanted.isEmpty() ? "all" : wanted);
    app.setStyle("Fusion");
    app.setWindowIcon(QIcon(":/src/app.ico"));
    QFont font("Yu Gothic UI");
    font.setPixelSize(13);
    app.setFont(font);
    QtWords qtWords;
    app.installTranslator(&qtWords);
    english = qgetenv("SPEAK") == "en";
    for (const auto &[name, run] : all)
        if (wanted.isEmpty() || wanted == name) {
            QSettings().clear();
            run();
        }
    if (wanted == "real")
        real();
    if (wanted == "film")
        film();
    QSettings().clear();
    std::cout << (failures ? "failed\n" : "ok\n");
    return failures ? 1 : 0;
}
