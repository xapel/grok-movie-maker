#include "project.h"

#include <algorithm>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace {

QJsonObject segmentObject(const Segment &segment) {
    return {{"mode", segment.mode},
            {"model", segment.model},
            {"prompt", segment.prompt},
            {"addedSeconds", segment.addedSeconds},
            {"dropAudio", segment.dropAudio},
            {"estimateUsd", segment.estimateUsd},
            {"actualUsd", segment.actualUsd},
            {"video", segment.video},
            {"audio", segment.audio},
            {"startStill", segment.startStill},
            {"endStill", segment.endStill}};
}

Segment segmentFrom(const QJsonObject &object) {
    Segment segment;
    segment.mode = object.value("mode").toString();
    segment.model = object.value("model").toString();
    segment.prompt = object.value("prompt").toString();
    segment.addedSeconds = object.value("addedSeconds").toDouble();
    segment.dropAudio = object.value("dropAudio").toBool(true);
    segment.estimateUsd = object.value("estimateUsd").toDouble();
    segment.actualUsd = object.value("actualUsd").toDouble(-1);
    segment.video = object.value("video").toString();
    segment.audio = object.value("audio").toString();
    segment.startStill = object.value("startStill").toString();
    segment.endStill = object.value("endStill").toString();
    return segment;
}

QJsonObject partObject(const SoundtrackPart &part) {
    return {{"silence", part.silence}, {"file", part.file}, {"name", part.name}, {"seconds", part.seconds}};
}

SoundtrackPart partFrom(const QJsonObject &object) {
    SoundtrackPart part;
    part.silence = object.value("silence").toBool();
    part.file = object.value("file").toString();
    part.name = object.value("name").toString();
    part.seconds = object.value("seconds").toDouble();
    return part;
}

} // namespace

bool Project::create(const QString &directory, ResolutionTier tier, QString *error) {
    QDir dir(directory);
    if (dir.exists() && !dir.isEmpty()) {
        if (error)
            *error = QStringLiteral("exists");
        return false;
    }
    if (!QDir().mkpath(directory) || !QDir().mkpath(directory + QStringLiteral("/segments"))) {
        if (error)
            *error = QStringLiteral("create");
        return false;
    }
    m_directory = directory;
    m_tier = tier;
    m_width = 0;
    m_height = 0;
    m_duration = 0;
    m_soundtrack.clear();
    m_soundtrackDuration = 0;
    m_parts.clear();
    m_segments.clear();
    m_redo.clear();
    return save(error);
}

bool Project::load(const QString &directory, QString *error) {
    QFile file(directory + QStringLiteral("/project.json"));
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("read");
        return false;
    }
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    if (object.value("resolution").toString().isEmpty()) {
        if (error)
            *error = QStringLiteral("read");
        return false;
    }
    m_directory = directory;
    m_tier = tierFromName(object.value("resolution").toString());
    m_width = object.value("width").toInt();
    m_height = object.value("height").toInt();
    m_duration = object.value("duration").toDouble();
    m_soundtrack = object.value("soundtrack").toString();
    m_soundtrackDuration = object.value("soundtrackDuration").toDouble();
    m_parts.clear();
    const QJsonArray parts = object.value("soundtrackParts").toArray();
    if (!parts.isEmpty()) {
        for (const auto &value : parts)
            m_parts << partFrom(value.toObject());
    } else if (!m_soundtrack.isEmpty()) {
        // Projects saved before the soundtrack was a list store one file.
        SoundtrackPart part;
        part.file = m_soundtrack;
        part.name = QFileInfo(m_soundtrack).fileName();
        part.seconds = m_soundtrackDuration;
        m_parts << part;
    }
    m_segments.clear();
    for (const auto &value : object.value("segments").toArray())
        m_segments << segmentFrom(value.toObject());
    m_redo.clear();
    return true;
}

bool Project::save(QString *error) const {
    QJsonArray segments;
    for (const Segment &segment : m_segments)
        segments.append(segmentObject(segment));
    QJsonArray parts;
    for (const SoundtrackPart &part : m_parts)
        parts.append(partObject(part));
    const QJsonObject object{{"resolution", tierName(m_tier)},
                             {"width", m_width},
                             {"height", m_height},
                             {"duration", m_duration},
                             {"soundtrack", m_soundtrack},
                             {"soundtrackDuration", m_soundtrackDuration},
                             {"soundtrackParts", parts},
                             {"segments", segments}};
    QSaveFile file(m_directory + QStringLiteral("/project.json"));
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(object).toJson()) < 0 || !file.commit()) {
        if (error)
            *error = QStringLiteral("save");
        return false;
    }
    return true;
}

void Project::setFrame(int width, int height) {
    if (m_width == 0 && width > 0 && height > 0) {
        m_width = width;
        m_height = height;
    }
}

void Project::setSoundtrack(const QString &relativePath, double duration) {
    m_soundtrack = relativePath;
    m_soundtrackDuration = duration;
}

void Project::setSoundtrackParts(const QVector<SoundtrackPart> &parts, const QString &mixRelative) {
    m_parts = parts;
    m_soundtrack = mixRelative;
    double total = 0;
    for (const SoundtrackPart &part : m_parts)
        total += part.seconds;
    m_soundtrackDuration = total;
}

void Project::clearSoundtrack() {
    m_soundtrack.clear();
    m_soundtrackDuration = 0;
    m_parts.clear();
}

void Project::addSegment(const Segment &segment) {
    m_segments << segment;
    m_redo.clear();
    m_duration += segment.addedSeconds;
}

bool Project::replaceSegment(int index, const Segment &segment) {
    if (index < 0 || index >= m_segments.size())
        return false;
    m_duration = std::max(0.0, m_duration - m_segments[index].addedSeconds + segment.addedSeconds);
    m_segments[index] = segment;
    return true;
}

bool Project::undo() {
    if (m_segments.isEmpty())
        return false;
    const Segment segment = m_segments.takeLast();
    m_duration = std::max(0.0, m_duration - segment.addedSeconds);
    m_redo << segment;
    return true;
}

bool Project::redo() {
    if (m_redo.isEmpty())
        return false;
    const Segment segment = m_redo.takeLast();
    m_segments << segment;
    m_duration += segment.addedSeconds;
    return true;
}

QString Project::masterPath() const {
    return m_directory + QStringLiteral("/master.mp4");
}

QString Project::absolute(const QString &relative) const {
    return relative.isEmpty() ? QString() : m_directory + QLatin1Char('/') + relative;
}
