// Makes a performance out of a recording: yt-dlp fetches the sound of a video, Transkun
// hears the notes, DuET finds the beats. These tools live in a folder of their own.
#pragma once
#include <QFutureWatcher>
#include <QLockFile>
#include <QObject>
#include <QTemporaryDir>
#include <QUrl>
#include <functional>
#include <memory>
#include <optional>

class QNetworkAccessManager;
class QNetworkReply;
class QProcess;

// The page of a video, or a file on this PC.
struct Source {
    QString id; // goes into the name of the MIDI file
    QUrl place;
    bool isFile() const { return place.isLocalFile(); }
};

// The page that a link or a shared text points to. Which sites work is up to yt-dlp.
std::optional<Source> readLink(const QString &text);

// A recording or a video on this PC. ffmpeg finds out what is really in it.
bool isSound(const QString &path);
Source readSound(const QString &path);

// The newest MIDI file that was made of the same source before, or nothing.
QString heardBefore(const Source &source);

// Moves such a file from the folder where it was made to the score, and names it like the
// score: "Song.mid", or "Song (2).mid" if that exists. Gives the place where it is now.
QString putBeside(const QString &midi, const QString &score);

// Names the exact set of tools that this version of the program needs.
QByteArray toolsNeeded();

// Removes what is left over from the setup, and the parts of PyTorch that only C++ programs need.
void dropBallast(const QString &folder);

class Listener : public QObject {
    Q_OBJECT
  public:
    enum class Step { Idle, Prepare, Update, Remove, Fetch, Hear, Understand };

    explicit Listener(QNetworkAccessManager *manager = nullptr);
    ~Listener() override;

    bool ready() const;     // the tools are there, as this version of the program needs them
    bool installed() const; // at least some of them are there
    QString versions() const;

    void listen(const Source &source); // prepares the tools first if that is needed
    void update();                     // fetches the newest yt-dlp
    void remove();
    void cancel();

    bool busy() const { return now != Step::Idle; }
    bool hasSource() const { return busy() && source.has_value(); }
    QString title() const { return name; }
    QString report() const; // what is being done, and how much of it
    double part() const;    // of the tools, or of the whole work on the source

  signals:
    void changed();
    void finished(const QString &midi, bool tidy); // tidy: with the beats and the pedal of DuET
    void failed(const QString &problem);
    void maintained(const QString &message); // the end of update() and remove()

  private:
    using Then = std::function<void()>;
    struct Item {
        const char *file, *address, *hash;
        qint64 size;
    };

    bool begin(Step step);
    void prepare(Then then);
    void renew(Then then);
    bool settle();
    void fetch();
    void hear(const QString &sound);
    void keep(const QString &midi, bool tidy);

    void download(const Item &item, Then then);
    void unpack(Then then);
    void run(const QString &program, const QStringList &arguments,
             std::function<void(const QString &)> line, std::function<void(bool)> then);
    void uv(const QStringList &arguments, int megabytes, Then then);
    void show(Step step, double part);
    void fail(const QString &problem);
    void rest(); // stops what is running and tidies up
    QString converter() const;

    QString place(const QString &file) const { return folder + "/" + file; }
    QString python(const QString &environment) const { return place(environment + "/Scripts/python.exe"); }

    const QString folder;
    QNetworkAccessManager *network;
    QNetworkReply *reply = nullptr;
    QProcess *process = nullptr;
    void *job = nullptr; // holds the programs that the tools start themselves
    std::unique_ptr<QTemporaryDir> work;
    std::unique_ptr<QLockFile> lock; // two windows must not change the tools at once
    QFutureWatcher<bool> cleaning;
    QFuture<void> tidying; // deletes the cache, and goes on after cancel()
    Step now = Step::Idle;
    bool renewed = false; // yt-dlp is the newest one already
    int round = 0; // a step that was cancelled must not go on later
    double done = 0, megabytes = 0;
    std::optional<Source> source;
    QString name, lastWords;
};
