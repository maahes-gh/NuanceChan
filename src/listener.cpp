#include "listener.h"
#include "language.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QUrlQuery>
#include <QtConcurrentRun>
#include <private/qzipreader_p.h>
#include <array>
#include <windows.h>

namespace {
constexpr int allMegabytes = 800; // of all the downloads together
constexpr qint64 neededSpace = 2'500'000'000;
const QString pythonVersion = "3.12.14";

// Fixed versions, so that nothing but these very files can be installed.
#define DUET "https://huggingface.co/Wayne42/DuET/resolve/27e1ed4d66c5e36fdc656517317ffeb65e6fc58e/"

// Reasons that several steps can have to give up.
QString mute() {
    return say("音声が入っていないか、読み取れない形式です。", "There is no sound in it, or it cannot be read.");
}
QString readOnly() {
    return say("採譜ツールのフォルダーに書き込めません。空き容量を確かめてください。",
               "The folder of the transcription tools cannot be written to. Check the free space.");
}
QString unsaved() {
    return say("採譜ツールを保存できませんでした。空き容量を確かめてください。",
               "The transcription tools could not be saved. Check the free space.");
}
QString offline() {
    return say("採譜ツールをダウンロードできませんでした。インターネットの接続を確かめて、やり直してください。",
               "The transcription tools could not be downloaded. Check the internet connection and try again.");
}

QByteArray resource(const QString &name) {
    QFile file(":/src/listen/" + name);
    if (!file.open(QFile::ReadOnly))
        return {};
    return file.readAll().replace("\r\n", "\n"); // Git may have changed the ends of the lines
}

QString performances() {
    return QSettings()
        .value("performances",
               QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/NuanceChan")
        .toString();
}

// "yt_dlp" gives "2026.12.12" from the folder that every installed package has.
QString versionOf(const QString &environment, const QString &package) {
    const auto found = QDir(environment + "/Lib/site-packages").entryList({package + "-*.dist-info"}, QDir::Dirs);
    return found.isEmpty() ? QString() : found.first().section('-', 1).chopped(qstrlen(".dist-info"));
}

QString asFileName(QString title) {
    static const QRegularExpression forbidden(R"([\\/:*?"<>|\x00-\x1f\x7f])"), gaps(R"(\s+)");
    title.replace(forbidden, " ").replace(gaps, " ");
    title = title.trimmed().left(80);
    if (!title.isEmpty() && title.back().isHighSurrogate())
        title.chop(1);
    return title.trimmed();
}

// Any other page. Its address without what only tells who has shared it.
std::optional<Source> readPage(const QString &text) {
    static const QRegularExpression full(R"(https?://[^\s<>"「」『』【】、。]+)", QRegularExpression::CaseInsensitiveOption),
        bare(R"(^\s*((?:[a-z\d-]+\.)+[a-z]{2,}/\S+)\s*$)", QRegularExpression::CaseInsensitiveOption),
        end(R"([.,;:!?'\])]+$)"),
        sharing("^(utm_.*|fbclid|gclid|igsh|igshid|si|ref_src|ref_url|spm_id_from|vd_source|share_.*)$"),
        mobile(R"(^(www|m|mobile|sp)\.)"), gaps(R"([^\w.-]+)", QRegularExpression::UseUnicodePropertiesOption);
    QString address;
    if (const auto match = full.match(text); match.hasMatch())
        address = match.captured();
    else if (const auto short_ = bare.match(text); short_.hasMatch())
        address = "https://" + short_.captured(1);
    if (!address.contains('('))
        address.remove(end);
    QUrl page(address);
    const auto host = page.host();
    // Not the devices at home, and not the front page of a site.
    if (!page.isValid() || !host.contains('.') || !QHostAddress(host).isNull() ||
        (page.path().size() < 2 && !page.hasQuery()))
        return {};
    page.setUserInfo({});
    if (page.fragment().contains("smuggle")) // yt-dlp would take orders from it
        page.setFragment({});
    auto site = QString(host).remove(mobile);
    if (site == "twitter.com")
        site = "x.com";
    QUrlQuery query(page);
    for (const auto &[key, value] : query.queryItems())
        if (site == "x.com" || sharing.match(key).hasMatch())
            query.removeAllQueryItems(key);
    page.setQuery(query.isEmpty() ? QString() : query.toString(QUrl::FullyEncoded));

