#include "backend.h"

#include "api.h"
#include "portalfilepicker.h"
#include "pricing.h"

#include <QDateTime>
#include <QDir>
#include <QEventLoopLocker>
#include <cstdio>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QMetaObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QtConcurrent>

#include <algorithm>
#include <cmath>

namespace {

// The movie as it is exported and previewed: the picture with the soundtrack,
// or with the audio of its segments when there is no soundtrack.
bool writeMovie(const QString &master, const QString &soundtrack, const QString &segmentAudio, const QString &out) {
    Media media;
    QString error;
    if (!soundtrack.isEmpty())
        return media.muxAudio(master, soundtrack, out, &error);
    if (QFile::exists(segmentAudio))
        return media.muxAudio(master, segmentAudio, out, &error);
    QFile::remove(out);
    return QFile::copy(master, out);
}

QString frameUrl(const QString &path) {
    if (path.isEmpty() || !QFileInfo::exists(path))
        return {};
    QUrl url = QUrl::fromLocalFile(path);
    // The same .tmp names are overwritten. The query changes Qt's image cache key.
    url.setQuery(QString::number(QFileInfo(path).lastModified().toMSecsSinceEpoch()));
    return url.toString();
}

QString cleanName(QString name) {
    name = name.trimmed();
    name.replace(QLatin1Char('/'), QLatin1Char('-'));
    name.replace(QLatin1Char('\\'), QLatin1Char('-'));
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' ')))
        name.chop(1);
    if (name == QLatin1String(".") || name == QLatin1String(".."))
        return {};
    return name;
}

QString relativeCopy(const QString &source, const QString &directory, const QString &fileName, QString *error) {
    const QString dest = directory + QLatin1Char('/') + fileName;
    QFile::remove(dest);
    if (!QFile::copy(source, dest)) {
        if (error)
            *error = QStringLiteral("copy");
        return {};
    }
    return fileName;
}

bool insideProject(const QString &relative) {
    return !relative.isEmpty() && !relative.startsWith(QLatin1Char('/')) && !relative.contains(QLatin1String(".."));
}

void removeProjectFile(const QString &directory, const QString &relative) {
    if (directory.isEmpty() || !insideProject(relative))
        return;
    QFile::remove(directory + QLatin1Char('/') + relative);
}

// Builds the master track beside the project. A single clip is used as it
// stands. Anything else, including a silence gap, is written to
// .tmp/soundtrack-mix.m4a and left there for the GUI thread to swap in.
bool mixSoundtrack(const QString &directory, const QVector<SoundtrackPart> &parts, QString *mixRelative, bool *staged,
                   QString *error) {
    *staged = false;
    if (parts.isEmpty()) {
        if (error)
            *error = QStringLiteral("nothing to join");
        return false;
    }
    int files = 0;
    for (const SoundtrackPart &part : parts) {
        if (!part.silence)
            ++files;
    }
    if (parts.size() == 1 && files == 1) {
        *mixRelative = parts.first().file;
        return true;
    }

    Media media;
    const QString scratch = directory + QStringLiteral("/.tmp");
    QDir().mkpath(scratch);
    QStringList inputs;
    QStringList temps;
    for (int i = 0; i < parts.size(); ++i) {
        const SoundtrackPart &part = parts.at(i);
        if (!part.silence) {
            inputs << directory + QLatin1Char('/') + part.file;
            continue;
        }
        const QString temp = scratch + QStringLiteral("/gap-%1.m4a").arg(i);
        if (!media.writeSilence(temp, std::max(0.05, part.seconds), error)) {
            for (const QString &tempFile : temps)
                QFile::remove(tempFile);
            return false;
        }
        temps << temp;
        inputs << temp;
    }
    const QString stagedPath = scratch + QStringLiteral("/soundtrack-mix.m4a");
    const bool joined = media.joinAudio(inputs, stagedPath, error);
    for (const QString &tempFile : temps)
        QFile::remove(tempFile);
    if (!joined) {
        QFile::remove(stagedPath);
        return false;
    }
    *mixRelative = QStringLiteral("soundtrack-mix.m4a");
    *staged = true;
    return true;
}

struct GenOutcome {
    bool ok = false;
    QString errorCode;
    QString detail;
    double actualUsd = -1;
    double addedSeconds = 0;
    QString video;
    QString audio;
};

GenOutcome generateClip(const QString &apiKey, const QString &model, bool extend, const QString &resolution, int seconds,
                        const QString &prompt, bool dropAudio, const QString &inputPath, const QString &endPath,
                        double skipSeconds, const QString &directory, int index, int width, int height) {
    GenOutcome outcome;
    QFile input(inputPath);
    if (!input.open(QIODevice::ReadOnly)) {
        outcome.errorCode = QStringLiteral("media");
        return outcome;
    }
    const QByteArray bytes = input.readAll();
    QByteArray endBytes;
    if (!endPath.isEmpty()) {
        QFile endFile(endPath);
        if (!endFile.open(QIODevice::ReadOnly)) {
            outcome.errorCode = QStringLiteral("media");
            return outcome;
        }
        endBytes = endFile.readAll();
    }
    const QJsonObject body = extend ? extensionBody(prompt, seconds, bytes)
                                    : endBytes.isEmpty() ? imageGenerationBody(model, prompt, seconds, resolution, bytes)
                                                         : spanGenerationBody(prompt, seconds, resolution, bytes, endBytes);
    const QString path = extend ? QStringLiteral("/v1/videos/extensions") : QStringLiteral("/v1/videos/generations");
    QByteArray downloaded;
    QString networkError;
    const VideoResult result = requestVideo(apiKey, path, body, &downloaded, &networkError);
    if (networkError == QLatin1String("timeout")) {
        outcome.errorCode = QStringLiteral("timeout");
        return outcome;
    }
    if (!networkError.isEmpty() && result.status != QLatin1String("done")) {
        outcome.errorCode = QStringLiteral("http");
        outcome.detail = networkError;
        return outcome;
    }
    if (!result.moderationOk || result.status == QLatin1String("failed") || result.status == QLatin1String("expired")) {
        outcome.errorCode = QStringLiteral("moderation");
        outcome.detail = result.error;
        return outcome;
    }
    if (downloaded.isEmpty()) {
        outcome.errorCode = QStringLiteral("download");
        outcome.detail = result.error;
        return outcome;
    }

    const QString raw = directory + QStringLiteral("/.tmp/result.mp4");
    QFile rawFile(raw);
    if (!rawFile.open(QIODevice::WriteOnly) || rawFile.write(downloaded) != downloaded.size()) {
        outcome.errorCode = QStringLiteral("media");
        return outcome;
    }
    rawFile.close();

    const QString videoName = QStringLiteral("segments/%1.mp4").arg(index, 3, 10, QLatin1Char('0'));
    const QString videoPath = directory + QLatin1Char('/') + videoName;
    Media media;
    QString mediaError;
    const bool fitted = extend ? media.dropHeadAndFit(raw, skipSeconds, videoPath, width, height, &mediaError)
                               : media.fitFrame(raw, videoPath, width, height, &mediaError);
    if (!fitted) {
        outcome.errorCode = QStringLiteral("media");
        outcome.detail = mediaError;
        return outcome;
    }
    const MediaInfo info = media.probe(videoPath);
    if (!info.ok) {
        outcome.errorCode = QStringLiteral("media");
        return outcome;
    }
    outcome.addedSeconds = info.duration;
    outcome.video = videoName;
    outcome.actualUsd = result.costUsd;
    if (!dropAudio) {
        const QString audioName = QStringLiteral("segments/%1.m4a").arg(index, 3, 10, QLatin1Char('0'));
        if (media.extractAudio(raw, skipSeconds, directory + QLatin1Char('/') + audioName, &mediaError))
            outcome.audio = audioName;
    }
    outcome.ok = true;
    return outcome;
}

} // namespace

