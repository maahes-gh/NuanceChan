// A recording or the link of a video instead of a MIDI: asks what to do and follows the work.
#include "window.h"
#include "language.h"
#include <QApplication>
#include <QBoxLayout>
#include <QClipboard>
#include <QDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMimeData>
#include <QStyle>
#include <QSystemTrayIcon>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace {
// Qt does not know that the file dialog of Windows belongs to this program.
bool isInFront() {
    DWORD process = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &process);
    return QApplication::activeWindow() || process == GetCurrentProcessId();
}
} // namespace

void Window::followListener() {
    connect(linkButton, &QPushButton::clicked, this, [this] {
        if (listener.hasSource()) {
            listener.cancel();
            performanceCard->invite();
            showInvitation();
        } else {
            askLink(QApplication::clipboard()->text());
        }
    });
    connect(&listener, &Listener::changed, this, [this] {
        if (listener.hasSource())
            showListening();
        linkButton->setText(listener.hasSource() ? say("やめる", "Stop") : say("動画のリンク…", "Video link…"));
    });
    connect(&listener, &Listener::finished, this, [this](const QString &midi, bool tidy) {
        heard = homeless = midi;
        if (!tidy)
            rough = midi;
        takeHeard();
        notify(say("採譜が終わりました", "Transcription finished"), listener.title());
    });
    connect(&listener, &Listener::failed, this, [this](const QString &problem) {
        if (!performanceCard->isWorking())
            return; // it was about the tools
        performanceCard->invite();
        trouble = problem;
        if (!busy())
            showTrouble();
        notify(say("採譜できませんでした", "Transcription failed"), problem);
    });
}

// A transcription takes minutes, so the user may be doing something else by now.
void Window::notify(const QString &title, const QString &text) {
    if (!isMinimized() && isInFront())
        return;
    QApplication::alert(this);
    if (!notice) {
        notice = new QSystemTrayIcon(windowIcon(), this);
        const auto comeBack = [this] {
            setWindowState(windowState() & ~Qt::WindowMinimized);
            raise();
            activateWindow();
            notice->hide();
        };
        connect(notice, &QSystemTrayIcon::messageClicked, this, comeBack);
        connect(notice, &QSystemTrayIcon::activated, this, comeBack);
        connect(qApp, &QGuiApplication::applicationStateChanged, notice, [this](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive)
                notice->hide();
        });
    }
    notice->setToolTip(title);
    notice->show();
    notice->showMessage(title, text, windowIcon());
}

// Why there is no performance. While a score is being read this has to wait.
void Window::showTrouble() {
    showInvitation();
    chart->clear(std::exchange(trouble, {}), Chart::Mood::Problem);
    announce(chart);
}

void Window::takeHeard() {
    if (!heard.isEmpty() && !busy())
        load({}, std::exchange(heard, {}));
}

void Window::showListening() {
    performanceCard->work(listener.title().isEmpty() ? say("動画から採譜", "Transcribing a video") : listener.title(),
                          listener.report(), listener.part());
}

// Takes the MIDI that was made before, unless a fresh one is wanted.
void Window::hear(const Source &source, bool fresh) {
    if (const auto before = heardBefore(source); !before.isEmpty() && !fresh) {
        heard = homeless = before;
        return takeHeard();
    }
    showDone(false);
    trouble.clear();
    performance.reset();
    performancePath.clear();
    result.reset();
    performanceCard->work(say("動画から採譜", "Transcribing a video"), say("準備しています…", "Getting ready…"), 0);
    listener.listen(source);
    if (listener.hasSource() && !busy())
        showInvitation();
}

void Window::askLink(const QString &text) {
    if (!busy())
        ask({}, text);
}

// A file was chosen on purpose, so there is only a question when there is something to decide.
void Window::askSound(const QString &file) {
    const auto sound = readSound(file);
    if (listener.ready() && !listener.busy() && heardBefore(sound).isEmpty())
        hear(sound, true);
    else
        ask(sound, {});
}

