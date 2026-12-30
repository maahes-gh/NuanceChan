// Uses the window the way a person does: files in, settings, a new score out.
// With a folder as argument, it stores pictures of what it sees.
#include "piece.h"
#include "theme.h"
#include "window.h"
#include <QApplication>
#include <QDir>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMimeData>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <private/qzipwriter_p.h>
#include <algorithm>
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

void picture(QWidget &window, const QString &name) {
    if (!pictures.isEmpty())
        window.grab().save(pictures + "/" + name + ".png");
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
    Files files;
    store(files.at("a.b.mscz"), "x");
    CHECK(freeName(files.at("a.b.mscz")) == files.at("a.b (演奏).mscz"));
    store(files.at("a.b (演奏).mscz"), "x");
    CHECK(freeName(files.at("a.b.mscz")) == files.at("a.b (演奏 2).mscz"));
    CHECK(freeName(files.at("a.b (演奏).mscz")) == files.at("a.b (演奏 2).mscz"));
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
    CHECK(words(window).contains("照合しました"));
    CHECK(!words(window).contains("ペダルの記録がない"));

    // The arrows lead through the measures.
    auto chart = window.findChild<QWidget *>("chart");
    const auto key = [&](int code) {
        QKeyEvent event(QEvent::KeyPress, code, Qt::NoModifier);
        QApplication::sendEvent(chart, &event);
    };
    key(Qt::Key_Home);
    CHECK(chart->accessibleDescription().startsWith("1小節"));
    for (int i = 0; i < 11; ++i)
        key(Qt::Key_Right);
    CHECK(chart->accessibleDescription().startsWith("12小節"));
    picture(window, "4-pointer");
    key(Qt::Key_End);
    CHECK(chart->accessibleDescription().startsWith("32小節"));
    key(Qt::Key_Escape);

    goal->click();
    settle(window);
    picture(window, "5-done");
    const auto output = files.at("Evening Walk (演奏).mscz");
    CHECK(QFile::exists(output));
    CHECK(openScore(files.at("Evening Walk.mscz"))->score->document.text() == text); // the original is untouched
    const auto made = openScore(output);
    CHECK(made->inner == QString::fromUtf8("夕方の散歩.mscx"));
    CHECK(made->score->notes.size() == openScore(files.at("Evening Walk.mscz"))->score->notes.size());
    CHECK(QString::fromStdString(made->score->document.text()).contains("<velocity>"));
    CHECK(made->archive.contains("Excerpts/1_Piano/1_Piano.mscx"));
    goal->click();
    settle(window);
    CHECK(QFile::exists(files.at("Evening Walk (演奏 2).mscz")));

    for (auto button : window.findChildren<QPushButton *>())
        if (button->toolTip() == "明るい画面にする") {
            button->click();
            pause(animated() ? 420 : 20);
            picture(window, "6-curtain");
            break;
        }
    settle(window);
    CHECK(!theme().dark);
    picture(window, "7-light");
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
    CHECK(words(window).contains("ペダルの記録がない"));
    CHECK(words(window).contains("スウィング"));
    picture(window, "8-notes");
    auto goal = part<QPushButton>(window, "goal");
    const auto boxes = window.findChildren<QCheckBox *>();
    CHECK(boxes.size() == 3);
    for (auto box : boxes)
        box->setChecked(false);
    settle(window);
    CHECK(!goal->isEnabled());
    boxes[0]->setChecked(true);
    settle(window);
    goal->click();
    settle(window);
    const auto made = QString::fromStdString(openScore(files.at("a (演奏).mscz"))->score->document.text());
    CHECK(made.contains("<velocity>"));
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
    };
    says({"picture.png"}, "使えるのは");
    says({"text.mid"}, "MIDIファイルではありません");
    says({"broken.mscz"}, "壊れています");
    picture(window, "9-problem");
    says({"old.mscx"}, "4.5以降");
    says({"nowhere.mid"}, "開けません");
    says({"low.mscz", "high.mid"}, "同じ音がほとんど見つかりません");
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
    const auto text = buildScore(samplePiece());
    files.score("a.mscz", text);
    files.midi("a.mid", text, {});
    Window window;
    window.show();
    window.take({files.at("a.mscz")});
    settle(window);
    const auto before = words(window);
    auto bars = samplePiece();
    bars.pop_back();
    pause(30);
    files.score("a.mscz", buildScore(bars));
    window.activateWindow();
    QEvent event(QEvent::ActivationChange);
    QApplication::sendEvent(&window, &event);
    settle(window);
    CHECK(window.findChild<QPushButton *>("score")->accessibleDescription().startsWith("31小節"));
}
} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const std::pair<const char *, void (*)()> all[] = {
        {"names", names}, {"whole-way", wholeWay}, {"settings", settings}, {"problems", problems}, {"next-song", nextSong}, {"changes", changes}};
    const auto wanted = app.arguments().value(1);
    pictures = app.arguments().value(2);
    // Settings of its own, so that those of the user stay as they are.
    app.setOrganizationName("NuanceChan-test");
    app.setApplicationName(wanted.isEmpty() ? "all" : wanted);
    app.setStyle("Fusion");
    QFont font("Yu Gothic UI");
    font.setPixelSize(13);
    app.setFont(font);
    for (const auto &[name, run] : all)
        if (wanted.isEmpty() || wanted == name) {
            QSettings().clear();
            run();
        }
    QSettings().clear();
    std::cout << (failures ? "failed\n" : "ok\n");
    return failures ? 1 : 0;
}