Backend::Backend(const QString &keyFile, QObject *parent)
    : QObject(parent), m_picker(new PortalFilePicker(this)),
      m_keyFile(keyFile.isEmpty()
                    ? QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + QStringLiteral("/api-key")
                    : keyFile) {
    connect(m_picker, &FilePicker::selected, this, &Backend::onPicked);
    connect(m_picker, &FilePicker::cancelled, this, &Backend::onPickCancelled);
    connect(m_picker, &FilePicker::failed, this, [this](const QString &message) {
        setError(QStringLiteral("detail"), message);
        clearPick();
    });
    m_hasApiKey = !readKey().isEmpty();
    refreshChoices();
    if (qEnvironmentVariableIsSet("GROK_MOVIE_MAKER_DEMO"))
        loadDemo();
}

Backend::~Backend() {
    delete m_locker;
}

QString Backend::projectName() const {
    return m_project ? QFileInfo(m_project->directory()).fileName() : QString();
}

QString Backend::resolution() const {
    return m_project ? tierName(m_project->tier()) : QString();
}

int Backend::frameWidth() const {
    return m_project ? m_project->width() : 0;
}

int Backend::frameHeight() const {
    return m_project ? m_project->height() : 0;
}

double Backend::durationSeconds() const {
    return m_project ? m_project->duration() : 0;
}

QString Backend::soundtrackName() const {
    return m_project && !m_project->soundtrack().isEmpty() ? QFileInfo(m_project->soundtrack()).fileName() : QString();
}

double Backend::soundtrackSeconds() const {
    return m_project ? m_project->soundtrackDuration() : 0;
}

QVariantList Backend::soundtrackParts() const {
    QVariantList list;
    if (!m_project)
        return list;
    for (const SoundtrackPart &part : m_project->soundtrackParts()) {
        list << QVariantMap{{QStringLiteral("silence"), part.silence},
                            {QStringLiteral("name"), part.name},
                            {QStringLiteral("seconds"), part.seconds}};
    }
    return list;
}

QString Backend::lastFrameUrl() const {
    if (!m_project)
        return {};
    const QString path = m_project->directory() + QStringLiteral("/last.png");
    return QFile::exists(path) ? QUrl::fromLocalFile(path).toString() : QString();
}

QString Backend::moviesFolder() const {
    if (!m_moviesFolder.isEmpty())
        return m_moviesFolder;
    const QString movies = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    const QString root = (movies.isEmpty() ? QDir::homePath() : movies) + QStringLiteral("/Grok Movie Maker");
    QDir().mkpath(root);
    return root;
}

QVariantList Backend::segments() const {
    QVariantList list;
    if (!m_project)
        return list;
    for (const Segment &segment : m_project->segments()) {
        list << QVariantMap{{"model", segment.model},
                            {"prompt", segment.prompt},
                            {"addedSeconds", segment.addedSeconds},
                            {"dropAudio", segment.dropAudio},
                            {"estimateUsd", segment.estimateUsd},
                            {"actualUsd", segment.actualUsd}};
    }
    return list;
}

void Backend::setAddedSeconds(int seconds) {
    seconds = std::clamp(seconds, 1, 15);
    if (seconds == m_addedSeconds)
        return;
    m_addedSeconds = seconds;
    dismissConfirm();
    refreshChoices();
}

void Backend::setPrompt(const QString &prompt) {
    if (prompt == m_prompt)
        return;
    m_prompt = prompt;
    emit promptChanged();
}

void Backend::setDropAudio(bool drop) {
    if (drop == m_dropAudio)
        return;
    m_dropAudio = drop;
    emit dropAudioChanged();
}

void Backend::setError(const QString &code, const QString &detail) {
    if (code == m_errorCode && detail == m_errorDetail)
        return;
    m_errorCode = code;
    m_errorDetail = detail;
    emit errorChanged();
}

void Backend::setStatus(const QString &code) {
    if (code == m_statusCode)
        return;
    m_statusCode = code;
    emit statusChanged();
}

void Backend::retranslate() {
    emit errorChanged();
    emit statusChanged();
}

QString Backend::describe(const QString &code, const QString &detail) const {
    if (code.isEmpty())
        return {};
    if (code == QLatin1String("detail"))
        return detail;
    if (code == QLatin1String("name"))
        return tr("Enter a project name.");
    if (code == QLatin1String("exists"))
        return tr("A project with that name already exists.");
    if (code == QLatin1String("create"))
        return tr("Could not create the project folder.");
    if (code == QLatin1String("read"))
        return tr("Could not read that project.");
    if (code == QLatin1String("save"))
        return tr("Could not save the project.");
    if (code == QLatin1String("ffmpeg"))
        return tr("ffmpeg is not installed.");
    if (code == QLatin1String("key"))
        return tr("Set an API key first.");
    if (code == QLatin1String("prompt"))
        return tr("Describe what happens next.");
    if (code == QLatin1String("need-start"))
        return tr("Choose a starting still first.");
    if (code == QLatin1String("need-end"))
        return tr("Choose an ending still first.");
    if (code == QLatin1String("range"))
        return tr("Extension adds 2 to 10 seconds.");
    if (code == QLatin1String("short"))
        return tr("The movie needs at least 2 seconds before it can be extended.");
    if (code == QLatin1String("clip-length"))
        return tr("That clip must be between 2 and 15 seconds.");
    if (code == QLatin1String("no-picture"))
        return tr("That file has no picture.");
    if (code == QLatin1String("timeout"))
        return tr("The request timed out.");
    if (code == QLatin1String("http"))
        return tr("The request failed: %1").arg(detail);
    if (code == QLatin1String("moderation"))
        return tr("Grok declined the request.");
    if (code == QLatin1String("download"))
        return tr("The download failed.");
    if (code == QLatin1String("media"))
        return tr("The clip could not be prepared.");
    if (code == QLatin1String("export"))
        return tr("Could not export the movie.");
    if (code == QLatin1String("empty"))
        return tr("Nothing to export yet.");
    if (code == QLatin1String("soundtrack"))
        return tr("The soundtrack could not be read.");
    if (code == QLatin1String("key-save"))
        return tr("Could not save the API key.");
    if (code == QLatin1String("busy"))
        return tr("A generation is already running.");
    if (code == QLatin1String("pick-start"))
        return tr("Choose the starting still");
    if (code == QLatin1String("pick-end"))
        return tr("Choose the ending still");
    if (code == QLatin1String("preparing"))
        return tr("Preparing the clip…");
    if (code == QLatin1String("generating"))
        return tr("Generating…");
    if (code == QLatin1String("ready"))
        return tr("Added to the movie.");
    if (code == QLatin1String("replaced"))
        return tr("Segment replaced.");
    return detail.isEmpty() ? code : detail;
}

