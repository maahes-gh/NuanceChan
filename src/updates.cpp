#include "updates.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSettings>
#include <QTimer>

std::optional<Release> readRelease(const QByteArray &data) {
    const auto object = QJsonDocument::fromJson(data).object();
    if (object.value("draft").toBool() || object.value("prerelease").toBool())
        return {};
    const auto tag = object.value("tag_name").toString();
    static const QRegularExpression stable(R"(\Av?([0-9]+(?:\.[0-9]+)*)\z)");
    const auto match = stable.match(tag);
    if (!match.hasMatch())
        return {};
    qsizetype end = 0;
    const auto version = QVersionNumber::fromString(match.capturedView(1), &end);
    if (version.isNull() || end != match.capturedLength(1))
        return {};
    // A response can name a version, never an arbitrary download destination.
    return Release{version, QUrl(projectPage + "/releases/tag/" + tag)};
}

void Updates::start() {
    QSettings settings;
    if (!settings.value("firstRunDone", false).toBool()) {
        settings.setValue("firstRunDone", true);
        return;
    }
    if (settings.value("checkUpdates", true).toBool())
        check();
}

void Updates::resume(const Updates &before) {
    if (before.status == State::Checking)
        return check(); // its answer will not come any more
    status = before.status;
    release = before.release;
    emit changed();
}

void Updates::check() {
    if (status == State::Checking)
        return;
    status = State::Checking;
    emit changed();
    if (!network)
        network = new QNetworkAccessManager(this);
    QNetworkRequest request(QUrl("https://api.github.com/repos/maahes-gh/NuanceChan/releases/latest"));
    request.setHeader(QNetworkRequest::UserAgentHeader, "NuanceChan");
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    auto reply = network->get(request);
    QTimer::singleShot(10000, reply, [reply] {
        if (reply->isRunning())
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool ok = reply->error() == QNetworkReply::NoError && code == 200;
        const auto found = ok ? readRelease(reply->readAll()) : std::nullopt;
        const auto current = QVersionNumber::fromString(QCoreApplication::applicationVersion());
        if (code == 404) {
            status = State::NotPublished;
        } else if (!found || current.isNull()) {
            status = State::Failed;
        } else {
            release = *found;
            status = release.version.normalized() > current.normalized() ? State::Available : State::Current;
        }
        emit changed();
    });
}
