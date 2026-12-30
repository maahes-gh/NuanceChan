#include "window.h"
#include <QApplication>
#include <QBoxLayout>
#include <QDesktopServices>
#include <QDialog>
#include <QMessageBox>
#include <QSettings>

namespace {
QString updateText(const Updates &updates) {
    switch (updates.state()) {
    case Updates::State::Unchecked:
        return "まだ更新を確認していません。";
    case Updates::State::Checking:
        return "更新を確認しています…";
    case Updates::State::Current:
        return "最新のバージョンです。";
    case Updates::State::Available:
        return QString("バージョン%1が公開されています。").arg(updates.latest().version.toString());
    case Updates::State::NotPublished:
        return "公開版が見つかりません。「更新履歴」からGitHubで確認できます。";
    case Updates::State::Failed:
        return "更新を確認できませんでした。時間をおいてもう一度お試しください。";
    }
    return {};
}
} // namespace

// What turns a video into a performance is kept up to date here, without an installer.
void Window::addTools(QDialog *dialog, QBoxLayout *layout) {
    auto state = new QLabel;
    state->setObjectName("toolState");
    state->setTextFormat(Qt::PlainText);
    state->setWordWrap(true);
    layout->addWidget(state);
    auto row = new QHBoxLayout;
    auto renew = new QPushButton("yt-dlpを更新");
    renew->setObjectName("renewTools");
    renew->setToolTip("動画をダウンロードできなくなったときに試してください。");
    auto remove = new QPushButton("ツールを削除…");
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
                             ? "準備が途中です。次に動画のリンクを使うときに続けます。"
                             : "まだ入っていません。動画のリンクを初めて使うときに準備します。";
        state->setText("採譜ツール　" + (news.isEmpty() || listener.busy() ? now : now + "\n" + news));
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
        QMessageBox box(QMessageBox::NoIcon, "採譜ツールの削除",
                        "採譜ツールを削除しますか？\n約1.7 GBが空きます。採譜したMIDIは残ります。\n"
                        "次に動画のリンクを使うときは、もう一度ダウンロードします。",
                        QMessageBox::NoButton, dialog);
        box.addButton("キャンセル", QMessageBox::RejectRole);
        auto yes = box.addButton("削除", QMessageBox::DestructiveRole);
        box.exec();
        if (box.clickedButton() == yes)
            listener.remove();
    });
    connect(&listener, &Listener::changed, dialog, [refresh] { refresh(); });
    connect(&listener, &Listener::maintained, dialog, refresh);
    connect(&listener, &Listener::failed, dialog, refresh);
    refresh();
}

void Window::showAbout() {
    auto dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("NuanceChanについて");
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
    auto version = new QLabel("バージョン " + QApplication::applicationVersion() + "　作者 Maahes");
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
    auto check = new QPushButton("更新を確認");
    check->setObjectName("checkUpdates");
    check->setAutoDefault(false);
    connect(check, &QPushButton::clicked, &updates, &Updates::check);
    row->addWidget(check);
    auto download = new QPushButton("配布ページを開く");
    download->setObjectName("primary");
    download->setAutoDefault(false);
    row->addWidget(download);
    layout->addLayout(row);

    auto automatic = new Check("起動時に更新を確認する", QSettings().value("checkUpdates", true).toBool());
    automatic->setObjectName("automaticUpdates");
    connect(automatic, &QCheckBox::toggled, dialog, [](bool on) { QSettings().setValue("checkUpdates", on); });
    layout->addWidget(automatic, 0, Qt::AlignLeft);
    auto note = new QLabel("GitHubには楽譜やMIDI、設定を送りません。\n更新するときは配布ページからインストーラーを入手してください。");
    note->setObjectName("detail");
    note->setWordWrap(true);
    layout->addWidget(note);

    layout->addSpacing(4);
    addTools(dialog, layout);
    layout->addSpacing(4);

    auto links = new QHBoxLayout;
    const auto open = [state](const QUrl &url) {
        if (!QDesktopServices::openUrl(url)) {
            state->setText("ブラウザーを開けませんでした。既定のブラウザーの設定を確認してください。");
            announce(state);
        }
    };
    connect(download, &QPushButton::clicked, dialog, [this, open] { open(updates.latest().page); });
    const auto link = [&](const QString &text, const QString &suffix) {
        const QUrl url(projectPage + suffix);
        auto button = new QPushButton(text);
        button->setAutoDefault(false);
        button->setToolTip(url.toString());
        connect(button, &QPushButton::clicked, dialog, [open, url] { open(url); });
        links->addWidget(button);
    };
    link("GitHub", "");
    link("更新履歴", "/releases");
    link("不具合の報告", "/issues");
    links->addStretch();
    layout->addLayout(links);
    layout->addSpacing(4);
    auto license = new QLabel("GNU GPL バージョン3のもとで配布しています。保証はありません。"
                              "Qt(LGPL バージョン3)を使っています。ライセンスの全文はインストール先の"
                              "licensesフォルダーにあります。");
    license->setObjectName("detail");
    license->setWordWrap(true);
    layout->addWidget(license);
    auto close = new QPushButton("閉じる");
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
    dialog->open();
}
