// Uses the window the way a person does: files in, settings, a new score out.
// With a folder as argument, it stores pictures of what it sees.
#include "piece.h"
#include "theme.h"
#include "window.h"
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDir>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QProcess>
#include <QRadioButton>
#include <QSettings>
#include <QSslSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <private/qzipreader_p.h>
#include <private/qzipwriter_p.h>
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

void picture(QWidget &window, const QString &name) {
    if (!pictures.isEmpty())
        window.grab().save(pictures + "/" + name + ".png");
}

// Capture the real animation at even time intervals for the README.
void unfoldFrames(Window &window) {
    if (pictures.isEmpty() || !animated())
        return;
    for (auto motion : window.findChildren<QVariantAnimation *>()) {
        if (motion->duration() != 1400)
            continue;
        motion->start();
        motion->pause();
        for (int frame = 0; frame <= 28; ++frame) {
            motion->setCurrentTime(frame * 50);
            picture(window, QString("frame-%1").arg(frame, 2, 10, QChar('0')));
        }
        motion->stop();
    }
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
    unfoldFrames(window);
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
    CHECK(chart->accessibleDescription().contains("矢印キー"));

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
    CHECK(!goal->isVisible());
    part<QPushButton>(window, "another")->click();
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
    part<QRadioButton>(window, "pace2")->click();
    settle(window);
    picture(window, "light-result");
    key(Qt::Key_Home);
    for (int i = 0; i < 19; ++i)
        key(Qt::Key_Right);
    CHECK(chart->accessibleDescription().startsWith("20小節"));
    picture(window, "light-detail");
}