void Backend::refreshChoices() {
    QuoteContext context;
    context.tier = m_project ? m_project->tier() : ResolutionTier::P720;
    context.addedSeconds = m_addedSeconds;
    context.hasMaster = hasPrior();
    context.masterSeconds = priorSeconds();
    m_choices.clear();
    for (const Quote &quote : quotesFor(context)) {
        // A choice also waits for the stills it is made from.
        bool available = quote.available;
        QString reason = quote.reason;
        if (available && m_project && quote.id != QLatin1String("extend")) {
            if (!context.hasMaster && m_startSource.isEmpty()) {
                available = false;
                reason = QStringLiteral("need-start");
            } else if (quote.id == QLatin1String("span") && m_endSource.isEmpty()) {
                available = false;
                reason = QStringLiteral("need-end");
            }
        }
        m_choices << QVariantMap{{"id", quote.id},
                                 {"model", quote.model},
                                 {"available", available},
                                 {"reason", reason},
                                 {"estimateUsd", quote.estimateUsd},
                                 {"scales", quote.scales},
                                 {"addedSeconds", quote.addedSeconds}};
    }
    emit choicesChanged();
}

double Backend::priorSeconds() const {
    if (!m_project)
        return 0;
    if (!redoing())
        return m_project->duration();
    double seconds = 0;
    for (int i = 0; i < m_selected; ++i)
        seconds += m_project->segments().at(i).addedSeconds;
    return seconds;
}

void Backend::pickChoice(const QString &id) {
    if (busy() || id == m_choiceId)
        return;
    m_choiceId = id;
    emit projectChanged();
}

void Backend::generate() {
    choose(m_choiceId.isEmpty() ? QStringLiteral("image-1.5") : m_choiceId);
}

void Backend::selectSegment(int index) {
    if (!m_project || busy() || index < 0 || index >= m_project->segments().size())
        return;
    const Segment &segment = m_project->segments().at(index);
    m_selected = index;
    m_choiceId = segment.mode == QLatin1String("extend") ? QStringLiteral("extend")
                 : segment.mode == QLatin1String("span") ? QStringLiteral("span")
                 : segment.model.endsWith(QLatin1String("-1.5-lite")) ? QStringLiteral("image-lite")
                 : segment.model.endsWith(QLatin1String("-1.5")) ? QStringLiteral("image-1.5")
                                                                  : QStringLiteral("image");
    m_addedSeconds = std::clamp(int(std::lround(segment.addedSeconds)), 1, 15);
    m_dropAudio = segment.dropAudio;
    emit dropAudioChanged();
    // Its stills come back too. A segment made before they were kept has none.
    const QString start = m_project->absolute(segment.startStill);
    const QString end = m_project->absolute(segment.endStill);
    m_startSource = QFile::exists(start) ? start : QString();
    m_endSource = QFile::exists(end) ? end : QString();
    if (index > 0) {
        QString frameError;
        QDir().mkpath(m_project->directory() + QStringLiteral("/.tmp"));
        m_media.extractLastFrame(m_project->absolute(m_project->segments().at(index - 1).video),
                                 m_project->directory() + QStringLiteral("/.tmp/prior-last.png"), &frameError);
    }
    setPrompt(segment.prompt);
    setError({});
    setStatus({});
    dismissConfirm();
    publish();
}

void Backend::newSegment() {
    if (busy())
        return;
    m_selected = -1;
    m_startSource.clear();
    m_endSource.clear();
    m_choiceId.clear();
    m_addedSeconds = 6;
    m_dropAudio = false;
    emit dropAudioChanged();
    setPrompt({});
    setError({});
    setStatus({});
    dismissConfirm();
    publish();
}

// A segment that is no longer there cannot be made again.
void Backend::dropSelection() {
    if (m_selected >= 0 && !redoing())
        m_selected = -1;
}

void Backend::publish() {
    dropSelection();
    refreshChoices();
    emit projectChanged();
}

QString Backend::readKey() const {
    // The environment wins so a shell can pass a key without writing the file.
    // Neither path is logged or copied into the project.
    const QString fromEnv = qEnvironmentVariable("XAI_API_KEY").trimmed();
    if (!fromEnv.isEmpty())
        return fromEnv;
    QFile file(m_keyFile);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll()).trimmed();
}

bool Backend::createProject(const QString &name, const QString &resolution) {
    if (busy()) {
        setError(QStringLiteral("busy"));
        return false;
    }
    const QString clean = cleanName(name);
    if (clean.isEmpty()) {
        setError(QStringLiteral("name"));
        return false;
    }
    const QString directory = moviesFolder() + QLatin1Char('/') + clean;
    Project project;
    QString error;
    if (!project.create(directory, tierFromName(resolution), &error)) {
        setError(error == QLatin1String("exists") ? QStringLiteral("exists") : QStringLiteral("create"));
        return false;
    }
    m_project = project;
    m_selected = -1;
    m_startSource.clear();
    m_endSource.clear();
    clearPreview();
    refreshPreview();
    setError({});
    setStatus({});
    publish();
    return true;
}

void Backend::openProject() {
    if (!busy())
        m_picker->pick(FilePicker::ProjectDirectory);
}

bool Backend::loadProject(const QString &directory) {
    Project project;
    QString error;
    if (!project.load(directory, &error)) {
        setError(QStringLiteral("read"));
        return false;
    }
    m_project = project;
    m_selected = -1;
    m_startSource.clear();
    m_endSource.clear();
    clearPreview();
    refreshPreview();
    setError({});
    publish();
    return true;
}