    auto id = (site + page.path() + "?" + query.toString(QUrl::FullyDecoded)).replace(gaps, "_");
    while (id.endsWith('_'))
        id.chop(1);
    if (id.size() > 60) // the name of a file has to stay short
        id = id.left(48) + "-" +
             QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex().left(10);
    return Source{id, page};
}
} // namespace

// The files are remembered by their source, since their names follow the scores. The
// registry does not tell "a" from "A", but the names of videos do.
static QString memoryOf(const Source &source) { return "heard/" + QString::fromLatin1(source.id.toUtf8().toHex()); }

std::optional<Source> readLink(const QString &text) {
    static const QRegularExpression youTube(
        R"((?<![\w-])(?:youtube(?:-nocookie)?\.com/(?:watch\?(?:[^\s#]*&)?v=|shorts/|live/|embed/)|youtu\.be/)([\w-]{11})(?![\w-]))",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression niconico(
        R"((?<![\w-])(?:nicovideo\.jp/(?:watch|shorts)/|nico\.ms/)((?:sm|so|nm|ss)?\d+)(?!\w))",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression lists(R"(^(?:.*\.)?(?:youtube(?:-nocookie)?\.com|youtu\.be|nicovideo\.jp|nico\.ms)$)");
    // These have many ways to write the same video, so the address is written anew.
    if (const auto match = youTube.match(text); match.hasMatch())
        return Source{match.captured(1), QUrl("https://www.youtube.com/watch?v=" + match.captured(1))};
    if (const auto match = niconico.match(text); match.hasMatch()) {
        const auto id = match.captured(1).toLower();
        return Source{id, QUrl("https://www.nicovideo.jp/watch/" + id)};
    }
    const auto other = readPage(text);
    return other && lists.match(other->place.host()).hasMatch() ? std::nullopt : other;
}

bool isSound(const QString &path) {
    static const QSet<QString> types{"mp3", "wav", "m4a",  "aac", "flac", "ogg", "opus", "wma",
                                     "aif", "aiff", "caf", "mka", "mp4",  "webm", "mkv", "mov",
                                     "m4v", "avi", "wmv",  "flv", "3gp",  "ts",  "mpg",  "mpeg"};
    return types.contains(QFileInfo(path).suffix().toLower());
}

// A file keeps its name, size and time when it is moved, and gets others with new contents.
Source readSound(const QString &path) {
    const QFileInfo file(path);
    const auto marks = file.fileName() + QString("|%1|%2").arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch());
    return {QString::fromLatin1(QCryptographicHash::hash(marks.toUtf8(), QCryptographicHash::Sha256).toHex().left(10)),
            QUrl::fromLocalFile(file.absoluteFilePath())};
}

QString heardBefore(const Source &source) {
    if (const auto known = QSettings().value(memoryOf(source)).toString(); QFileInfo(known).isFile())
        return known;
    for (const auto &file : QDir(performances()).entryInfoList({"*.mid"}, QDir::Files, QDir::Time))
        if (file.fileName().contains("[" + source.id + "]")) {
            QSettings().setValue(memoryOf(source), file.absoluteFilePath()); // its name may change
            return file.absoluteFilePath();
        }
    return {};
}

QString putBeside(const QString &midi, const QString &score) {
    static const QRegularExpression waiting(R"(\[[^\]]+\]( \(\d+\))?$)"); // the name that keep() gives
    const QFileInfo file(midi);
    if (file.dir() != QDir(performances()) || !file.completeBaseName().contains(waiting))
        return midi; // it has found its place before
    const QFileInfo song(score);
    const auto base = song.absolutePath() + "/" + song.completeBaseName();
    QString path;
    for (int n = 1; path.isEmpty() || QFileInfo::exists(path + ".mid") || QFileInfo::exists(path + ".midi"); ++n)
        path = base + (n == 1 ? "" : QString(" (%1)").arg(n));
    path += ".mid";
    if (!QFile::rename(midi, path))
        return midi;
    QSettings stored;
    stored.beginGroup("heard");
    for (const auto &key : stored.childKeys())
        if (stored.value(key) == midi)
            stored.setValue(key, path);
    return path;
}

Listener::Listener(QNetworkAccessManager *manager)
    : folder(QSettings()
                 .value("tools", QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/tools")
                 .toString()),
      network(manager), job(CreateJobObjectW(nullptr, nullptr)) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
    connect(&cleaning, &QFutureWatcherBase::finished, this, [this] {
        const bool clean = cleaning.result();
        rest();
        emit maintained(clean ? say("採譜ツールを削除しました。", "The transcription tools were removed.")
                              : say("一部のファイルを削除できませんでした。時間をおいてもう一度お試しください。",
                                    "Some files could not be removed. Try again later."));
    });
}

Listener::~Listener() {
    blockSignals(true);
    cancel();
    cleaning.waitForFinished();
    CloseHandle(job);
}

// ---- the tools ---------------------------------------------------------------

QByteArray toolsNeeded() {
    return QCryptographicHash::hash(resource("requirements.txt") + pythonVersion.toUtf8() + DUET,
                                    QCryptographicHash::Sha256)
        .toHex();
}

bool Listener::ready() const {
    QFile stamp(place("ready"));
    return stamp.open(QFile::ReadOnly) && stamp.readAll() == toolsNeeded();
}

void dropBallast(const QString &folder) {
    QDir(folder + "/cache").removeRecursively(); // the packages are in their places
    const auto torch = folder + "/listen/Lib/site-packages/torch";
    QDir(torch + "/include").removeRecursively();
    QDir libraries(torch + "/lib");
    for (const auto &name : libraries.entryList({"*.lib"}, QDir::Files))
        libraries.remove(name);
}

bool Listener::installed() const { return QFileInfo::exists(place("uv.exe")); }

QString Listener::versions() const {
    QStringList all;
    for (const auto &[title, environment, package] :
         {std::tuple{"yt-dlp", "fetch", "yt_dlp"}, {"Transkun", "listen", "transkun"}, {"DuET", "listen", "duet_score"}})
        if (const auto version = versionOf(place(environment), package); !version.isEmpty())
            all << QString("%1 %2").arg(title, version);
    return all.join(say("、", ", "));
}

bool Listener::begin(Step step) {
    if (busy())
        return false;
    lastWords.clear();
    lock = std::make_unique<QLockFile>(place("lock"));
    lock->setStaleLockTime(0); // a video can take long, only a dead program gives the lock away
    if (!QDir().mkpath(folder) || !lock->tryLock()) {
        const bool taken = lock->error() == QLockFile::LockFailedError;
        lock.reset();
        emit failed(taken ? say("別のNuanceChanが採譜ツールを使っています。終わってからやり直してください。",
                                "Another NuanceChan is using the transcription tools. Try again when it is done.")
                          : readOnly());
        return false;
    }
    show(step, 0);
    return true;
}

void Listener::prepare(Then then) {
    static const Item model[] = {
        {"model/config.json", DUET "config.json",
         "0ac449b9d9f7be4c689e9d4f85282aa97d3a0e2f31cd87de66cadf533acc5abc", 865},
        {"model/LICENSE-MODEL", DUET "LICENSE-MODEL",
         "41003d4a74749c0220e33dd415042164b5a1093ed401f36277234f772d22d3d0", 19347},
        {"model/model.safetensors", DUET "model.safetensors",
         "89e07104358ca55ed3c8048c3d83b224c28e4ee0aa59e76a0ab0a9189ad114e0", 428426204}};
    static const Item helper{
        "uv.zip", "https://github.com/astral-sh/uv/releases/download/0.14.0/uv-x86_64-pc-windows-msvc.zip",
        "4599e5fcab7f4eb1c1524c2ead0a95f825971b5d32015cdc22477193b4b7e27f", 15809813};

    megabytes = 0;
    show(Step::Prepare, 0);
    if (tidying.isRunning()) { // of a preparation that was cancelled at its end
        QtConcurrent::run([last = tidying]() mutable { last.waitForFinished(); })
            .then(this, [this, then, mine = round] {
                if (mine == round)
                    prepare(then);
            });
        return;
    }
    if (QStorageInfo(folder).bytesAvailable() < neededSpace)
        return fail(say("採譜ツールを入れる空き容量が足りません。2.5 GB以上空けてからやり直してください。",
                        "There is not enough space for the transcription tools. Free at least 2.5 GB and try again."));
    QFile::remove(place("ready"));
    QFile list(place("requirements.txt"));
    if (!list.open(QFile::WriteOnly) || list.write(resource("requirements.txt")) < 0)
        return fail(readOnly());
    list.close();

    // Read from the end: each step starts the next one.
    const Then finish = [this, then] {
        tidying = QtConcurrent::run(dropBallast, folder);
        tidying.then(this, [this, then, mine = round] {
            if (mine != round)
                return; // was cancelled in the meantime
            QSaveFile stamp(place("ready"));
            if (!stamp.open(QFile::WriteOnly) || stamp.write(toolsNeeded()) < 0 || !stamp.commit())
                return fail(readOnly());
            then();
        });
    };
    const Then models = [this, finish] {
        download(model[0], [this, finish] { download(model[1], [this, finish] { download(model[2], finish); }); });
    };
    const Then environments = [this, models] {
        uv({"venv", "--clear", "--managed-python", "--python", pythonVersion, place("listen")}, 21, [this, models] {
            uv({"pip", "sync", "--require-hashes", "--compile-bytecode", "--python", place("listen"),
                place("requirements.txt")},
               285, [this, models] { renew(models); });
        });
    };
    if (installed())
        environments();
    else
        download(helper, [this, environments] { unpack(environments); });
}

void Listener::unpack(Then then) {
    QByteArray program;
    {
        QZipReader zip(place("uv.zip"));
        for (const auto &info : zip.fileInfoList())
            if (info.filePath.section('/', -1) == "uv.exe")
                program = zip.fileData(info.filePath);
    }
    QFile::remove(place("uv.zip"));
    QSaveFile file(place("uv.exe"));
    if (program.isEmpty() || !file.open(QFile::WriteOnly) || file.write(program) != program.size() || !file.commit())
        return fail(readOnly());
    then();
}

// The sites change often, so yt-dlp is always the newest. It has an environment of its
// own, and what it brings along cannot disturb the other tools.
void Listener::renew(Then then) {
    const Then install = [this, then] {
        uv({"pip", "install", "--upgrade", "--no-cache", "--compile-bytecode", "--python", place("fetch"),
            "yt-dlp[default,curl-cffi]", "deno"},
           48, then);
    };
    if (QFileInfo::exists(python("fetch")))
        install();
    else
        uv({"venv", "--clear", "--managed-python", "--python", pythonVersion, place("fetch")}, 0, install);
}

void Listener::update() {
    if (busy())
        return;
    source.reset();
    if (!begin(Step::Update))
        return;
    const auto before = versionOf(place("fetch"), "yt_dlp");
    renew([this, before] {
        rest();
        const auto after = versionOf(place("fetch"), "yt_dlp");
        emit maintained(before == after
                            ? QString(say("yt-dlp %1は最新です。", "yt-dlp %1 is up to date.")).arg(after)
                            : QString(say("yt-dlpを%1に更新しました。", "yt-dlp was updated to %1.")).arg(after));
    });
}

void Listener::remove() {
    if (busy())
        return;
    source.reset();
    if (!begin(Step::Remove))
        return;
    cleaning.setFuture(QtConcurrent::run([folder = folder, last = tidying]() mutable {
        last.waitForFinished();
        // Only what this program has put there.
        bool clean = true;
        for (const auto file : {"ready", "requirements.txt", "uv.zip.part", "uv.zip", "uv.exe"})
            clean &= !QFileInfo::exists(folder + "/" + file) || QFile::remove(folder + "/" + file);
        for (const auto part : {"listen", "fetch", "python", "model", "cache"})
            clean &= QDir(folder + "/" + part).removeRecursively();
        return clean;
    }));
}

// ---- a recording --------------------------------------------------------------

void Listener::listen(const Source &wanted) {
    if (busy())
        return;
    source = wanted;
    name = source->isFile() ? QFileInfo(source->place.toLocalFile()).completeBaseName() : QString();
    renewed = false;
    const Then start = [this] {
        if (!settle())
            return;
        if (source->isFile())
            hear(source->place.toLocalFile()); // only read, never moved or changed
        else
            fetch();
    };
    if (!begin(source->isFile() ? Step::Hear : Step::Fetch))
        return;
    if (ready())
        start();
    else
        prepare(start);
}

// Makes an empty folder for the work.
bool Listener::settle() {
    // No other window is at work here, so these are the remains of a crash.
    for (const auto &old : QDir(folder).entryList({"work-*"}, QDir::Dirs))
        QDir(place(old)).removeRecursively();
    work = std::make_unique<QTemporaryDir>(place("work-XXXXXX"));
    if (work->isValid() && !converter().isEmpty())
        return true;
    fail(say("採譜ツールが壊れています。右上の「このアプリについて」から削除して、やり直してください。",
             "The transcription tools are damaged. Remove them in \"About this app\" at the top right and try again."));
    return false;
}

// ffmpeg, which came along with the other tools
QString Listener::converter() const {
    const QDir all(place("listen/Lib/site-packages/imageio_ffmpeg/binaries"));
    const auto names = all.entryList({"ffmpeg*.exe"}, QDir::Files);
    return names.isEmpty() ? QString() : all.filePath(names.first());
}

void Listener::fetch() {
    show(Step::Fetch, 0);
    run(python("fetch"),
        {"-I", "-X", "utf8", "-m", "yt_dlp", "--ignore-config", "--no-plugin-dirs", "--no-cache-dir", "--no-playlist",
         "--js-runtimes", "deno:" + place("fetch/Scripts/deno.exe"), "--ffmpeg-location",
         converter(), "--format", "bestaudio/best[acodec!=?none][height<=?720]/best[acodec!=?none]",
         // A post can have pictures and several videos: the first one with sound is taken.
         "--ignore-errors", "--playlist-items", "1:10", "--max-downloads", "1", "--match-filters",
         "!is_live & duration<=?3600", "--no-simulate", "--newline", "--progress", "--print", "before_dl:@%(title)j",
         "--progress-template",
         "download:@%(progress.downloaded_bytes)s/%(progress.total_bytes,progress.total_bytes_estimate)s", "--output",
         work->filePath("sound-%(autonumber)s.%(ext)s"), "--", source->place.toString(QUrl::FullyEncoded)},
        [this](const QString &line) {
            if (line.startsWith("@\"")) {
                name = QJsonDocument::fromJson("[" + line.mid(1).toUtf8() + "]").array().first().toString();
                show(now, done);
            } else if (line.startsWith('@')) {
                const auto all = line.section('/', 1).toDouble();
                if (all > 0) // an estimate can grow, but the bar never goes back
                    show(now, qMax(done, qMin(1., line.mid(1).section('/', 0, 0).toDouble() / all)));
            }
        },
        [this](bool ok) {
            // The code of the end does not tell much, because one part of a post can fail.
            for (const auto &sound : QDir(work->path()).entryList({"sound-*"}, QDir::Files))
                if (!sound.contains(".part") && !sound.endsWith(".ytdl"))
                    return hear(work->filePath(sound));
            if (ok)
                return fail(say("この動画は採譜できません。配信中の動画と、1時間を超える動画には対応していません。",
                                "This video cannot be transcribed. Live streams and videos longer than an hour are "
                                "not supported."));
            const auto says = [this](std::initializer_list<const char *> words) {
                return std::ranges::any_of(
                    words, [this](auto word) { return lastWords.contains(QLatin1String(word), Qt::CaseInsensitive); });
            };
            if (says({"getaddrinfo", "timed out", "Connection", "Failed to resolve"}))
                return fail(say("動画に接続できませんでした。インターネットの接続を確かめてください。",
                                "The video could not be reached. Check the internet connection."));
            if (says({"not a bot", "HTTP Error 429", "Too Many Requests"}))
                return fail(
                    say("動画のサイトが、続けての利用を一時的に止めています。時間をおいてからやり直してください。",
                        "The site has paused further downloads for now. Try again later."));
            if (says({"private", "members", "Sign in", "login", "logged in", "purchase", "premium", "DRM", "country",
                      "authenticat", "authorized", "cookies"}))
                return fail(
                    say("この動画は、ログインや購入が必要か、公開の範囲が限られているため使えません。",
                        "This video cannot be used. It needs a login or a purchase, or is not public everywhere."));
            if (says({"unavailable", "removed", "deleted", "HTTP Error 404"}))
                return fail(say("動画が見つかりません。削除されていないか、リンクが正しいかを確かめてください。",
                                "The video was not found. Check that the link is right and the video still exists."));
            if (says({"Requested format is not available"}))
                return fail(mute());
            if (says({"Unsupported URL", "No video could be found", "no video in this post", "is not a video"}))
                return fail(say("このページから動画を取り出せません。動画か投稿のページのリンクかを確かめてください。"
                                "新しく対応したサイトなら、右上のⓘでyt-dlpを更新すると使えることがあります。",
                                "No video was found on this page. Check that the link leads to a video or a post. "
                                "If yt-dlp supports the site only since recently, updating it under ⓘ may help."));
            if (std::exchange(renewed, true))
                return fail(
                    say("yt-dlpを最新にしても、動画の音声を取り出せませんでした。時間をおいてやり直してください。",
                        "Even the newest yt-dlp could not get the sound of the video. Try again later."));
            // The site has probably changed, and a newer yt-dlp knows how to deal with it.
            show(Step::Update, 0);
            renew([this] { fetch(); });
        });
}

void Listener::hear(const QString &sound) {
    show(Step::Hear, 0);
    const auto script = work->filePath("transcribe.py"), midi = work->filePath("new.mid"), steps = work->filePath("steps");
    QFile file(script);
    if (!file.open(QFile::WriteOnly) || file.write(resource("transcribe.py")) < 0 || !QDir().mkpath(steps))
        return fail(readOnly());
    file.close();
    auto outcome = std::make_shared<QJsonObject>();
    run(
        python("listen"), {"-I", "-X", "utf8", script, sound, place("model"), midi, steps},
        [this, outcome](const QString &line) {
            const auto words = QJsonDocument::fromJson(line.toUtf8()).object();
            if (words.contains("step"))
                show(words["step"] == "hear" ? Step::Hear : Step::Understand, words["part"].toDouble());
            else if (!words.isEmpty())
                *outcome = words;
        },
        [this, outcome, midi](bool ok) {
            const auto problem = (*outcome)["problem"].toString();
            if (problem == "mute")
                return fail(mute());
            if (problem == "long")
                return fail(say("1時間を超える録音や動画は採譜できません。",
                                "Recordings longer than an hour cannot be transcribed."));
            if (!problem.isEmpty())
                return fail(say("音符を聞き取れませんでした。ピアノの演奏が入ったものを使ってください。",
                                "No notes were heard. Use a recording of a piano."));
            if (!ok || !outcome->contains("done"))
                return fail(say("採譜できませんでした。ほかのアプリを閉じてメモリーを空けてから、やり直してください。",
                                "The transcription failed. Close other apps to free memory and try again."));
            keep(midi, (*outcome)["done"] == "score");
        });
}

// Only the MIDI file stays. The sound goes away together with the folder.
void Listener::keep(const QString &midi, bool tidy) {
    const QDir target(performances());
    const auto base = (asFileName(name) + " [" + source->id + "]").trimmed();
    QString path;
    for (int n = 1; path.isEmpty() || QFileInfo::exists(path); ++n)
        path = target.filePath(base + (n == 1 ? "" : QString(" (%1)").arg(n)) + ".mid");
    if (!target.mkpath(".") || !QFile::copy(midi, path))
        return fail(QString(say("採譜したMIDIを保存できませんでした。%1に書き込めるか確かめてください。",
                                "The transcribed MIDI could not be saved. Check that %1 can be written to."))
                        .arg(QDir::toNativeSeparators(target.path())));
    QSettings().setValue(memoryOf(*source), path);
    rest();
    emit finished(path, tidy);
}

// ---- how the work is done ----------------------------------------------------

void Listener::download(const Item &item, Then then) {
    const double before = megabytes;
    const auto advance = [this, before](qint64 bytes) {
        megabytes = before + static_cast<double>(bytes) / 1e6;
        show(now, megabytes / allMegabytes);
    };
    const auto path = place(item.file);
    if (QFileInfo(path).size() == item.size) { // was checked before it got its name
        advance(item.size);
        return then();
    }
    struct Load {
        QFile file;
        QCryptographicHash hash{QCryptographicHash::Sha256};
        qint64 size = 0;
        bool stored = true;
    };
    auto load = std::make_shared<Load>();
    load->file.setFileName(path + ".part");
    if (!QDir().mkpath(QFileInfo(path).path()) || !load->file.open(QFile::WriteOnly))
        return fail(readOnly());
    if (!network)
        network = new QNetworkAccessManager(this);
    QNetworkRequest request{QUrl(item.address)};
    request.setHeader(QNetworkRequest::UserAgentHeader, "NuanceChan");
    request.setTransferTimeout(30000);
    reply = network->get(request);
    const auto take = [this, load, advance, limit = item.size] {
        const auto bytes = reply->readAll();
        load->size += bytes.size();
        load->hash.addData(bytes);
        load->stored = load->stored && load->file.write(bytes) == bytes.size();
        if (!load->stored || load->size > limit)
            reply->abort();
        else
            advance(load->size);
    };
    connect(reply, &QNetworkReply::readyRead, this, take);
    connect(reply, &QNetworkReply::finished, this, [this, load, path, &item, then] {
        const auto last = std::exchange(reply, nullptr);
        last->deleteLater();
        const auto end = last->readAll();
        load->size += end.size();
        load->hash.addData(end);
        load->stored = load->stored && load->file.write(end) == end.size() && load->file.flush();
        load->file.close();
        if (!load->stored)
            return fail(unsaved());
        if (last->error() != QNetworkReply::NoError)
            return fail(offline());
        if (load->size != item.size || load->hash.result().toHex() != item.hash)
            return fail(say("採譜ツールの内容が、配布されているものと違います。時間をおいてやり直してください。",
                            "The downloaded tools differ from the published ones. Try again later."));
        QFile::remove(path);
        if (!load->file.rename(path))
            return fail(unsaved());
        then();
    });
}

void Listener::uv(const QStringList &arguments, int size, Then then) {
    const double before = megabytes;
    auto sizes = std::make_shared<QHash<QString, double>>();
    run(
        place("uv.exe"), arguments,
        [this, sizes](const QString &line) {
            // uv names the large files when they start and when they are there.
            static const QRegularExpression start(R"(^Downloading (\S+).*\(([\d.]+)MiB\)$)"), end(R"(^\s*Downloaded (\S+))");
            if (const auto match = start.match(line); match.hasMatch()) {
                sizes->insert(match.captured(1), match.captured(2).toDouble() * 1.048576);
            } else if (const auto there = end.match(line); there.hasMatch() && now == Step::Prepare) {
                megabytes += sizes->take(there.captured(1));
                show(now, megabytes / allMegabytes);
            }
        },
        [this, before, size, then](bool ok) {
            if (!ok)
                return fail(offline());
            megabytes = before + size;
            if (now == Step::Prepare)
                show(now, megabytes / allMegabytes);
            then();
        });
}

void Listener::run(const QString &program, const QStringList &arguments, std::function<void(const QString &)> line,
                   std::function<void(bool)> then) {
    auto environment = QProcessEnvironment::systemEnvironment();
    for (const auto &key : environment.keys())
        for (const auto prefix : {"PYTHON", "UV_", "PIP_", "VIRTUAL_ENV", "CONDA"})
            if (key.startsWith(QLatin1String(prefix), Qt::CaseInsensitive))
                environment.remove(key);
    environment.insert("UV_NO_CONFIG", "1");
    environment.insert("UV_DEFAULT_INDEX", "https://pypi.org/simple");
    environment.insert("UV_CACHE_DIR", place("cache"));
    environment.insert("UV_PYTHON_INSTALL_DIR", place("python"));
    environment.insert("UV_PYTHON_INSTALL_REGISTRY", "0"); // leaves no trace outside of the folder
    environment.insert("UV_PYTHON_INSTALL_BIN", "0");

    process = new QProcess(this);
    process->setProcessEnvironment(environment);
    process->setProcessChannelMode(QProcess::MergedChannels);
    process->setWorkingDirectory(folder);
    process->setStandardInputFile(QProcess::nullDevice());
    // In the job from its first moment on, together with all that it starts itself.
    struct Start {
        STARTUPINFOEXW info{};
        std::array<char, 128> room;
        HANDLE job;
    };
    process->setCreateProcessArgumentsModifier(
        [start = std::make_shared<Start>(), job = job](QProcess::CreateProcessArguments *arguments) {
            start->job = job;
            start->info.StartupInfo = *arguments->startupInfo;
            start->info.StartupInfo.cb = sizeof start->info;
            start->info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(start->room.data());
            SIZE_T size = start->room.size();
            InitializeProcThreadAttributeList(start->info.lpAttributeList, 1, 0, &size);
            UpdateProcThreadAttribute(start->info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &start->job,
                                      sizeof start->job, nullptr, nullptr);
            arguments->startupInfo = reinterpret_cast<STARTUPINFOW *>(&start->info);
            arguments->flags |= CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS | EXTENDED_STARTUPINFO_PRESENT;
        });
    const auto read = [this, line] {
        while (process && process->canReadLine()) {
            const auto text = QString::fromUtf8(process->readLine()).trimmed();
            if (text.startsWith("ERROR") || text.startsWith("error"))
                lastWords = text;
            line(text);
        }
    };
    connect(process, &QProcess::readyRead, this, read);
    connect(process, &QProcess::finished, this, [this, read, then](int code, QProcess::ExitStatus status) {
        read();
        std::exchange(process, nullptr)->deleteLater();
        then(status == QProcess::NormalExit && code == 0);
    });
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return; // finished() follows
        std::exchange(process, nullptr)->deleteLater();
        fail(say("採譜ツールを起動できませんでした。右上の「このアプリについて」から削除して、やり直してください。",
                 "The transcription tools could not be started. Remove them in \"About this app\" at the top right "
                 "and try again."));
    });
    process->start(program, arguments);
}

