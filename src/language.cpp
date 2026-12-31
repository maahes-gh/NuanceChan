#include "language.h"
#include <QHash>
#include <QLocale>
#include <QSettings>

void chooseLanguage() {
    const auto chosen = QSettings().value("language").toString();
    // The language of the menus of Windows. The name of the locale would only tell the region.
    const auto code = chosen.isEmpty() ? QLocale::system().uiLanguages().value(0) : chosen;
    nuance::english = !code.startsWith("ja");
}

QString counted(qsizetype number, const QString &one) {
    return QString::number(number) + " " + one + (number == 1 ? "" : "s");
}

QString QtWords::translate(const char *, const char *source, const char *, int) const {
    static const QHash<QString, QString> words{
        {"&Undo", "元に戻す(&U)"},    {"&Redo", "やり直す(&R)"},         {"Cu&t", "切り取り(&T)"},
        {"&Copy", "コピー(&C)"},      {"&Paste", "貼り付け(&P)"},        {"Delete", "削除"},
        {"Select All", "すべて選択"}, {"&Select All", "すべて選択(&S)"}, {"Copy &Link Location", "リンクのアドレスをコピー(&L)"}};
    return nuance::english ? QString() : words.value(QString::fromUtf8(source));
}
