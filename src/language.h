// Which of the two languages the window speaks.
#pragma once
#include "core/words.h"
#include <QTranslator>

using nuance::say;

// What the user has chosen ("ja" or "en"), or else the language of Windows.
void chooseLanguage();

// "1 note", but "2 notes". Japanese does not need this.
QString counted(qsizetype number, const QString &one);

// Qt only has these few words of its own in the windows of this program.
class QtWords : public QTranslator {
  public:
    bool isEmpty() const override { return false; }
    QString translate(const char *context, const char *source, const char *comment, int number) const override;
};