void Backend::choose(const QString &id) {
    if (!m_project || busy())
        return;
    if (m_prompt.trimmed().isEmpty()) {
        setError(QStringLiteral("prompt"));
        return;
    }
    if (m_media.ffmpegPath().isEmpty()) {
        setError(QStringLiteral("ffmpeg"));
        return;
    }
    if (readKey().isEmpty()) {
        setError(QStringLiteral("key"));
        return;
    }
    QVariantMap quote;
    for (const QVariant &value : m_choices) {
        if (value.toMap().value("id").toString() == id)
            quote = value.toMap();
    }
    if (quote.isEmpty())
        return;
    if (!quote.value("available").toBool()) {
        setError(quote.value("reason").toString());
        return;
    }
    m_choiceId = id;
    m_inputPath.clear();
    m_endPath.clear();
    m_startFrameUrl.clear();
    m_endFrameUrl.clear();
    m_skipSeconds = 0;
    emit projectChanged();
    const bool hasMaster = hasPrior();
    if (id == QLatin1String("extend") && !hasMaster) {
        m_picker->pick(FilePicker::SeedClip);
        return;
    }
    // The stills were chosen in the fields; a choice without them is not available.
    if (id != QLatin1String("extend") && !hasMaster)
        m_inputPath = m_startSource;
    prepareCurrent();
}

void Backend::clearPick() {
    if (m_statusCode == QLatin1String("pick-start") || m_statusCode == QLatin1String("pick-end"))
        setStatus({});
}

QString Backend::startStillUrl() const {
    if (!m_project)
        return {};
    if (redoing() && m_selected > 0)
        return frameUrl(m_project->directory() + QStringLiteral("/.tmp/prior-last.png"));
    if (hasPrior())
        return frameUrl(m_project->directory() + QStringLiteral("/last.png"));
    return frameUrl(m_startSource);
}

QString Backend::endStillUrl() const {
    return m_project ? frameUrl(m_endSource) : QString();
}

void Backend::pickStartStill() {
    if (!m_project || busy() || hasPrior())
        return;
    setStatus(QStringLiteral("pick-start"));
    m_picker->pick(FilePicker::Still);
}

void Backend::pickEndStill() {
    if (!m_project || busy())
        return;
    setStatus(QStringLiteral("pick-end"));
    m_picker->pick(FilePicker::EndStill);
}

void Backend::setStartStill(const QString &path) {
    if (!m_project || busy())
        return;
    clearPick();
    if (!path.isEmpty() && !m_media.probe(path).ok) {
        setError(QStringLiteral("no-picture"));
        return;
    }
    m_startSource = path;
    setError({});
    dismissConfirm();
    publish();
}

void Backend::setEndStill(const QString &path) {
    if (!m_project || busy())
        return;
    clearPick();
    if (!path.isEmpty() && !m_media.probe(path).ok) {
        setError(QStringLiteral("no-picture"));
        return;
    }
    m_endSource = path;
    setError({});
    dismissConfirm();
    publish();
}

void Backend::clearStartStill() {
    setStartStill({});
}

void Backend::clearEndStill() {
    setEndStill({});
}

// A still the segment was made from, as a path inside the project: copied
// into stills/ unless it is one that is kept there already.
QString Backend::keepStill(const QString &path) const {
    if (!m_project || path.isEmpty() || !QFile::exists(path))
        return {};
    const QString directory = m_project->directory();
    const QString folder = directory + QStringLiteral("/stills/");
    if (path.startsWith(folder))
        return path.mid(directory.size() + 1);
    QDir().mkpath(folder);
    const QString name = QString::number(QDateTime::currentMSecsSinceEpoch()) + QLatin1Char('-') + QFileInfo(path).fileName();
    return QFile::copy(path, folder + name) ? QStringLiteral("stills/") + name : QString();
}

void Backend::onPickCancelled(int kind) {
    if (kind != FilePicker::Still && kind != FilePicker::EndStill && kind != FilePicker::SeedClip)
        return;
    clearPick();
}

void Backend::onPicked(int kind, const QUrl &url) {
    const QString path = url.toLocalFile();
    if (path.isEmpty())
        return;
    if (kind == FilePicker::Soundtrack) {
        appendSoundtrackFile(path);
        return;
    }
    if (kind == FilePicker::ProjectDirectory) {
        loadProject(path);
        return;
    }
    if (kind == FilePicker::ExportFile) {
        exportTo(path);
        return;
    }
    if (kind == FilePicker::EndStill) {
        setEndStill(path);
        return;
    }
    if (kind == FilePicker::Still) {
        setStartStill(path);
        return;
    }
    // The clip an extension starts from, picked as the generation begins.
    m_inputPath = path;
    prepareCurrent();
}

