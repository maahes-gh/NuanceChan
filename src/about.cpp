#include "window.h"
#include "language.h"
#include <QApplication>
#include <QBoxLayout>
#include <QDesktopServices>
#include <QDialog>
#include <QMessageBox>
#include <QSettings>
#include <QTimer>

namespace {
QString updateText(const Updates &updates) {
    switch (updates.state()) {
    case Updates::State::Unchecked:
        return say("まだ更新を確認していません。", "Updates have not been checked yet.");
    case Updates::State::Checking:
        return say("更新を確認しています…", "Checking for updates…");
    case Updates::State::Current:
        return say("最新のバージョンです。", "This is the latest version.");
    case Updates::State::Available:
        return QString(say("バージョン%1が公開されています。", "Version %1 is available."))
            .arg(updates.latest().version.toString());
    case Updates::State::NotPublished:
        return say("公開版が見つかりません。「更新履歴」からGitHubで確認できます。",
                   "No published version was found. See \"Releases\" on GitHub.");
    case Updates::State::Failed:
        return say("更新を確認できませんでした。時間をおいてもう一度お試しください。",
                   "Updates could not be checked. Try again later.");
    }
    return {};
}
} // namespace

// What turns a recording into a performance is kept up to date here, without an installer.
void Window::addTools(QDialog *dialog, QBoxLayout *layout) {
    auto state = new QLabel;
    state->setObjectName("toolState");
    state->setTextFormat(Qt::PlainText);
    state->setWordWrap(true);
    layout->addWidget(state);
    auto row = new QHBoxLayout;
    auto renew = new Button(say("yt-dlpを更新", "Update yt-dlp"));
    renew->setObjectName("renewTools");
    renew->setToolTip(say("動画をダウンロードできなくなったときに試してください。",
                          "Try this when videos can no longer be downloaded."));
    auto remove = new Button(say("ツールを削除…", "Remove tools…"));
    remove->setObjectName("removeTools");
    for (auto button : {renew, remove}) {
        button->setAutoDefault(false);
        row->addWidget(button);
    }
    row->addStretch();
    layout->addLayout(row);

    const auto refresh = [this, dialog, state, renew, remove](const QString &news = {}) {
        const bool ready = listener.ready();
        const auto now = listener.busy() ? listener.report()
                         : ready         ? listener.versions()
                         : listener.installed()
                             ? say("準備が途中です。次に採譜するときに続けます。",
                                   "The setup is not finished. It goes on the next time you transcribe.")
                             : say("まだ入っていません。初めて採譜するときに準備します。",
                                   "Not installed. They are set up the first time you transcribe.");
        state->setText(say("採譜ツール　", "Transcription tools: ") +
                       (news.isEmpty() || listener.busy() ? now : now + "\n" + news));
        renew->setVisible(ready);
        remove->setVisible(listener.installed());
        for (auto button : {renew, remove})
            button->setEnabled(!listener.busy());
        dialog->adjustSize();
        if (!news.isEmpty()) {
            announce(state);
        }
    };
    connect(renew, &QPushButton::clicked, &listener, &Listener::update);
    connect(remove, &QPushButton::clicked, dialog, [this, dialog] {
        QMessageBox box(QMessageBox::NoIcon, say("採譜ツールの削除", "Remove the transcription tools"),
                        say("採譜ツールを削除しますか？\n約1.6 GBが空きます。採譜したMIDIは残ります。\n"
                            "次に採譜するときは、もう一度ダウンロードします。",
                            "Remove the transcription tools?\nThis frees about 1.6 GB. Your transcribed MIDI files "
                            "stay.\nThe next time you transcribe, the tools are downloaded again."),
                        QMessageBox::NoButton, dialog);
        box.addButton(say("キャンセル", "Cancel"), QMessageBox::RejectRole);
        auto yes = box.addButton(say("削除", "Remove"), QMessageBox::DestructiveRole);
        box.exec();
        if (box.clickedButton() == yes)
            listener.remove();
    });
    connect(&listener, &Listener::changed, dialog, [refresh] { refresh(); });
    connect(&listener, &Listener::maintained, dialog, refresh);
    connect(&listener, &Listener::failed, dialog, refresh);
    refresh();
}

// The window is built anew in the other language, and that would end a transcription.
void Window::addLanguage(QDialog *dialog, QBoxLayout *layout) {
    auto row = new QHBoxLayout;
    auto box = new Choice;
    box->setObjectName("language");
    box->addItem(say("自動 (Windowsの表示言語)", "Automatic (Windows language)"), "");
    box->addItem("日本語", "ja");
    box->addItem("English", "en");
    box->setCurrentIndex(qMax(0, box->findData(QSettings().value("language").toString())));
    auto label = new QLabel("言語 / Language");
    label->setObjectName("field");
    label->setBuddy(box);
    row->addWidget(label);
    row->addWidget(box);
    row->addStretch();
    layout->addLayout(row);
    connect(box, &QComboBox::currentIndexChanged, dialog, [this, box] {
        QSettings().setValue("language", box->currentData());
        const bool before = nuance::english;
        chooseLanguage();
        if (nuance::english != before)
            QTimer::singleShot(0, this, [this] { rebuild(); });
    });
    const auto refresh = [this, box] {
        box->setEnabled(!listener.busy() && stage != Stage::Saving); // the end of both is told in this window
        box->setToolTip(listener.busy() ? say("採譜ツールの作業が終わると切り替えられます。",
                                              "Available when the transcription tools have finished.")
                                        : "");
    };
    connect(&listener, &Listener::changed, dialog, refresh);
    connect(&writing, &QFutureWatcherBase::finished, dialog, refresh);
    refresh();
}