void Listener::show(Step step, double part) {
    now = step;
    done = part;
    emit changed();
}

double Listener::part() const {
    const double fetched = source && source->isFile() ? 0 : .05;
    switch (now) { // roughly the share of the time that each step takes
    case Step::Fetch:
        return fetched * done;
    case Step::Hear:
        return fetched + (.7 - fetched) * done;
    case Step::Understand:
        return .7 + .3 * done;
    default:
        return done;
    }
}

QString Listener::report() const {
    const auto percent = QString(say("　%1%", " %1%")).arg(qBound(0, static_cast<int>(part() * 100), 100));
    switch (now) {
    case Step::Idle:
        return {};
    case Step::Prepare:
        return say("採譜ツールを準備しています…", "Setting up the transcription tools…") + percent;
    case Step::Update:
        return say("yt-dlpの新しい版を確認しています…", "Looking for a newer yt-dlp…");
    case Step::Remove:
        return say("採譜ツールを削除しています…", "Removing the transcription tools…");
    case Step::Fetch:
        return say("動画の音声をダウンロードしています…", "Downloading the sound…") + percent;
    case Step::Hear:
        return say("音符とペダルを聞き取っています…", "Listening for notes and pedal…") + percent;
    case Step::Understand:
        return say("拍に合わせてペダルを整えています…", "Fitting the pedal to the beat…") + percent;
    }
    return {};
}

void Listener::rest() {
    if (process) {
        process->disconnect(this);
        TerminateJobObject(job, 1);
        process->kill();
        process->waitForFinished(5000);
        delete std::exchange(process, nullptr);
    }
    if (reply) {
        const auto last = std::exchange(reply, nullptr);
        last->disconnect(this);
        last->abort();
        last->deleteLater();
    }
    work.reset();
    lock.reset();
    ++round;
    now = Step::Idle;
    emit changed();
}

void Listener::fail(const QString &problem) {
    rest();
    emit failed(problem);
}

void Listener::cancel() {
    if (busy() && now != Step::Remove)
        rest();
}