void Backend::prepareCurrent() {
    if (!m_project)
        return;
    beginJob();
    setStatus(QStringLiteral("preparing"));
    const QString choice = m_choiceId;
    const QString input = m_inputPath;
    const QString endSource = m_endSource;
    const bool hasMaster = hasPrior();
    const QString master = m_project->masterPath();
    // A segment made again starts from the movie as it is ahead of it.
    QStringList priorVideos;
    if (redoing()) {
        for (int i = 0; i < m_selected; ++i)
            priorVideos << m_project->absolute(m_project->segments().at(i).video);
    }
    const QString directory = m_project->directory();
    const int frameW = m_project->width();
    const int frameH = m_project->height();
    const ResolutionTier tier = m_project->tier();
    QDir().mkpath(directory + QStringLiteral("/.tmp"));

    (void)QtConcurrent::run([this, choice, input, endSource, hasMaster, master, priorVideos, directory, frameW, frameH, tier] {
        Media media;
        QString error;
        QString prepared = directory + QStringLiteral("/.tmp/input");
        QString endPrepared;
        int width = frameW;
        int height = frameH;
        double skip = 0;
        double sourceSeconds = 0;
        bool ok = true;
        QString code;
        QString base = master;
        if (!priorVideos.isEmpty()) {
            base = directory + QStringLiteral("/.tmp/prior.mp4");
            ok = media.concatVideo(priorVideos, base, &error);
            if (!ok)
                code = QStringLiteral("media");
        }
        if (!ok) {
            // The movie ahead of the segment could not be joined.
        } else if (choice == QLatin1String("extend") && !hasMaster) {
            const MediaInfo info = media.probe(input);
            if (!info.ok) {
                ok = false;
                code = QStringLiteral("no-picture");
            } else if (info.duration < 1.95 || info.duration > 15.05) {
                ok = false;
                code = QStringLiteral("clip-length");
            } else {
                if (width == 0) {
                    const FrameSize frame = projectFrame(tier, info.width, info.height);
                    width = frame.width;
                    height = frame.height;
                }
                prepared += QStringLiteral(".mp4");
                ok = media.fitFrame(input, prepared, width, height, &error);
                const MediaInfo fitted = ok ? media.probe(prepared) : MediaInfo{};
                sourceSeconds = fitted.duration;
                skip = fitted.duration;
                if (!ok || sourceSeconds <= 0)
                    code = QStringLiteral("media");
                ok = ok && sourceSeconds > 0;
            }
        } else if (choice == QLatin1String("extend")) {
            prepared += QStringLiteral(".mp4");
            ok = media.extractTail(base, 2, prepared, &error);
            const MediaInfo tail = ok ? media.probe(prepared) : MediaInfo{};
            sourceSeconds = tail.duration;
            skip = tail.duration;
            if (!ok || sourceSeconds <= 0)
                code = QStringLiteral("media");
            ok = ok && sourceSeconds > 0;
        } else if (choice == QLatin1String("span")) {
            // Both stills are fitted to one frame so the pinned end matches the start.
            auto fitEnd = [&] {
                endPrepared = directory + QStringLiteral("/.tmp/span-end.png");
                if (!media.probe(endSource).ok) {
                    ok = false;
                    code = QStringLiteral("no-picture");
                    return;
                }
                ok = media.convertImage(endSource, endPrepared, width, height, &error);
                if (!ok)
                    code = QStringLiteral("media");
            };
            if (!hasMaster) {
                const MediaInfo info = media.probe(input);
                if (!info.ok) {
                    ok = false;
                    code = QStringLiteral("no-picture");
                } else {
                    if (width == 0) {
                        const FrameSize frame = projectFrame(tier, info.width, info.height);
                        width = frame.width;
                        height = frame.height;
                    }
                    prepared += QStringLiteral(".png");
                    ok = media.convertImage(input, prepared, width, height, &error);
                    if (!ok)
                        code = QStringLiteral("media");
                    else
                        fitEnd();
                }
            } else {
                prepared += QStringLiteral(".png");
                ok = media.extractLastFrame(base, prepared, &error);
                if (!ok)
                    code = QStringLiteral("media");
                else
                    fitEnd();
            }
        } else if (!hasMaster) {
            const MediaInfo info = media.probe(input);
            if (!info.ok) {
                ok = false;
                code = QStringLiteral("no-picture");
            } else {
                if (width == 0) {
                    const FrameSize frame = projectFrame(tier, info.width, info.height);
                    width = frame.width;
                    height = frame.height;
                }
                prepared += QStringLiteral(".png");
                ok = media.convertImage(input, prepared, width, height, &error);
                if (!ok)
                    code = QStringLiteral("media");
            }
        } else {
            prepared += QStringLiteral(".png");
            ok = media.extractLastFrame(base, prepared, &error);
            if (!ok)
                code = QStringLiteral("media");
        }
        QMetaObject::invokeMethod(
            this,
            [this, ok, code, width, height, sourceSeconds, skip, prepared, endPrepared] {
                m_inputPath = prepared;
                m_endPath = ok ? endPrepared : QString();
                m_startFrameUrl = ok ? frameUrl(prepared) : QString();
                m_endFrameUrl = ok && !endPrepared.isEmpty() ? frameUrl(endPrepared) : QString();
                m_skipSeconds = skip;
                m_sourceSeconds = sourceSeconds;
                finishPrepare(ok, code, width, height);
            },
            Qt::QueuedConnection);
    });
}

void Backend::finishPrepare(bool ok, const QString &errorCode, int width, int height) {
    endJob();
    setStatus({});
    if (!ok || !m_project) {
        setError(errorCode.isEmpty() ? QStringLiteral("media") : errorCode);
        return;
    }
    if (m_project->width() == 0 && width > 0) {
        m_project->setFrame(width, height);
        QString error;
        m_project->save(&error);
        publish();
    }
    QVariantMap quote;
    for (const QVariant &value : m_choices)
        if (value.toMap().value("id").toString() == m_choiceId)
            quote = value.toMap();
    double usd = quote.value("estimateUsd").toDouble();
    if (m_choiceId == QLatin1String("extend") && m_sourceSeconds > 2.05)
        usd += (m_sourceSeconds - 2.0) * 0.01;
    // A segment made again gives its old seconds back first.
    const double others = m_project->duration() - (redoing() ? m_project->segments().at(m_selected).addedSeconds : 0);
    const AudioOverrun overrun = soundtrackOverrun(others, m_addedSeconds, m_project->soundtrackDuration());
    m_confirmModel = quote.value("model").toString();
    m_confirmSeconds = m_addedSeconds;
    m_confirmUsd = usd;
    m_confirmPast = overrun.active ? overrun.pastSeconds : 0;
    m_confirmScales = quote.value("scales").toBool();
    m_confirmSpan = m_choiceId == QLatin1String("span");
    m_confirmOpen = true;
    setError({});
    emit confirmChanged();
}

void Backend::acceptConfirm() {
    if (!m_confirmOpen || !m_project || busy())
        return;
    m_confirmOpen = false;
    emit confirmChanged();
    beginJob();
    setStatus(QStringLiteral("generating"));
    const QString apiKey = readKey();
    const QString model = m_confirmModel;
    const bool extend = m_choiceId == QLatin1String("extend");
    QString resolution = QStringLiteral("720p");
    for (const QVariant &value : m_choices) {
        const QVariantMap map = value.toMap();
        if (map.value("id").toString() == m_choiceId)
            resolution = tierName(m_project->tier());
    }
    // The quote knows the API resolution. Recompute it the same way quotesFor does.
    for (const Quote &quote : quotesFor(QuoteContext{m_project->tier(), m_addedSeconds, hasPrior(), priorSeconds()})) {
        if (quote.id == m_choiceId)
            resolution = quote.apiResolution;
    }
    const int seconds = m_addedSeconds;
    const QString prompt = m_prompt.trimmed();
    const bool dropAudio = m_dropAudio;
    const QString input = m_inputPath;
    const QString end = m_endPath;
    const double skip = m_skipSeconds;
    const QString directory = m_project->directory();
    // The clip gets a file name no segment has, so one made again never
    // writes over the one it replaces.
    int index = m_project->segments().size();
    while (QFile::exists(directory + QStringLiteral("/segments/%1.mp4").arg(index, 3, 10, QLatin1Char('0'))))
        ++index;
    const int width = m_project->width();
    const int height = m_project->height();
    (void)QtConcurrent::run([this, apiKey, model, extend, resolution, seconds, prompt, dropAudio, input, end, skip, directory,
                             index, width, height] {
        const GenOutcome outcome =
            generateClip(apiKey, model, extend, resolution, seconds, prompt, dropAudio, input, end, skip, directory, index,
                         width, height);
        QMetaObject::invokeMethod(
            this,
            [this, outcome] {
                finishGeneration(outcome.ok, outcome.errorCode, outcome.detail, outcome.actualUsd, outcome.addedSeconds,
                                 outcome.video, outcome.audio);
            },
            Qt::QueuedConnection);
    });
}

void Backend::dismissConfirm() {
    if (!m_confirmOpen)
        return;
    m_confirmOpen = false;
    emit confirmChanged();
}

