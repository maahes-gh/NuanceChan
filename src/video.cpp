// A link instead of a file: asks for the video and follows the work on it.
#include "window.h"
#include <QApplication>
#include <QBoxLayout>
#include <QClipboard>
#include <QDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLineEdit>
#include <QStyle>

void Window::followListener() {
    connect(linkButton, &QPushButton::clicked, this, [this] {
        if (listener.hasVideo()) {
            listener.cancel();
            performanceCard->invite();
            showInvitation();
        } else {
            askLink(QApplication::clipboard()->text());
        }
    });
    connect(&listener, &Listener::changed, this, [this] {
        if (listener.hasVideo())
            showListening();
        linkButton->setText(listener.hasVideo() ? "やめる" : "動画のリンク…");
    });
    connect(&listener, &Listener::finished, this, [this](const QString &midi, bool tidy) {
        heard = midi;
        if (!tidy)
            rough = midi;
        takeHeard();
        QApplication::alert(this); // the user may be doing something else by now
    });
    connect(&listener, &Listener::failed, this, [this](const QString &problem) {
        if (!performanceCard->isWorking())
            return; // it was about the tools
        performanceCard->invite();
        trouble = problem;
        if (!busy())
            showTrouble();
        QApplication::alert(this);
    });
}

// Why there is no performance. While a score is being read this has to wait.
void Window::showTrouble() {
    showInvitation();
    chart->clear(std::exchange(trouble, {}), true);
    announce(chart);
}

void Window::takeHeard() {
    if (!heard.isEmpty() && !busy())
        load({}, std::exchange(heard, {}));
}

void Window::showListening() {
    performanceCard->work(listener.title().isEmpty() ? "動画から採譜" : listener.title(), listener.report(),
                          listener.part());
}

void Window::listen(const Video &video) {
    showDone(false);
    trouble.clear();
    performance.reset();
    result.reset();
    performanceCard->work("動画から採譜", "準備しています…", 0);
    listener.listen(video);
    if (listener.hasVideo())
        showInvitation();
}

void Window::askLink(const QString &text) {
    if (busy() || listener.hasVideo() || findChild<QDialog *>())
        return;
    auto dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("動画から採譜");
    auto layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(24, 20, 24, 18);
    layout->setSpacing(8);
    layout->setSizeConstraint(QLayout::SetFixedSize);
    layout->addStrut(480);

    auto label = new QLabel("ピアノ演奏の動画のリンク");
    label->setObjectName("summary");
    auto line = new QLineEdit;
    line->setObjectName("address");
    line->setPlaceholderText("https://…");
    label->setBuddy(line);
    layout->addWidget(label);
    layout->addWidget(line);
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
    add("YouTube、ニコニコ動画、X、Instagramなど、yt-dlpが対応しているサイトで使えます。"
        "ログインが必要な動画には対応していません。");
    add("音声を取り込み、このパソコンの中で採譜します。動画と同じくらいの時間がかかります。"
        "採譜したMIDIだけを「ドキュメント」の「NuanceChan」フォルダーに残します。");
    if (!listener.ready())
        add("初めて使うときは、採譜ツールを準備します。約0.8 GBをダウンロードし、ディスクを約1.7 GB使います。"
            "準備には数分かかります。");
    add("ダウンロードが認められている動画を使ってください。採譜に使うDuETのモデルは、"
        "<a href='https://creativecommons.org/licenses/by-nc/4.0/deed.ja'>非営利の目的</a>に限って使えます。")
        ->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    layout->addSpacing(8);

    auto row = new QHBoxLayout;
    row->addStretch();
    auto cancel = new QPushButton("キャンセル");
    auto repeat = new QPushButton("もう一度採譜する");
    repeat->setObjectName("again");
    auto start = new QPushButton;
    start->setObjectName("primary");
    start->setDefault(true);
    for (auto button : {cancel, repeat, start})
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
    const auto refresh = [this, line, repeat, start, tell] {
        const auto video = readLink(line->text());
        const auto before = video ? heardBefore(*video) : QString();
        repeat->setVisible(!before.isEmpty());
        start->setText(!before.isEmpty() ? "保存したMIDIを使う" : listener.ready() ? "採譜する" : "準備して採譜する");
        tell(before.isEmpty() ? QString() : "前に採譜した動画です。　" + QFileInfo(before).fileName(), false);
    };
    const auto go = [this, dialog, line, tell](bool fresh) {
        const auto video = readLink(line->text());
        if (!video) {
            tell("動画か投稿のページのリンクを貼り付けてください。プレイリストやチャンネルは使えません。", true);
            line->setFocus();
            line->selectAll();
            return;
        }
        if (listener.busy())
            return tell("採譜ツールを更新しています。終わってからもう一度お試しください。", true);
        const auto before = heardBefore(*video);
        dialog->accept();
        if (before.isEmpty() || fresh)
            return listen(*video);
        heard = before;
        takeHeard();
    };
    connect(line, &QLineEdit::textChanged, dialog, refresh);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(repeat, &QPushButton::clicked, dialog, [go] { go(true); });
    connect(start, &QPushButton::clicked, dialog, [go] { go(false); });
    if (const auto video = readLink(text))
        line->setText(video->page.toString());
    refresh();
    line->selectAll();
    dialog->open();
}

void Window::keyPressEvent(QKeyEvent *event) {
    if (event->matches(QKeySequence::Paste) && readLink(QApplication::clipboard()->text()))
        askLink(QApplication::clipboard()->text());
    else
        QWidget::keyPressEvent(event);
}