void Window::showAbout() {
    auto dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(say("NuanceChanについて", "About NuanceChan"));
    auto layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(24, 22, 24, 18);
    layout->setSpacing(12);
    layout->setSizeConstraint(QLayout::SetFixedSize);
    layout->addStrut(450);

    auto heading = new QHBoxLayout;
    auto logo = new QLabel;
    logo->setPixmap(windowIcon().pixmap(QSize(56, 56), devicePixelRatioF()));
    heading->addWidget(logo);
    auto title = new QVBoxLayout;
    title->setSpacing(2);
    auto name = new QLabel("NuanceChan");
    name->setObjectName("appTitle");
    title->addWidget(name);
    auto version = new QLabel(say("バージョン ", "Version ") + QApplication::applicationVersion() +
                              say("　作者 Maahes", " by Maahes"));
    version->setObjectName("detail");
    version->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    title->addWidget(version);
    heading->addLayout(title, 1);
    layout->addLayout(heading);
    layout->addSpacing(4);

    auto row = new QHBoxLayout;
    auto state = new QLabel;
    state->setWordWrap(true);
    state->setMinimumHeight(46);
    state->setObjectName("updateState");
    state->setTextFormat(Qt::PlainText);
    row->addWidget(state, 1);
    auto check = new Button(say("更新を確認", "Check for updates"));
    check->setObjectName("checkUpdates");
    check->setAutoDefault(false);
    connect(check, &QPushButton::clicked, &updates, &Updates::check);
    row->addWidget(check);
    auto download = new Button(say("配布ページを開く", "Open the download page"));
    download->setObjectName("primary");
    download->setAutoDefault(false);
    row->addWidget(download);
    layout->addLayout(row);

    auto automatic = new Check(say("起動時に更新を確認する", "Check for updates at startup"),
                               QSettings().value("checkUpdates", true).toBool());
    automatic->setObjectName("automaticUpdates");
    connect(automatic, &QCheckBox::toggled, dialog, [](bool on) { QSettings().setValue("checkUpdates", on); });
    layout->addWidget(automatic, 0, Qt::AlignLeft);
    auto note = new QLabel(
        say("GitHubには楽譜やMIDI、設定を送りません。\n更新するときは配布ページからインストーラーを入手してください。",
            "Your scores, MIDI files and settings are not sent to GitHub.\n"
            "To update, get the installer from the download page."));
    note->setObjectName("detail");
    note->setWordWrap(true);
    layout->addWidget(note);

    layout->addSpacing(4);
    addLanguage(dialog, layout);
    layout->addSpacing(4);
    addTools(dialog, layout);
    layout->addSpacing(4);

    auto links = new QHBoxLayout;
    const auto open = [state](const QUrl &url) {
        if (!QDesktopServices::openUrl(url)) {
            state->setText(say("ブラウザーを開けませんでした。既定のブラウザーの設定を確認してください。",
                               "The browser could not be opened. Check which browser is your default."));
            announce(state);
        }
    };
    connect(download, &QPushButton::clicked, dialog, [this, open] { open(updates.latest().page); });
    const auto link = [&](const QString &text, const QString &suffix) {
        const QUrl url(projectPage + suffix);
        auto button = new Button(text);
        button->setAutoDefault(false);
        button->setToolTip(url.toString());
        connect(button, &QPushButton::clicked, dialog, [open, url] { open(url); });
        links->addWidget(button);
    };
    link("GitHub", "");
    link(say("更新履歴", "Releases"), "/releases");
    link(say("不具合の報告", "Report a problem"), "/issues");
    links->addStretch();
    layout->addLayout(links);
    layout->addSpacing(4);
    auto license = new QLabel(say("GNU GPL バージョン3のもとで配布しています。保証はありません。"
                                  "Qt(LGPL バージョン3)を使っています。ライセンスの全文はインストール先の"
                                  "licensesフォルダーにあります。",
                                  "Released under the GNU GPL version 3, without any warranty. Uses Qt (LGPL "
                                  "version 3). The full licenses are in the folder \"licenses\" of the installation."));
    license->setObjectName("detail");
    license->setWordWrap(true);
    layout->addWidget(license);
    auto close = new Button(say("閉じる", "Close"));
    close->setDefault(true);
    connect(close, &QPushButton::clicked, dialog, &QDialog::accept);
    layout->addWidget(close, 0, Qt::AlignRight);

    const auto refresh = [this, dialog, state, check, download] {
        const bool newer = updates.state() == Updates::State::Available;
        state->setText(updateText(updates));
        check->setEnabled(updates.state() != Updates::State::Checking);
        check->setVisible(!newer);
        download->setVisible(newer);
        if (newer)
            download->setToolTip(updates.latest().page.toString());
        dialog->adjustSize();
        if (dialog->isVisible()) {
            announce(state);
        }
    };
    connect(&updates, &Updates::changed, dialog, refresh);
    refresh();
    Entrance::prepare(dialog);
    dialog->open();
}