void Backend::finishGeneration(bool ok, const QString &errorCode, const QString &detail, double actualUsd,
                               double addedSeconds, const QString &video, const QString &audio) {
    endJob();
    if (!ok || !m_project) {
        setStatus({});
        setError(errorCode.isEmpty() ? QStringLiteral("media") : errorCode, detail);
        return;
    }
    Segment segment;
    segment.mode = m_choiceId == QLatin1String("extend") ? QStringLiteral("extend")
                   : m_choiceId == QLatin1String("span") ? QStringLiteral("span")
                                                         : QStringLiteral("image");
    // The stills it was made from stay with it, for making it again.
    if (segment.mode != QLatin1String("extend") && !hasPrior())
        segment.startStill = keepStill(m_startSource);
    if (segment.mode == QLatin1String("span"))
        segment.endStill = keepStill(m_endSource);
    segment.model = m_confirmModel;
    segment.prompt = m_prompt.trimmed();
    segment.addedSeconds = addedSeconds;
    segment.dropAudio = m_dropAudio || audio.isEmpty();
    segment.estimateUsd = m_confirmUsd;
    segment.actualUsd = actualUsd;
    segment.video = video;
    segment.audio = audio;
    QString error;
    if (redoing()) {
        const int index = m_selected;
        const Segment old = m_project->segments().at(index);
        m_project->replaceSegment(index, segment);
        if (!rebuild(&error) || !m_project->save(&error)) {
            m_project->replaceSegment(index, old);
            rebuild(&error);
            setStatus({});
            setError(QStringLiteral("save"));
            publish();
            return;
        }
        // The clip it replaces was paid for; it is set aside, not deleted.
        const QString directory = m_project->directory();
        QDir().mkpath(directory + QStringLiteral("/replaced"));
        for (const QString &file : {old.video, old.audio}) {
            if (file.isEmpty() || file == segment.video || file == segment.audio)
                continue;
            const QString stamp = QString::number(QDateTime::currentMSecsSinceEpoch());
            QFile::rename(directory + QLatin1Char('/') + file,
                          directory + QStringLiteral("/replaced/") + stamp + QLatin1Char('-') + QFileInfo(file).fileName());
        }
        m_startSource = m_project->absolute(segment.startStill);
        m_endSource = m_project->absolute(segment.endStill);
        refreshPreview();
        setError({});
        setStatus(QStringLiteral("replaced"));
        publish();
        return;
    }
    m_project->addSegment(segment);
    if (!rebuild(&error) || !m_project->save(&error)) {
        m_project->undo();
        setStatus({});
        setError(QStringLiteral("save"));
        publish();
        return;
    }
    // The next segment starts on this one's last frame and picks its own end.
    m_startSource.clear();
    m_endSource.clear();
    refreshPreview();
    setError({});
    setStatus(QStringLiteral("ready"));
    publish();
}

bool Backend::rebuild(QString *error) {
    if (!m_project)
        return false;
    QStringList videos;
    QStringList audios;
    bool anyAudio = false;
    const QString scratch = m_project->directory() + QStringLiteral("/.tmp");
    QDir().mkpath(scratch);
    int index = 0;
    for (const Segment &segment : m_project->segments()) {
        videos << m_project->absolute(segment.video);
        if (!segment.audio.isEmpty() && QFile::exists(m_project->absolute(segment.audio))) {
            audios << m_project->absolute(segment.audio);
            anyAudio = true;
        } else {
            const QString silence = scratch + QStringLiteral("/silence-%1.m4a").arg(index);
            if (!m_media.writeSilence(silence, std::max(0.1, segment.addedSeconds), error))
                return false;
            audios << silence;
        }
        ++index;
    }
    const QString master = m_project->masterPath();
    if (videos.isEmpty()) {
        QFile::remove(master);
        QFile::remove(m_project->directory() + QStringLiteral("/master-audio.m4a"));
        QFile::remove(m_project->directory() + QStringLiteral("/last.png"));
        m_project->setDuration(0);
        return true;
    }
    const QString part = scratch + QStringLiteral("/master.mp4");
    if (!m_media.concatVideo(videos, part, error))
        return false;
    QFile::remove(master);
    if (!QFile::rename(part, master)) {
        if (error)
            *error = QStringLiteral("rename");
        return false;
    }
    const MediaInfo info = m_media.probe(master);
    if (info.ok)
        m_project->setDuration(info.duration);
    const QString audioPath = m_project->directory() + QStringLiteral("/master-audio.m4a");
    if (anyAudio) {
        const QString audioPart = scratch + QStringLiteral("/master-audio.m4a");
        if (!m_media.concatAudio(audios, audioPart, error))
            return false;
        QFile::remove(audioPath);
        QFile::rename(audioPart, audioPath);
    } else {
        QFile::remove(audioPath);
    }
    m_media.extractLastFrame(master, m_project->directory() + QStringLiteral("/last.png"), error);
    return true;
}

void Backend::undo() {
    if (!canUndo())
        return;
    m_project->undo();
    QString error;
    if (!rebuild(&error) || !m_project->save(&error))
        setError(QStringLiteral("save"));
    refreshPreview();
    publish();
}

void Backend::redo() {
    if (!canRedo())
        return;
    m_project->redo();
    QString error;
    if (!rebuild(&error) || !m_project->save(&error))
        setError(QStringLiteral("save"));
    refreshPreview();
    publish();
}

void Backend::pickSoundtrack() {
    if (m_project && !busy())
        m_picker->pick(FilePicker::Soundtrack);
}

void Backend::appendSoundtrackFile(const QString &path) {
    if (!m_project || busy())
        return;
    beginJob();
    const QString directory = m_project->directory();
    const QVector<SoundtrackPart> existing = m_project->soundtrackParts();
    (void)QtConcurrent::run([this, path, directory, existing] {
        QString error;
        const QString suffix = QFileInfo(path).suffix().toLower();
        QVector<SoundtrackPart> parts = existing;
        QString mix;
        bool staged = false;
        bool ok = suffix == QLatin1String("mp3") || suffix == QLatin1String("m4a");
        QString copied;
        if (ok) {
            Media media;
            const double seconds = media.duration(path, &error);
            ok = seconds > 0;
            if (ok) {
                QDir().mkpath(directory + QStringLiteral("/audio"));
                QString relative;
                for (int i = 1; i < 10000; ++i) {
                    const QString candidate =
                        QStringLiteral("audio/%1.%2").arg(i, 3, 10, QLatin1Char('0')).arg(suffix);
                    if (!QFile::exists(directory + QLatin1Char('/') + candidate)) {
                        relative = candidate;
                        break;
                    }
                }
                copied = relative.isEmpty() ? QString() : relativeCopy(path, directory, relative, &error);
                ok = !copied.isEmpty();
                if (ok) {
                    SoundtrackPart part;
                    part.file = copied;
                    part.name = QFileInfo(path).fileName();
                    part.seconds = seconds;
                    parts.append(part);
                    ok = mixSoundtrack(directory, parts, &mix, &staged, &error);
                    if (!ok)
                        removeProjectFile(directory, copied);
                }
            }
        }
        QMetaObject::invokeMethod(
            this,
            [this, ok, parts, mix, staged, copied] {
                endJob();
                if (!ok || !m_project) {
                    setError(QStringLiteral("soundtrack"));
                    return;
                }
                if (!commitSoundtrack(parts, mix, staged))
                    removeProjectFile(m_project->directory(), copied);
            },
            Qt::QueuedConnection);
    });
}