void museChan() {
    Files files;
    const auto text = buildScore(samplePiece(), "4.70", "Evening Walk");
    const auto source = files.at("曲.msczchan");
    const auto output = files.at("曲 (演奏).msczchan");
    const QByteArray style = "<museScore><Style><custom>123</custom></Style></museScore>";
    files.score("曲.msczchan", text, style);
    files.score("曲.mscz", text);
    files.midi("曲.mid", text, {.seed = 7, .beat = .62, .rubato = .16, .pedal = true});
    CHECK(isScore("曲.MSCZCHAN") && !isScore("曲.msczchan.bak"));
    CHECK(freeName(source) == output);
    const auto original = openScore(source);
    Window window;
    window.resize(720, 620);
    window.show();
    window.take({files.at("曲.mid")});
    settle(window);
    auto score = part<QPushButton>(window, "score");
    CHECK(score->toolTip() == "曲.msczchan"); // prefer the native format if both exist
    CHECK(part<QPushButton>(window, "musechan")->isVisible());
    auto fine = part<QRadioButton>(window, "pace0");
    auto smooth = part<QRadioButton>(window, "pace2");
    fine->click();
    smooth->click();
    fine->click(); // changing one's mind during calculation keeps the last choice
    settle(window);
    CHECK(fine->isChecked() && words(window).contains("短い音"));
    const auto chart = part<QWidget>(window, "chart");
    const auto previous = chart->accessibleName();
    smooth->setFocus(Qt::TabFocusReason);
    QKeyEvent key(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier);
    QApplication::sendEvent(smooth, &key);
    QApplication::sendEvent(smooth, &release);
    settle(window);
    CHECK(smooth->isChecked() && !fine->isChecked());
    CHECK(chart->accessibleName() != previous);
    CHECK(words(window).contains("数拍"));
    CHECK(window.size() == QSize(720, 620));
    picture(window, "chan");
    auto goal = part<QPushButton>(window, "goal");
    goal->click();
    settle(window);
    CHECK(part<QPushButton>(window, "open")->text() == "MuseChanで開く");
    picture(window, "chan-done");
    CHECK(openScore(source)->archive == original->archive);
    CHECK(!QFile::exists(files.at("曲 (演奏).mscz")));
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
    CHECK(freeName(output) == files.at("曲 (演奏 2).msczchan"));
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
    CHECK(!part<QPushButton>(window, "musechan")->isVisible());
    window.take({source});
    settle(window);
    CHECK(goal->isEnabled() && smooth->isChecked());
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
    CHECK(goal->isEnabled() && words(window).contains("ペダルを再生から外します"));
    pedal->setCurrentIndex(0);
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
    const auto curve = easing(Ease::Unfold);
    CHECK(curve.valueForProgress(.2) < .1);
    CHECK(curve.valueForProgress(.8) > .9);
    Column bar;
    CHECK(bar.fraction() == 0);
    bar.played = true;
    bar.matched = 3;
    bar.strikes = 5;
    CHECK(bar.fraction() == .6 && !bar.poor());
    bar.strikes = 10;
    CHECK(bar.fraction() == .3 && bar.poor());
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
    const auto about = [](Window &window) {
        for (auto button : window.findChildren<QPushButton *>())
            if (button->accessibleName() == "このアプリについて")
                button->click();
        pause(20);
        auto dialog = window.findChild<QDialog *>();
        CHECK(dialog && dialog->isVisible());
        return dialog;
    };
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

void links() {
    const auto page = [](const char *text) {
        const auto video = readLink(QString::fromUtf8(text));
        return video ? video->page.toString() : QString();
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
    const auto name = [](const char *text) { return readLink(QString::fromUtf8(text)).value_or(Video{}).id; };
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
        say(R"(@"\u5915\u65b9\u306e\u6563\u6b69: Evening / Walk")");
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
    say(R"({"step": "hear", "part": 0.5})");
    QThread::msleep(300);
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
        Tools nothing(false);
        Mirror server;
        server.body = "something else";
        Listener listener(&server);
        End end(listener);
        CHECK(!listener.ready() && !listener.installed() && listener.versions().isEmpty());
        listener.listen(*readLink("youtu.be/abcDEF_-123"));
        CHECK(listener.hasVideo() && listener.report().contains("準備"));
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
    CHECK(listener.busy() && !listener.hasVideo());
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
        while (link->text() == "やめる" && clock.elapsed() < 20000)
            pause(10);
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
    CHECK(link->text() == "やめる" && !window.busy());
    window.take({files.at("other.mid"), files.at("Evening Walk.mscz")}); // the score is taken, the MIDI file has to wait
    while (!card->accessibleDescription().contains("聞き取って") && link->text() == "やめる")
        pause(10);
    pause(150);
    picture(window, "listening");
    wait();
    CHECK(card->toolTip().contains("[normal00000].mid"));
    CHECK(part<QPushButton>(window, "goal")->isEnabled());
    picture(window, "listened");

    // The second time the file is there already.
    dialog = open("youtu.be/normal00000");
    CHECK(dialog->findChild<QPushButton *>("again")->isVisible());
    picture(*dialog, "link-again");
    dialog->findChild<QPushButton *>("primary")->click();
    settle(window);
    CHECK(link->text() != "やめる" && part<QPushButton>(window, "goal")->isEnabled());

    CHECK(!QSettings().value("folder").toString().contains(all.songs.path())); // files are chosen where they were before

    dialog = open("youtu.be/rough000000");
    dialog->findChild<QPushButton *>("primary")->click();
    wait();
    CHECK(words(window).contains("拍を読み取れません"));
    dialog = open("youtu.be/private0000");
    dialog->findChild<QPushButton *>("primary")->click();
    wait();
    CHECK(words(window).contains("ログイン") && card->toolTip().isEmpty());
    CHECK(!part<QPushButton>(window, "goal")->isEnabled());

    // The reason is still told when a score was being read at that moment.
    dialog = open("youtu.be/private0000");
    dialog->findChild<QPushButton *>("primary")->click();
    QThread::msleep(1500); // the answer is there, but not read yet
    window.take({files.at("Evening Walk.mscz")});
    CHECK(window.busy());
    wait();
    CHECK(words(window).contains("ログイン"));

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
    answer("採譜を続ける");
    CHECK(window.isVisible() && link->text() == "やめる");
    link->click();
    CHECK(link->text() != "やめる" && card->toolTip().isEmpty());

    for (auto button : window.findChildren<QPushButton *>())
        if (button->accessibleName() == "このアプリについて")
            button->click();
    pause(20);
    auto state = part<QLabel>(window, "toolState");
    CHECK(state->text().contains("yt-dlp 2026.1.1"));
    part<QPushButton>(window, "renewTools")->click();
    while (!state->text().contains("更新しました"))
        pause(10);
    CHECK(state->text().contains("yt-dlp 2026.2.2"));
    picture(*window.findChild<QDialog *>(), "about-tools");
    window.findChild<QDialog *>()->reject();
    pause(20);
    dialog = open("youtu.be/hanging0000");
    dialog->findChild<QPushButton *>("primary")->click();
    pause(100);
    answer("やめて閉じる");
    CHECK(!window.isVisible());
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
        listener.listen(readLink(link).value_or(Video{}));
    while (!end.over)
        pause(50);
    std::cout << clock.elapsed() / 1000 << " s  " << end.midi.toUtf8().constData() << end.problem.toUtf8().constData()
              << end.message.toUtf8().constData()
              << (end.tidy ? "  tidy" : "") << "\n" << listener.versions().toUtf8().constData() << std::endl;
    CHECK(end.problem.isEmpty());
}
} // namespace

int main(int argc, char **argv) {
    if (const auto name = QString::fromLocal8Bit(argv[0]); name.endsWith("python.exe") || name.endsWith("uv.exe")) {
        QCoreApplication tool(argc, argv);
        return pretend(tool.arguments());
    }
    QApplication app(argc, argv);
    const std::pair<const char *, void (*)()> all[] = {
        {"names", names}, {"motion", motion}, {"whole-way", wholeWay}, {"musechan", museChan}, {"settings", settings},
        {"problems", problems}, {"next-song", nextSong}, {"changes", changes}, {"updates", updates},
        {"links", links}, {"tools", tools}, {"video", video}};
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
    for (const auto &[name, run] : all)
        if (wanted.isEmpty() || wanted == name) {
            QSettings().clear();
            run();
        }
    if (wanted == "real")
        real();
    QSettings().clear();
    std::cout << (failures ? "failed\n" : "ok\n");
    return failures ? 1 : 0;
}
