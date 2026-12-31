// Both .mscz and .msczchan are archives containing the score and its settings.
#pragma once
#include "core/nuance.h"
#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <memory>

struct ScoreFile {
    QString path;
    QDateTime changed;  // when it was stored last
    QByteArray archive; // unchanged until saving, empty for a .mscx
    QString inner;      // name of the score inside of it
    bool swing = false; // MuseScore moves the notes by itself
    std::unique_ptr<const nuance::Score> score;
};

struct PerformanceFile {
    QString path;
    QDateTime changed;
    nuance::Performance performance;
};

// These throw nuance::Problem with a text for the user.
std::shared_ptr<const ScoreFile> openScore(const QString &path);
std::shared_ptr<const PerformanceFile> openPerformance(const QString &path);

// Stores a copy of the file in which only the score itself is replaced.
void saveScore(const ScoreFile &file, const std::string &mscx, const QString &path);

// "Song.mscz" becomes "Song (演奏).mscz", or "Song (演奏 2).mscz" if that exists.
// In English it is "Song (performance).mscz".
QString freeName(const QString &scorePath);

bool isScore(const QString &path);
bool isMuseChan(const QString &path);
bool isPerformance(const QString &path);