void Window::ask(const std::optional<Source> &sound, const QString &text) {
    if (listener.hasSource() || findChild<QDialog *>())
        return;
    auto dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(sound ? say("音源から採譜", "Transcribe a recording") : say("動画から採譜", "Transcribe a video"));
    auto layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(24, 20, 24, 18);
    layout->setSpacing(8);
    layout->setSizeConstraint(QLayout::SetFixedSize);
    layout->addStrut(480);

    auto label = new QLabel(say("ピアノ演奏の動画のリンク", "Link of a piano video"));
    label->setObjectName("summary");
    label->setTextFormat(Qt::PlainText);
    auto line = new QLineEdit;
    line->setObjectName("address");
    line->setPlaceholderText("https://…");
    label->setBuddy(line);
    layout->addWidget(label);
    layout->addWidget(line);
    if (sound) {
        const auto name = sound->place.fileName();
        label->ensurePolished();
        label->setText(label->fontMetrics().elidedText(name, Qt::ElideMiddle, 480));
        label->setToolTip(name.toHtmlEscaped());
        line->hide();
    }
    auto state = new QLabel;
    state->setTextFormat(Qt::PlainText);
    state->setWordWrap(true);
    state->setMinimumHeight(38);
    state->setAlignment(Qt::AlignTop);
    layout->addWidget(state);

    const auto add = [&](const QString &words) {
        auto note = new QLabel(words);
        note->setObjectName("detail");
        note->setWordWrap(true);
        note->setOpenExternalLinks(true);
        layout->addWidget(note);
        return note;
    };
    if (!sound)
        add(say("YouTube、ニコニコ動画、X、Instagramなど、yt-dlpが対応しているサイトで使えます。"
                "ログインが必要な動画には対応していません。",
                "Works with YouTube, Niconico, X, Instagram and all other sites that yt-dlp supports. "
                "Videos that need a login cannot be used."));
    add(QString(sound
                    ? say("このパソコンの中で採譜します。演奏と同じくらいの時間がかかります。元のファイルは変わりません。",
                          "It is transcribed on this PC, which takes about as long as the music. The file is not changed. ")
                    : say("音声を取り込み、このパソコンの中で採譜します。動画と同じくらいの時間がかかります。",
                          "The sound is downloaded and transcribed on this PC, which takes about as long as the video. ")) +
        say("採譜したMIDIは、照合した楽譜と同じフォルダーに保存します。"
            "楽譜を選ぶまでは「ドキュメント」の「NuanceChan」に置きます。",
            "The MIDI is saved next to the score that it matches. Until you choose one, it stays in "
            "\"NuanceChan\" in your documents."));
    if (!listener.ready())
        add(say("初めて使うときは、採譜ツールを準備します。約0.8 GBをダウンロードし、ディスクを約1.6 GB使います。"
                "準備には数分かかります。",
                "The first time, the transcription tools are set up. This downloads about 0.8 GB, uses about "
                "1.6 GB of disk space and takes a few minutes."));
    add((sound ? QString()
               : say("ダウンロードが認められている動画を使ってください。", "Use videos that you are allowed to download. ")) +
        say("採譜に使うDuETのモデルは、"
            "<a href='https://creativecommons.org/licenses/by-nc/4.0/deed.ja'>非営利の目的</a>に限って使えます。",
            "The DuET model used here is for "
            "<a href='https://creativecommons.org/licenses/by-nc/4.0/deed.en'>non-commercial purposes</a> only."))
        ->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    layout->addSpacing(8);

    auto row = new QHBoxLayout;
    row->addStretch();
    auto cancel = new Button(say("キャンセル", "Cancel"));
    auto repeat = new Button(say("もう一度採譜する", "Transcribe again"));
    repeat->setObjectName("again");
    auto start = new Button;
    start->setObjectName("primary");
    start->setDefault(true);
    for (QPushButton *button : {cancel, repeat, start})
        row->addWidget(button);
    layout->addLayout(row);

    const auto tell = [state](const QString &words, bool problem) {
        state->setObjectName(problem ? "alarm" : "detail");
        state->style()->polish(state); // looks the colour up again
        state->setText(words);
        if (problem) {
            announce(state);
        }
    };
    const auto wanted = [sound, line] { return sound ? sound : readLink(line->text()); };
    const auto refresh = [this, sound, wanted, repeat, start, tell] {
        const auto source = wanted();
        const auto before = source ? heardBefore(*source) : QString();
        repeat->setVisible(!before.isEmpty());
        start->setText(!before.isEmpty()   ? say("保存したMIDIを使う", "Use the saved MIDI")
                       : listener.ready() ? say("採譜する", "Transcribe")
                                          : say("準備して採譜する", "Set up and transcribe"));
        tell(before.isEmpty() ? QString()
             : (sound ? say("前に採譜した音源です。　", "Transcribed before: ")
                      : say("前に採譜した動画です。　", "Transcribed before: ")) +
                   QFileInfo(before).fileName(),
             false);
    };
    const auto go = [this, dialog, line, wanted, tell](bool fresh) {
        const auto source = wanted();
        if (!source) {
            tell(say("動画か投稿のページのリンクを貼り付けてください。プレイリストやチャンネルは使えません。",
                     "Paste the link of a video or a post. Playlists and channels cannot be used."), true);
            line->setFocus();
            line->selectAll();
            return;
        }
        if (listener.busy())
            return tell(say("採譜ツールを更新しています。終わってからもう一度お試しください。",
                            "The transcription tools are being updated. Try again when that is done."), true);
        dialog->accept();
        hear(*source, fresh);
    };
    connect(line, &QLineEdit::textChanged, dialog, refresh);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(repeat, &QPushButton::clicked, dialog, [go] { go(true); });
    connect(start, &QPushButton::clicked, dialog, [go] { go(false); });
    if (const auto video = readLink(text))
        line->setText(video->place.toString());
    refresh();
    line->selectAll();
    if (sound)
        start->setFocus();
    Entrance::prepare(dialog);
    dialog->open();
}

void Window::keyPressEvent(QKeyEvent *event) {
    const auto clipboard = QApplication::clipboard()->mimeData();
    if (!event->matches(QKeySequence::Paste) || !clipboard)
        return QWidget::keyPressEvent(event);
    if (const auto files = filesOf(clipboard); !files.isEmpty())
        take(files); // copied in the Explorer
    else if (readLink(clipboard->text()))
        askLink(clipboard->text());
}