void Backend::addSilence(int afterIndex, double seconds) {
    if (!m_project || busy())
        return;
    seconds = std::clamp(seconds, 0.5, 60.0);
    QVector<SoundtrackPart> parts = m_project->soundtrackParts();
    SoundtrackPart gap;
    gap.silence = true;
    gap.seconds = seconds;
    const int at = afterIndex + 1;
    if (afterIndex < 0 || at > parts.size())
        parts.append(gap);
    else
        parts.insert(at, gap);
    beginJob();
    const QString directory = m_project->directory();
    (void)QtConcurrent::run([this, parts, directory] {
        QString mix;
        bool staged = false;
        QString error;
        const bool ok = mixSoundtrack(directory, parts, &mix, &staged, &error);
        QMetaObject::invokeMethod(
            this,
            [this, ok, parts, mix, staged] {
                endJob();
                if (!ok || !m_project) {
                    setError(QStringLiteral("soundtrack"));
                    return;
                }
                commitSoundtrack(parts, mix, staged);
            },
            Qt::QueuedConnection);
    });
}

void Backend::removeSoundtrackPart(int index) {
    if (!m_project || busy())
        return;
    QVector<SoundtrackPart> parts = m_project->soundtrackParts();
    if (index < 0 || index >= parts.size())
        return;
    const SoundtrackPart removed = parts.takeAt(index);
    const QString directory = m_project->directory();
    if (parts.isEmpty()) {
        const QVector<SoundtrackPart> previous = m_project->soundtrackParts();
        const QString previousMix = m_project->soundtrack();
        m_project->clearSoundtrack();
        QString error;
        if (!m_project->save(&error)) {
            m_project->setSoundtrackParts(previous, previousMix);
            setError(QStringLiteral("save"));
            publish();
            return;
        }
        for (const SoundtrackPart &part : previous)
            removeProjectFile(directory, part.file);
        removeProjectFile(directory, previousMix);
        removeProjectFile(directory, QStringLiteral("soundtrack-mix.m4a"));
        setError({});
        publish();
        return;
    }
    beginJob();
    (void)QtConcurrent::run([this, parts, directory, removed] {
        QString mix;
        bool staged = false;
        QString error;
        const bool ok = mixSoundtrack(directory, parts, &mix, &staged, &error);
        QMetaObject::invokeMethod(
            this,
            [this, ok, parts, mix, staged, removed] {
                endJob();
                if (!ok || !m_project) {
                    setError(QStringLiteral("soundtrack"));
                    return;
                }
                if (!commitSoundtrack(parts, mix, staged))
                    return;
                bool used = false;
                for (const SoundtrackPart &part : m_project->soundtrackParts()) {
                    if (!part.file.isEmpty() && part.file == removed.file)
                        used = true;
                }
                if (!used)
                    removeProjectFile(m_project->directory(), removed.file);
            },
            Qt::QueuedConnection);
    });
}

bool Backend::commitSoundtrack(const QVector<SoundtrackPart> &parts, const QString &mixRelative, bool staged) {
    if (!m_project)
        return false;
    const QString directory = m_project->directory();
    const QString mixPath = directory + QStringLiteral("/soundtrack-mix.m4a");
    const QString stagedPath = directory + QStringLiteral("/.tmp/soundtrack-mix.m4a");
    const QString backup = mixPath + QStringLiteral(".bak");
    bool swapped = false;
    if (staged) {
        QFile::remove(backup);
        const bool had = QFile::exists(mixPath);
        if (had && !QFile::rename(mixPath, backup)) {
            QFile::remove(stagedPath);
            setError(QStringLiteral("soundtrack"));
            return false;
        }
        if (!QFile::rename(stagedPath, mixPath)) {
            if (had)
                QFile::rename(backup, mixPath);
            QFile::remove(stagedPath);
            setError(QStringLiteral("soundtrack"));
            return false;
        }
        swapped = true;
    }
    const QVector<SoundtrackPart> previous = m_project->soundtrackParts();
    const QString previousMix = m_project->soundtrack();
    m_project->setSoundtrackParts(parts, mixRelative);
    QString error;
    if (!m_project->save(&error)) {
        m_project->setSoundtrackParts(previous, previousMix);
        if (swapped) {
            QFile::remove(mixPath);
            if (QFile::exists(backup))
                QFile::rename(backup, mixPath);
        }
        setError(QStringLiteral("save"));
        publish();
        return false;
    }
    if (swapped)
        QFile::remove(backup);
    else if (mixRelative != QStringLiteral("soundtrack-mix.m4a"))
        QFile::remove(mixPath);
    setError({});
    refreshPreview();
    publish();
    return true;
}

void Backend::clearSoundtrack() {
    if (!m_project || busy())
        return;
    const QString directory = m_project->directory();
    const QVector<SoundtrackPart> previous = m_project->soundtrackParts();
    const QString previousMix = m_project->soundtrack();
    m_project->clearSoundtrack();
    QString error;
    if (!m_project->save(&error)) {
        m_project->setSoundtrackParts(previous, previousMix);
        setError(QStringLiteral("save"));
        publish();
        return;
    }
    for (const SoundtrackPart &part : previous)
        removeProjectFile(directory, part.file);
    removeProjectFile(directory, previousMix);
    removeProjectFile(directory, QStringLiteral("soundtrack-mix.m4a"));
    setError({});
    refreshPreview();
    publish();
}

void Backend::exportMovie() {
    if (!m_project || busy())
        return;
    if (m_project->segments().isEmpty()) {
        setError(QStringLiteral("empty"));
        return;
    }
    const QUrl suggested = QUrl::fromLocalFile(moviesFolder() + QLatin1Char('/') + projectName() + QStringLiteral(".mp4"));
    m_picker->pick(FilePicker::ExportFile, suggested);
}

