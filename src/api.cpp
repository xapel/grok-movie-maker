#include "api.h"

#include <QEventLoop>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

namespace {

QString dataUrl(const QString &mime, const QByteArray &bytes) {
    return QStringLiteral("data:%1;base64,%2").arg(mime, QString::fromLatin1(bytes.toBase64()));
}

QNetworkRequest jsonRequest(const QUrl &url, const QString &apiKey) {
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("Authorization", QByteArray("Bearer ") + apiKey.toUtf8());
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    return request;
}

} // namespace

QJsonObject imageGenerationBody(const QString &model, const QString &prompt, int seconds, const QString &resolution,
                                const QByteArray &png) {
    return {{"model", model},
            {"prompt", prompt},
            {"duration", seconds},
            {"resolution", resolution},
            {"image", QJsonObject{{"url", dataUrl(QStringLiteral("image/png"), png)}}}};
}

QJsonObject spanGenerationBody(const QString &prompt, int seconds, const QString &resolution, const QByteArray &startPng,
                               const QByteArray &endPng) {
    return {{"model", QStringLiteral("grok-imagine-video-1.5")},
            {"prompt", prompt},
            {"duration", seconds},
            {"resolution", resolution},
            {"image", QJsonObject{{"url", dataUrl(QStringLiteral("image/png"), startPng)}}},
            {"last_frame", QJsonObject{{"url", dataUrl(QStringLiteral("image/png"), endPng)}}}};
}

QJsonObject extensionBody(const QString &prompt, int seconds, const QByteArray &mp4) {
    return {{"model", QStringLiteral("grok-imagine-video")},
            {"prompt", prompt},
            {"duration", seconds},
            {"video", QJsonObject{{"url", dataUrl(QStringLiteral("video/mp4"), mp4)}}}};
}

VideoResult parseVideoResult(const QByteArray &body) {
    VideoResult result;
    const QJsonObject object = QJsonDocument::fromJson(body).object();
    result.requestId = object.value("request_id").toString();
    result.status = object.value("status").toString();
    const QJsonObject error = object.value("error").toObject();
    if (!error.isEmpty())
        result.error = error.value("message").toString(object.value("error").toString());
    else if (object.value("error").isString())
        result.error = object.value("error").toString();
    const QJsonObject video = object.value("video").toObject();
    result.url = video.value("url").toString();
    result.duration = video.value("duration").toInt();
    if (video.contains("respect_moderation"))
        result.moderationOk = video.value("respect_moderation").toBool();
    const QJsonValue ticks = object.value("usage").toObject().value("cost_in_usd_ticks");
    if (ticks.isDouble())
        result.costUsd = ticks.toDouble() / 10000000000.0;
    return result;
}

VideoResult requestVideo(const QString &apiKey, const QString &path, const QJsonObject &body, QByteArray *downloaded,
                         QString *networkError) {
    VideoResult result;
    QNetworkAccessManager network;
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    bool timedOut = false;
    QObject::connect(&timeout, &QTimer::timeout, &loop, [&] {
        timedOut = true;
        loop.quit();
    });
    timeout.start(600000);

    QNetworkReply *post = network.post(jsonRequest(QUrl(QStringLiteral("https://api.x.ai") + path), apiKey),
                                       QJsonDocument(body).toJson(QJsonDocument::Compact));
    QObject::connect(post, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    if (timedOut) {
        post->abort();
        if (networkError)
            *networkError = QStringLiteral("timeout");
        post->deleteLater();
        return result;
    }
    const QByteArray posted = post->readAll();
    const bool postFailed = post->error() != QNetworkReply::NoError;
    const QString postError = post->errorString();
    post->deleteLater();
    if (postFailed) {
        if (networkError)
            *networkError = postError;
        result.error = QString::fromUtf8(posted).left(400);
        return result;
    }
    result = parseVideoResult(posted);
    if (result.requestId.isEmpty()) {
        if (networkError && result.error.isEmpty())
            *networkError = QStringLiteral("no request id");
        return result;
    }

    // Poll until the clip is ready. The timer is the wait; nothing spins.
    while (!timedOut && result.status != QLatin1String("done") && result.status != QLatin1String("failed")
           && result.status != QLatin1String("expired")) {
        QEventLoop pause;
        QTimer::singleShot(2000, &pause, &QEventLoop::quit);
        pause.exec();
        if (timedOut) {
            if (networkError)
                *networkError = QStringLiteral("timeout");
            break;
        }

        QNetworkReply *poll =
            network.get(jsonRequest(QUrl(QStringLiteral("https://api.x.ai/v1/videos/") + result.requestId), apiKey));
        QEventLoop wait;
        QObject::connect(poll, &QNetworkReply::finished, &wait, &QEventLoop::quit);
        wait.exec();
        const QByteArray payload = poll->readAll();
        const bool failed = poll->error() != QNetworkReply::NoError;
        const QString failure = poll->errorString();
        poll->deleteLater();
        if (failed) {
            if (networkError)
                *networkError = failure;
            break;
        }
        const VideoResult polled = parseVideoResult(payload);
        result.status = polled.status;
        result.url = polled.url;
        result.error = polled.error;
        result.duration = polled.duration;
        result.moderationOk = polled.moderationOk;
        result.costUsd = polled.costUsd;
        if (result.status == QLatin1String("done") || result.status == QLatin1String("failed")
            || result.status == QLatin1String("expired"))
            break;
    }

    if (!timedOut && result.status == QLatin1String("done") && result.moderationOk && !result.url.isEmpty() && downloaded) {
        QNetworkRequest download{QUrl(result.url)};
        download.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        QNetworkReply *file = network.get(download);
        QEventLoop wait;
        QObject::connect(file, &QNetworkReply::finished, &wait, &QEventLoop::quit);
        wait.exec();
        if (file->error() == QNetworkReply::NoError)
            *downloaded = file->readAll();
        else if (networkError)
            *networkError = file->errorString();
        file->deleteLater();
    }
    return result;
}
