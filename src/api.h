#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>

struct VideoResult {
    QString status;
    QString url;
    QString error;
    QString requestId;
    double costUsd = -1;
    int duration = 0;
    bool moderationOk = true;
};

QJsonObject imageGenerationBody(const QString &model, const QString &prompt, int seconds, const QString &resolution,
                                const QByteArray &png);
// grok-imagine-video-1.5 pins image as the opening frame and last_frame as the
// closing one, then interpolates. That request is reference-to-video, so the
// resolution argument is at most 720p.
QJsonObject spanGenerationBody(const QString &prompt, int seconds, const QString &resolution, const QByteArray &startPng,
                               const QByteArray &endPng);
QJsonObject extensionBody(const QString &prompt, int seconds, const QByteArray &mp4);
VideoResult parseVideoResult(const QByteArray &body);

// Blocks the calling thread on its own event loop. Call it from a worker.
VideoResult requestVideo(const QString &apiKey, const QString &path, const QJsonObject &body, QByteArray *downloaded,
                         QString *networkError);
