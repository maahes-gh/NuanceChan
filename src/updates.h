// Checks for published versions. Downloading is left to the user's browser.
#pragma once
#include <QObject>
#include <QUrl>
#include <QVersionNumber>
#include <optional>

class QNetworkAccessManager;

inline const QString projectPage = "https://github.com/maahes-gh/NuanceChan";

struct Release {
    QVersionNumber version;
    QUrl page;
};

std::optional<Release> readRelease(const QByteArray &data);

class Updates : public QObject {
    Q_OBJECT
  public:
    enum class State { Unchecked, Checking, Current, Available, NotPublished, Failed };

    explicit Updates(QNetworkAccessManager *manager = nullptr) : network(manager) {}
    void start();
    void resume(const Updates &before); // what another one has found out, without asking again
    void check();
    State state() const { return status; }
    const Release &latest() const { return release; }

  signals:
    void changed();

  private:
    QNetworkAccessManager *network;
    State status = State::Unchecked;
    Release release;
};