void Backend::exportTo(const QString &path) {
    if (!m_project || m_project->segments().isEmpty() || busy()) {
        setError(QStringLiteral("empty"));
        return;
    }
    QString target = path;
    if (!target.endsWith(QLatin1String(".mp4"), Qt::CaseInsensitive))
        target += QStringLiteral(".mp4");
    const QString master = m_project->masterPath();
    const QString soundtrack = m_project->soundtrack().isEmpty() ? QString() : m_project->absolute(m_project->soundtrack());
    const QString segmentAudio = m_project->directory() + QStringLiteral("/master-audio.m4a");
    beginJob();
    (void)QtConcurrent::run([this, target, master, soundtrack, segmentAudio] {
        const QString part = target + QStringLiteral(".part");
        bool ok = writeMovie(master, soundtrack, segmentAudio, part);
        if (ok && ::rename(part.toUtf8().constData(), target.toUtf8().constData()) != 0)
            ok = false;
        if (!ok)
            QFile::remove(part);
        QMetaObject::invokeMethod(
            this,
            [this, ok] {
                endJob();
                if (!ok) {
                    setError(QStringLiteral("export"));
                    return;
                }
                setError({});
                setStatus(QStringLiteral("ready"));
            },
            Qt::QueuedConnection);
    });
}

bool Backend::setApiKey(const QString &key) {
    const QString trimmed = key.trimmed();
    QDir().mkpath(QFileInfo(m_keyFile).absolutePath());
    QSaveFile file(m_keyFile);
    file.setDirectWriteFallback(false);
    if (trimmed.isEmpty() || !file.open(QIODevice::WriteOnly) || file.write(trimmed.toUtf8()) < 0 || !file.commit()) {
        setError(QStringLiteral("key-save"));
        return false;
    }
    QFile::setPermissions(m_keyFile, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    m_hasApiKey = true;
    emit apiKeyChanged();
    setError({});
    return true;
}

void Backend::presentSpanConfirm(const QString &startPath, const QString &endPath) {
    m_confirmModel = QStringLiteral("grok-imagine-video-1.5");
    m_confirmSeconds = 6;
    m_confirmUsd = 0.86;
    m_confirmPast = 0;
    m_confirmScales = false;
    m_confirmSpan = true;
    m_startFrameUrl = frameUrl(startPath);
    m_endFrameUrl = frameUrl(endPath);
    m_confirmOpen = true;
    emit confirmChanged();
}

void Backend::setPreviewBuilding(bool building) {
    if (m_previewBuilding == building)
        return;
    m_previewBuilding = building;
    emit busyChanged();
    // Undo and redo wait for the preview too.
    emit projectChanged();
}

void Backend::clearPreview() {
    ++m_previewJob;
    setPreviewBuilding(false);
    m_playWhenReady = false;
    if (m_previewUrl.isEmpty())
        return;
    m_previewUrl.clear();
    emit previewChanged();
}

// Writes preview.mp4 again, off the main thread, after anything that changes
// the movie: a segment or a soundtrack clip added or removed. The preview in
// the player stays until the new one is ready.
void Backend::refreshPreview() {
    if (!m_project || m_project->segments().isEmpty() || !QFile::exists(m_project->masterPath())
        || m_media.ffmpegPath().isEmpty()) {
        clearPreview();
        return;
    }
    const int job = ++m_previewJob;
    setPreviewBuilding(true);
    const QString directory = m_project->directory();
    const QString target = directory + QStringLiteral("/preview.mp4");
    QDir().mkpath(directory + QStringLiteral("/.tmp"));
    // Each job has its own file, so two never write the same one.
    const QString part = directory + QStringLiteral("/.tmp/preview-%1.mp4").arg(job);
    const QString master = m_project->masterPath();
    const QString soundtrack = m_project->soundtrack().isEmpty() ? QString() : m_project->absolute(m_project->soundtrack());
    const QString segmentAudio = directory + QStringLiteral("/master-audio.m4a");
    auto *watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, job, part, target] {
        const bool ok = watcher->result();
        watcher->deleteLater();
        if (job != m_previewJob) {
            QFile::remove(part);
            return;
        }
        setPreviewBuilding(false);
        const bool play = m_playWhenReady;
        m_playWhenReady = false;
        if (!ok || ::rename(part.toUtf8().constData(), target.toUtf8().constData()) != 0) {
            QFile::remove(part);
            if (!m_previewUrl.isEmpty()) {
                m_previewUrl.clear();
                emit previewChanged();
            }
            if (play)
                setError(QStringLiteral("export"));
            return;
        }
        m_previewUrl = QUrl::fromLocalFile(target).toString();
        ++m_previewRevision;
        emit previewChanged();
        if (play)
            emit replayPreview();
    });
    watcher->setFuture(QtConcurrent::run(
        [master, soundtrack, segmentAudio, part] { return writeMovie(master, soundtrack, segmentAudio, part); }));
}

// Plays the movie from the start. The preview is normally there already; when
// it is still being written, it plays as soon as it is ready.
void Backend::play() {
    if (!m_project || m_project->segments().isEmpty())
        return;
    if (m_previewBuilding) {
        m_playWhenReady = true;
        return;
    }
    if (m_previewUrl.isEmpty()) {
        refreshPreview();
        m_playWhenReady = m_previewBuilding;
        return;
    }
    emit replayPreview();
}

void Backend::loadDemo() {
    const QString root = QDir::tempPath() + QStringLiteral("/grok-movie-maker-demo");
    QDir(root).removeRecursively();
    const QString dir = root + QStringLiteral("/Paper boat");
    Project project;
    QString error;
    if (!project.create(dir, ResolutionTier::P720, &error))
        return;
    if (!m_media.writeColorClip(dir + QStringLiteral("/segments/000.mp4"), 1280, 720, 6, QStringLiteral("0x335577"), false,
                                &error))
        return;
    project.setFrame(1280, 720);
    Segment segment;
    segment.mode = QStringLiteral("image");
    segment.model = QStringLiteral("grok-imagine-video-1.5");
    segment.prompt = QStringLiteral("The paper boat reaches the lock and the gate begins to open");
    segment.addedSeconds = 6;
    segment.dropAudio = true;
    segment.estimateUsd = 0.85;
    segment.actualUsd = 0.85;
    segment.video = QStringLiteral("segments/000.mp4");
    project.addSegment(segment);
    m_media.extractLastFrame(project.absolute(segment.video), dir + QStringLiteral("/last.png"), &error);
    QFile::copy(project.absolute(segment.video), project.masterPath());
    project.save(&error);
    m_project = project;
    m_prompt = segment.prompt;
    publish();
    refreshPreview();
}

void Backend::beginJob() {
    if (!m_locker)
        m_locker = new QEventLoopLocker;
    if (!m_busy) {
        m_busy = true;
        emit busyChanged();
        emit projectChanged();
    }
}

void Backend::endJob() {
    delete m_locker;
    m_locker = nullptr;
    if (m_busy) {
        m_busy = false;
        emit busyChanged();
        emit projectChanged();
    }
}
