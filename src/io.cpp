#include "io.h"
#include "language.h"
#include <QBuffer>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryFile>
#include <private/qzipreader_p.h>
#include <private/qzipwriter_p.h>

using nuance::Problem;

namespace {
QByteArray readAll(const QString &path) {
    QFile file(path);
    if (!file.open(QFile::ReadOnly))
        throw Problem(say("ファイルを開けません。移動や削除をしていないか確かめてください。",
                          "The file cannot be opened. Check that it has not been moved or deleted."));
    return file.readAll();
}

// Every file of the archive, with its name as it is meant.
template <class Use> void eachFile(const QByteArray &archive, Use use) {
    QBuffer buffer;
    buffer.setData(archive);
    buffer.open(QBuffer::ReadOnly);
    QZipReader zip(&buffer);
    const auto files = zip.fileInfoList();
    if (files.isEmpty() || zip.status() != QZipReader::NoError)
        throw Problem(say("楽譜のファイルが壊れています。楽譜を作ったアプリで開けるか確かめてください。",
                          "The score file is damaged. Check that it opens in the app that made it."));
    for (const auto &info : files) {
        if (!info.isFile)
            continue;
        auto data = zip.fileData(info.filePath);
        // Qt looks names up in the local code page even when they are UTF-8.
        if (data.size() != info.size)
            data = zip.fileData(QString::fromLocal8Bit(info.filePath.toUtf8()));
        if (data.size() != info.size)
            throw Problem(say("楽譜の中身を読み取れません。楽譜を作ったアプリで保存し直してください。",
                              "The contents of the score cannot be read. Save it again in the app that made it."));
        use(info.filePath, data);
    }
}

// The style can ask for swing, just like a text in the score.
bool styleSwings(const QByteArray &style) {
    static const QRegularExpression unit("<swingUnit>\\s*\\S+\\s*</swingUnit>");
    return unit.match(QString::fromUtf8(style)).hasMatch();
}
} // namespace

bool isMuseChan(const QString &path) {
    return path.endsWith(".msczchan", Qt::CaseInsensitive);
}

bool isScore(const QString &path) {
    const auto type = QFileInfo(path).suffix().toLower();
    return type == "mscz" || type == "mscx" || isMuseChan(path);
}

bool isPerformance(const QString &path) {
    const auto type = QFileInfo(path).suffix().toLower();
    return type == "mid" || type == "midi";
}

std::shared_ptr<const ScoreFile> openScore(const QString &path) {
    auto file = std::make_shared<ScoreFile>();
    file->path = path;
    file->changed = QFileInfo(path).lastModified();
    auto text = readAll(path);
    if (text.startsWith("PK") || isMuseChan(path)) {
        file->archive = std::exchange(text, {});
        eachFile(file->archive, [&](const QString &name, const QByteArray &data) {
            // The parts are in folders of their own. Only the full score is wanted.
            if (file->inner.isEmpty() && !name.contains('/') && name.endsWith(".mscx", Qt::CaseInsensitive)) {
                file->inner = name;
                text = data;
            } else if (name == "score_style.mss") {
                file->swing = styleSwings(data);
            }
        });
        if (file->inner.isEmpty())
            throw Problem(say("このファイルには楽譜が入っていません。", "There is no score in this file."));
    } else if (QFile style(QFileInfo(path).path() + "/score_style.mss"); style.open(QFile::ReadOnly)) {
        file->swing = styleSwings(style.readAll());
    }
    file->score = std::make_unique<nuance::Score>(text.toStdString());
    file->swing |= file->score->swing;
    return file;
}

std::shared_ptr<const PerformanceFile> openPerformance(const QString &path) {
    auto file = std::make_shared<PerformanceFile>();
    file->path = path;
    file->changed = QFileInfo(path).lastModified();
    const auto data = readAll(path);
    file->performance = nuance::readMidi(
        {reinterpret_cast<const std::uint8_t *>(data.constData()), static_cast<std::size_t>(data.size())});
    return file;
}

void saveScore(const ScoreFile &file, const std::string &mscx, const QString &path) {
    const auto score = QByteArray::fromStdString(mscx);
    QByteArray result;
    if (file.archive.isEmpty()) {
        result = score;
    } else {
        QBuffer buffer(&result);
        buffer.open(QBuffer::WriteOnly);
        QZipWriter zip(&buffer);
        eachFile(file.archive, [&](const QString &name, const QByteArray &data) {
            zip.addFile(name, name == file.inner ? score : data);
        });
        zip.close();
        if (zip.status() != QZipWriter::NoError)
            throw Problem(say("楽譜をまとめられませんでした。", "The score file could not be put together."));
    }
    // Rename in the same directory. Never replace a file that appeared after freeName().
    QTemporaryFile out(QFileInfo(path).absolutePath() + "/.nuance-XXXXXX");
    if (!out.open() || out.write(result) != result.size() || !out.flush() || !out.rename(path))
        throw Problem(
            say("楽譜を保存できませんでした。フォルダーに書き込めるか、空き容量があるかを確かめてください。",
                "The score could not be saved. Check that the folder allows writing and the disk has space."));
    out.setAutoRemove(false);
}

QString freeName(const QString &scorePath) {
    const QFileInfo info(scorePath);
    // A score that was written before does not get its mark twice, in either language.
    static const QRegularExpression mark(" \\((演奏|performance)( \\d+)?\\)$");
    const auto name = info.completeBaseName().remove(mark);
    for (int n = 1;; ++n) {
        const auto path = QString("%1/%2 (%3%4).%5")
                              .arg(info.path(), name, say("演奏", "performance"),
                                   n == 1 ? "" : QString(" %1").arg(n), info.suffix());
        if (!QFileInfo::exists(path))
            return path;
    }
}
