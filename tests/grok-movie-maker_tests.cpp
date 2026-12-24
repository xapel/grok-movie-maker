#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSignalSpy>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QScopedPointer>
#include <QStandardPaths>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "api.h"
#include "backend.h"
#include "media.h"
#include "pricing.h"
#include "project.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class GrokMovieMakerTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void quotesAt720ForSixSeconds() {
        QuoteContext context;
        context.tier = ResolutionTier::P720;
        context.addedSeconds = 6;
        context.hasMaster = true;
        context.masterSeconds = 8;
        const QList<Quote> quotes = quotesFor(context);
        QCOMPARE(quotes.size(), 5);
        QCOMPARE(quotes[0].id, QString("extend"));
        QVERIFY(quotes[0].available);
        QVERIFY(!quotes[0].scales);
        QCOMPARE(quotes[0].estimateUsd, 0.44);
        QCOMPARE(quotes[1].id, QString("image-1.5"));
        QCOMPARE(quotes[1].estimateUsd, 0.85);
        QCOMPARE(quotes[2].id, QString("span"));
        QCOMPARE(quotes[2].model, QString("grok-imagine-video-1.5"));
        QVERIFY(qAbs(quotes[2].estimateUsd - 0.86) < 0.0001);
        QVERIFY(!quotes[2].scales);
        QCOMPARE(quotes[2].apiResolution, QString("720p"));
        QCOMPARE(quotes[3].id, QString("image-lite"));
        QCOMPARE(quotes[3].estimateUsd, 0.18);
        QCOMPARE(quotes[4].id, QString("image"));
        QVERIFY(qAbs(quotes[4].estimateUsd - 0.422) < 0.0001);
    }

    void quotesAt1080ScaleTheModelsThatStopAt720() {
        QuoteContext context;
        context.tier = ResolutionTier::P1080;
        context.addedSeconds = 6;
        context.hasMaster = true;
        context.masterSeconds = 8;
        const QList<Quote> quotes = quotesFor(context);
        QVERIFY(quotes[0].scales);
        QCOMPARE(quotes[0].apiResolution, QString("720p"));
        QVERIFY(!quotes[1].scales);
        QCOMPARE(quotes[1].apiResolution, QString("1080p"));
        QCOMPARE(quotes[1].estimateUsd, 1.51);
        QVERIFY(quotes[2].scales);
        QCOMPARE(quotes[2].apiResolution, QString("720p"));
        QVERIFY(qAbs(quotes[2].estimateUsd - 0.86) < 0.0001);
        QVERIFY(quotes[3].scales == false);
        QCOMPARE(quotes[4].scales, true);
        QCOMPARE(quotes[4].apiResolution, QString("720p"));
    }

    void extensionIsUnavailableOutsideItsRange() {
        QuoteContext context;
        context.tier = ResolutionTier::P720;
        context.addedSeconds = 12;
        context.hasMaster = true;
        context.masterSeconds = 20;
        const Quote extend = quotesFor(context).first();
        QVERIFY(!extend.available);
        QCOMPARE(extend.reason, QString("range"));
        QVERIFY(quotesFor(context)[1].available);
    }

    void shortMovieCannotBeExtended() {
        QuoteContext context;
        context.tier = ResolutionTier::P480;
        context.addedSeconds = 4;
        context.hasMaster = true;
        context.masterSeconds = 1.2;
        const Quote extend = quotesFor(context).first();
        QVERIFY(!extend.available);
        QCOMPARE(extend.reason, QString("short"));
    }

    void soundtrackWarnsOnlyPastTheTrack() {
        QVERIFY(!soundtrackOverrun(10, 6, 0).active);
        QVERIFY(!soundtrackOverrun(10, 6, 20).active);
        const AudioOverrun past = soundtrackOverrun(10, 6, 12);
        QVERIFY(past.active);
        QVERIFY(qAbs(past.pastSeconds - 4) < 0.001);
    }

    void frameUsesTheShortSideAndStaysEven() {
        const FrameSize wide = projectFrame(ResolutionTier::P720, 1920, 1080);
        QCOMPARE(wide.width, 1280);
        QCOMPARE(wide.height, 720);
        const FrameSize tall = projectFrame(ResolutionTier::P1080, 1080, 1920);
        QCOMPARE(tall.width, 1080);
        QCOMPARE(tall.height, 1920);
        const FrameSize square = projectFrame(ResolutionTier::P480, 100, 100);
        QCOMPARE(square.width, 480);
        QCOMPARE(square.height, 480);
    }

    void imageRequestCarriesTheStillAndResolution() {
        const QJsonObject body = imageGenerationBody("grok-imagine-video-1.5", "the gate opens", 6, "1080p", "png");
        QCOMPARE(body.value("model").toString(), QString("grok-imagine-video-1.5"));
        QCOMPARE(body.value("resolution").toString(), QString("1080p"));
        QCOMPARE(body.value("duration").toInt(), 6);
        QVERIFY(body.value("image").toObject().value("url").toString().startsWith("data:image/png;base64,"));
    }

    void spanRequestPinsTheOpeningAndClosingFrames() {
        const QJsonObject body = spanGenerationBody("the gate opens", 6, "720p", "start", "end");
        QCOMPARE(body.value("model").toString(), QString("grok-imagine-video-1.5"));
        QCOMPARE(body.value("resolution").toString(), QString("720p"));
        QCOMPARE(body.value("duration").toInt(), 6);
        const QString start = body.value("image").toObject().value("url").toString();
        const QString end = body.value("last_frame").toObject().value("url").toString();
        QVERIFY(start.startsWith("data:image/png;base64,"));
        QVERIFY(end.startsWith("data:image/png;base64,"));
        QVERIFY(start != end);
    }

    void extensionRequestOmitsResolution() {
        const QJsonObject body = extensionBody("the gate opens", 6, "mp4");
        QCOMPARE(body.value("model").toString(), QString("grok-imagine-video"));
        QVERIFY(!body.contains("resolution"));
        QVERIFY(body.value("video").toObject().value("url").toString().startsWith("data:video/mp4;base64,"));
    }

    void parseDoneResultReadsTheCharge() {
        // A raw string would hide the class from moc: it treats // inside one as a comment.
        const VideoResult result = parseVideoResult(
            "{\"status\":\"done\",\"video\":{\"url\":\"https://example.test/a.mp4\",\"duration\":6,"
            "\"respect_moderation\":true},\"usage\":{\"cost_in_usd_ticks\":4400000000}}");
        QCOMPARE(result.status, QString("done"));
        QCOMPARE(result.duration, 6);
        QVERIFY(result.moderationOk);
        QVERIFY(qAbs(result.costUsd - 0.44) < 0.0001);
    }

    void parseFailedResultKeepsTheMessage() {
        const VideoResult result = parseVideoResult("{\"status\":\"failed\",\"error\":{\"message\":\"no credits\"}}");
        QCOMPARE(result.status, QString("failed"));
        QCOMPARE(result.error, QString("no credits"));
    }

    void projectRoundTripAndUndo() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Project project;
        QString error;
        QVERIFY(project.create(dir.path(), ResolutionTier::P720, &error));
        project.setFrame(1280, 720);
        Segment segment;
        segment.prompt = "the lock opens";
        segment.model = "grok-imagine-video-1.5";
        segment.addedSeconds = 6;
        segment.video = "segments/000.mp4";
        project.addSegment(segment);
        project.setSoundtrack("soundtrack.mp3", 4);
        QVERIFY(project.save(&error));

        Project loaded;
        QVERIFY(loaded.load(dir.path(), &error));
        QCOMPARE(loaded.tier(), ResolutionTier::P720);
        QCOMPARE(loaded.width(), 1280);
        QCOMPARE(loaded.segments().size(), 1);
        QCOMPARE(loaded.soundtrackDuration(), 4.0);
        QCOMPARE(loaded.soundtrackParts().size(), 1);
        QCOMPARE(loaded.soundtrackParts().first().file, QString("soundtrack.mp3"));
        QCOMPARE(loaded.soundtrackParts().first().name, QString("soundtrack.mp3"));
        QVERIFY(!loaded.soundtrackParts().first().silence);
        QVERIFY(loaded.undo());
        QCOMPARE(loaded.segments().size(), 0);
        QVERIFY(loaded.redo());
        QCOMPARE(loaded.segments().first().prompt, QString("the lock opens"));
    }

    void soundtrackPartsRoundTrip() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Project project;
        QString error;
        QVERIFY(project.create(dir.path(), ResolutionTier::P720, &error));
        SoundtrackPart clip;
        clip.file = "audio/a.m4a";
        clip.name = "harbor.m4a";
        clip.seconds = 3.5;
        SoundtrackPart gap;
        gap.silence = true;
        gap.seconds = 2;
        project.setSoundtrackParts({clip, gap}, "soundtrack-mix.m4a");
        QVERIFY(project.save(&error));

        Project loaded;
        QVERIFY(loaded.load(dir.path(), &error));
        QCOMPARE(loaded.soundtrack(), QString("soundtrack-mix.m4a"));
        QCOMPARE(loaded.soundtrackParts().size(), 2);
        QCOMPARE(loaded.soundtrackParts().at(0).name, QString("harbor.m4a"));
        QVERIFY(loaded.soundtrackParts().at(1).silence);
        QCOMPARE(loaded.soundtrackParts().at(1).seconds, 2.0);
        QVERIFY(qAbs(loaded.soundtrackDuration() - 5.5) < 0.001);
    }

    void silenceJoinsOntoTheSoundtrack() {
        if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
            QFAIL("ffmpeg is not installed");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Backend backend(dir.filePath("api-key"));
        backend.setMoviesFolder(dir.filePath("movies"));
        QVERIFY(backend.createProject("Boat", "720p"));
        const QString directory = dir.filePath("movies/Boat");

        backend.addSilence(-1, 2);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);
        QCOMPARE(backend.error(), QString());
        QCOMPARE(backend.soundtrackParts().size(), 1);
        QVERIFY(backend.soundtrackParts().at(0).toMap().value("silence").toBool());
        QCOMPARE(backend.soundtrackSeconds(), 2.0);
        QVERIFY(QFile::exists(directory + "/soundtrack-mix.m4a"));

        backend.addSilence(0, 1);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);
        QCOMPARE(backend.soundtrackParts().size(), 2);
        QCOMPARE(backend.soundtrackSeconds(), 3.0);
        Media media;
        QString error;
        const double mixed = media.duration(directory + "/soundtrack-mix.m4a", &error);
        QVERIFY2(qAbs(mixed - 3) < 0.5, qPrintable(QString::number(mixed) + " " + error));

        backend.removeSoundtrackPart(0);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);
        QCOMPARE(backend.soundtrackParts().size(), 1);
        QCOMPARE(backend.soundtrackSeconds(), 1.0);

        backend.clearSoundtrack();
        QCOMPARE(backend.soundtrackParts().size(), 0);
        QCOMPARE(backend.soundtrackSeconds(), 0.0);
        QVERIFY(!QFile::exists(directory + "/soundtrack-mix.m4a"));
    }

    void previewFollowsTheMovieAndPlaysOnRequest() {
        if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
            QFAIL("ffmpeg is not installed");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Backend backend(dir.filePath("api-key"));
        backend.setMoviesFolder(dir.filePath("movies"));
        QVERIFY(backend.createProject("Boat", "720p"));
        const QString directory = dir.filePath("movies/Boat");

        Media media;
        QString error;
        QVERIFY2(media.writeColorClip(directory + "/segments/000.mp4", 320, 240, 4, "red", true, &error),
                 qPrintable(error));
        QVERIFY(QFile::copy(directory + "/segments/000.mp4", directory + "/master.mp4"));
        Project project;
        QVERIFY(project.load(directory, &error));
        project.setFrame(320, 240);
        Segment segment;
        segment.video = "segments/000.mp4";
        segment.addedSeconds = 1;
        segment.dropAudio = true;
        project.addSegment(segment);
        QVERIFY(project.save(&error));
        QVERIFY(backend.loadProject(directory));

        // Opening the project writes the preview without being asked.
        QSignalSpy replay(&backend, &Backend::replayPreview);
        // While it is being written, nothing that would change the movie is taken.
        QVERIFY(backend.previewBuilding());
        QVERIFY(backend.busy());
        QVERIFY(!backend.canUndo());
        backend.undo();
        backend.clearSoundtrack();
        backend.addSilence(0, 2);
        QCOMPARE(backend.segments().size(), 1);
        QCOMPARE(backend.soundtrackParts().size(), 0);
        QVERIFY(!backend.createProject("Other", "720p"));
        QCOMPARE(backend.projectName(), QString("Boat"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.previewUrl().isEmpty(), 15000);
        QVERIFY(!backend.previewBuilding());
        QVERIFY(backend.canUndo());
        // createProject left its "busy" message behind.
        backend.loadProject(directory);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);
        QCOMPARE(backend.error(), QString());
        QVERIFY(!backend.busy());
        QVERIFY(QFile::exists(directory + "/preview.mp4"));
        QCOMPARE(replay.size(), 0);
        const QString url = backend.previewUrl();
        const int revision = backend.previewRevision();
        const QDateTime written = QFileInfo(directory + "/preview.mp4").lastModified();

        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("backend", &backend);
        QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/PlayerPane.qml")));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        QScopedPointer<QObject> pane(component.create());
        QVERIFY(pane);
        pane->setProperty("source", QUrl(url));
        auto *player = pane->findChild<QObject *>(QStringLiteral("previewPlayer"));
        QVERIFY(player);
        // It waits to be played.
        QTest::qWait(500);
        QCOMPARE(player->property("playbackState").toInt(), 0);

        // Playing uses the preview that is there, from the start each time.
        backend.play();
        QCOMPARE(replay.size(), 1);
        QCOMPARE(QFileInfo(directory + "/preview.mp4").lastModified(), written);
        QTRY_VERIFY_WITH_TIMEOUT(player->property("position").toLongLong() > 300, 10000);
        backend.play();
        QCOMPARE(replay.size(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(player->property("position").toLongLong() < 300, 5000);
        QCOMPARE(player->property("playbackState").toInt(), 1);

        // Space pauses and resumes where it was.
        QTRY_VERIFY_WITH_TIMEOUT(player->property("position").toLongLong() > 300, 10000);
        QVERIFY(QMetaObject::invokeMethod(pane.data(), "toggle"));
        QTRY_COMPARE(player->property("playbackState").toInt(), 2);
        const qlonglong paused = player->property("position").toLongLong();
        QVERIFY(QMetaObject::invokeMethod(pane.data(), "toggle"));
        QTRY_COMPARE(player->property("playbackState").toInt(), 1);
        QVERIFY(player->property("position").toLongLong() >= paused);

        // Removing the only segment leaves nothing to preview; putting it
        // back writes the preview again.
        backend.undo();
        QCOMPARE(backend.previewUrl(), QString());
        backend.redo();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.previewUrl().isEmpty(), 15000);
        QVERIFY(backend.previewRevision() > revision);
        pane->setProperty("source", QUrl(backend.previewUrl()));
        pane->setProperty("revision", backend.previewRevision());
        QTRY_COMPARE(player->property("playbackState").toInt(), 0);
        backend.play();
        QTRY_VERIFY_WITH_TIMEOUT(player->property("position").toLongLong() > 300, 10000);
    }

    void aSelectedSegmentIsMadeAgainInPlace() {
        if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
            QFAIL("ffmpeg is not installed");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Backend backend(dir.filePath("api-key"));
        backend.setMoviesFolder(dir.filePath("movies"));
        QVERIFY(backend.createProject("Boat", "720p"));
        const QString directory = dir.filePath("movies/Boat");

        Media media;
        QString error;
        for (const char *name : {"000", "001", "002", "003"}) {
            QVERIFY2(media.writeColorClip(directory + "/segments/" + name + ".mp4", 320, 240, name == QByteArray("002") ? 3 : 2,
                                          "red", false, &error),
                     qPrintable(error));
        }
        QVERIFY(QFile::copy(directory + "/segments/000.mp4", directory + "/master.mp4"));
        Project project;
        QVERIFY(project.load(directory, &error));
        project.setFrame(320, 240);
        Segment first;
        first.mode = "image";
        first.model = "grok-imagine-video-1.5-lite";
        first.prompt = "The boat leaves";
        first.video = "segments/000.mp4";
        first.addedSeconds = 2;
        first.dropAudio = true;
        project.addSegment(first);
        Segment second;
        second.mode = "extend";
        second.model = "grok-imagine-video";
        second.prompt = "It reaches the lock";
        second.video = "segments/001.mp4";
        second.addedSeconds = 2;
        second.dropAudio = false;
        project.addSegment(second);
        QVERIFY(project.save(&error));
        QVERIFY(backend.loadProject(directory));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);
        QCOMPARE(backend.selectedSegment(), -1);

        // Selecting a segment fills the fields from it, and the choices are
        // priced against the movie ahead of it.
        backend.selectSegment(0);
        QCOMPARE(backend.selectedSegment(), 0);
        QCOMPARE(backend.prompt(), QString("The boat leaves"));
        QCOMPARE(backend.addedSeconds(), 2);
        QVERIFY(backend.dropAudio());
        QCOMPARE(backend.choiceId(), QString("image-lite"));
        QVERIFY(!backend.hasPrior());
        QVERIFY(backend.redoHasFollowers());
        backend.selectSegment(1);
        QCOMPARE(backend.prompt(), QString("It reaches the lock"));
        QVERIFY(!backend.dropAudio());
        QCOMPARE(backend.choiceId(), QString("extend"));
        QVERIFY(backend.hasPrior());
        QVERIFY(!backend.redoHasFollowers());
        backend.pickChoice("image-1.5");
        QCOMPARE(backend.choiceId(), QString("image-1.5"));

        // The new clip takes the segment's place; the old one is set aside.
        backend.setPrompt("It sails through the lock");
        backend.finishGeneration(true, {}, {}, 0.5, 3, "segments/002.mp4", {});
        QCOMPARE(backend.error(), QString());
        QCOMPARE(backend.segments().size(), 2);
        QCOMPARE(backend.segments().at(0).toMap().value("prompt").toString(), QString("The boat leaves"));
        QCOMPARE(backend.segments().at(1).toMap().value("prompt").toString(), QString("It sails through the lock"));
        QVERIFY(qAbs(backend.durationSeconds() - 5.0) < 0.2);
        QVERIFY(!QFile::exists(directory + "/segments/001.mp4"));
        QCOMPARE(QDir(directory + "/replaced").entryList(QDir::Files).size(), 1);
        QCOMPARE(backend.selectedSegment(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);
        Project saved;
        QVERIFY(saved.load(directory, &error));
        QCOMPARE(saved.segments().at(1).video, QString("segments/002.mp4"));

        // Add goes back to a new segment at the end, with default fields.
        backend.newSegment();
        QCOMPARE(backend.selectedSegment(), -1);
        QCOMPARE(backend.prompt(), QString());
        QCOMPARE(backend.addedSeconds(), 6);
        QVERIFY(!backend.dropAudio());
        QCOMPARE(backend.choiceId(), QString());
        backend.setPrompt("Open water");
        backend.finishGeneration(true, {}, {}, 0.5, 2, "segments/003.mp4", {});
        QCOMPARE(backend.segments().size(), 3);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);

        // Undoing the selected segment leaves nothing selected.
        backend.selectSegment(2);
        QCOMPARE(backend.selectedSegment(), 2);
        backend.undo();
        QCOMPARE(backend.selectedSegment(), -1);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);
    }

    void stillsGateTheChoicesAndStayWithTheSegment() {
        if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
            QFAIL("ffmpeg is not installed");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Backend backend(dir.filePath("api-key"));
        backend.setMoviesFolder(dir.filePath("movies"));
        QVERIFY(backend.createProject("Boat", "720p"));
        const QString directory = dir.filePath("movies/Boat");
        Media media;
        QString error;
        QVERIFY2(media.writeColorClip(dir.filePath("clip.mp4"), 320, 240, 2, "red", false, &error), qPrintable(error));
        QVERIFY(media.extractLastFrame(dir.filePath("clip.mp4"), dir.filePath("start.png"), &error));
        QVERIFY(media.extractLastFrame(dir.filePath("clip.mp4"), dir.filePath("end.png"), &error));
        auto choice = [&backend](const QString &id) {
            for (const QVariant &value : backend.choices())
                if (value.toMap().value("id").toString() == id)
                    return value.toMap();
            return QVariantMap();
        };

        // A new movie has no frame to start on: the stills come first.
        QVERIFY(!backend.startStillFixed());
        QCOMPARE(backend.startStillUrl(), QString());
        QVERIFY(!choice("image-1.5").value("available").toBool());
        QCOMPARE(choice("image-1.5").value("reason").toString(), QString("need-start"));
        QCOMPARE(choice("span").value("reason").toString(), QString("need-start"));
        backend.setStartStill(dir.filePath("api-key"));
        QCOMPARE(backend.startStillUrl(), QString());
        QVERIFY(!backend.error().isEmpty());
        backend.setStartStill(dir.filePath("start.png"));
        QCOMPARE(backend.error(), QString());
        QVERIFY(backend.startStillUrl().contains("start.png"));
        QVERIFY(choice("image-1.5").value("available").toBool());
        QVERIFY(choice("image-lite").value("available").toBool());
        QVERIFY(!choice("span").value("available").toBool());
        QCOMPARE(choice("span").value("reason").toString(), QString("need-end"));
        backend.setEndStill(dir.filePath("end.png"));
        QVERIFY(choice("span").value("available").toBool());
        backend.clearEndStill();
        QVERIFY(!choice("span").value("available").toBool());
        backend.setEndStill(dir.filePath("end.png"));

        // The segment keeps copies of the stills it was made from.
        backend.pickChoice("span");
        backend.setPrompt("The boat leaves");
        QVERIFY(QFile::copy(dir.filePath("clip.mp4"), directory + "/segments/000.mp4"));
        backend.finishGeneration(true, {}, {}, 0.5, 2, "segments/000.mp4", {});
        QCOMPARE(backend.error(), QString());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);
        Project saved;
        QVERIFY(saved.load(directory, &error));
        QVERIFY(saved.segments().at(0).startStill.startsWith("stills/"));
        QVERIFY(saved.segments().at(0).endStill.startsWith("stills/"));
        QVERIFY(QFile::exists(saved.absolute(saved.segments().at(0).startStill)));
        QVERIFY(QFile::exists(saved.absolute(saved.segments().at(0).endStill)));

        // The next segment starts on the last frame and picks its own end.
        QVERIFY(backend.startStillFixed());
        QVERIFY(backend.startStillUrl().contains("last.png"));
        QCOMPARE(backend.endStillUrl(), QString());
        QVERIFY(choice("image-1.5").value("available").toBool());
        QCOMPARE(choice("span").value("reason").toString(), QString("need-end"));

        // Selecting the segment brings its stills back, also after a reload.
        QVERIFY(backend.loadProject(directory));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);
        backend.selectSegment(0);
        QVERIFY(!backend.startStillFixed());
        QVERIFY(backend.startStillUrl().contains("/stills/"));
        QVERIFY(backend.endStillUrl().contains("/stills/"));
        QCOMPARE(backend.choiceId(), QString("span"));
        QVERIFY(choice("span").value("available").toBool());

        // Made again with the same stills, it keeps the same copies.
        QVERIFY(QFile::copy(dir.filePath("clip.mp4"), directory + "/segments/001.mp4"));
        backend.finishGeneration(true, {}, {}, 0.5, 2, "segments/001.mp4", {});
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);
        Project again;
        QVERIFY(again.load(directory, &error));
        QCOMPARE(again.segments().at(0).startStill, saved.segments().at(0).startStill);
        QCOMPARE(again.segments().at(0).endStill, saved.segments().at(0).endStill);
        QCOMPARE(QDir(directory + "/stills").entryList(QDir::Files).size(), 2);
        QVERIFY(backend.endStillUrl().contains("/stills/"));
    }

    void mediaJoinsPictureAndTrimsAudioToThePicture() {
        if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
            QFAIL("ffmpeg is not installed");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Media media;
        QString error;
        const QString first = dir.filePath("a.mp4");
        const QString second = dir.filePath("b.mp4");
        const QString joined = dir.filePath("joined.mp4");
        const QString tone = dir.filePath("tone.mp3");
        const QString mixed = dir.filePath("mixed.mp4");
        QVERIFY2(media.writeColorClip(first, 320, 240, 2, "red", true, &error), qPrintable(error));
        QVERIFY2(media.writeColorClip(second, 320, 240, 2, "blue", false, &error), qPrintable(error));
        const MediaInfo probed = media.probe(first);
        QVERIFY(probed.ok);
        QCOMPARE(probed.width, 320);
        QVERIFY(probed.hasAudio);
        QVERIFY(qAbs(probed.duration - 2) < 0.3);

        const QString tail = dir.filePath("tail.mp4");
        QVERIFY2(media.extractTail(first, 2, tail, &error), qPrintable(error));
        QVERIFY(qAbs(media.probe(tail).duration - 2) < 0.35);

        QVERIFY2(media.concatVideo({first, second}, joined, &error), qPrintable(error));
        QVERIFY(qAbs(media.probe(joined).duration - 4) < 0.5);
        QVERIFY(!media.probe(joined).hasAudio);

        QVERIFY2(media.writeTone(tone, 5, &error), qPrintable(error));
        QVERIFY2(media.muxAudio(first, tone, mixed, &error), qPrintable(error));
        const MediaInfo movie = media.probe(mixed);
        QVERIFY(movie.hasAudio);
        QVERIFY2(qAbs(movie.duration - 2) < 0.4, qPrintable(QString::number(movie.duration)));

        const QString shortTone = dir.filePath("short.mp3");
        const QString padded = dir.filePath("padded.mp4");
        QVERIFY2(media.writeTone(shortTone, 1, &error), qPrintable(error));
        QVERIFY2(media.muxAudio(first, shortTone, padded, &error), qPrintable(error));
        QVERIFY2(qAbs(media.probe(padded).duration - 2) < 0.4, qPrintable(error));

        // Playback and export write a .part name. ffmpeg must still emit MP4.
        const QString part = dir.filePath("preview.mp4.part");
        QVERIFY2(media.muxAudio(first, tone, part, &error), qPrintable(error));
        QVERIFY(media.probe(part).hasAudio);
        QVERIFY2(qAbs(media.probe(part).duration - 2) < 0.4, qPrintable(error));

        const QString mp3 = dir.filePath("clip.mp3");
        const QString gap = dir.filePath("gap.m4a");
        const QString speech = dir.filePath("speech.m4a");
        const QString joinedAudio = dir.filePath("joined.m4a");
        QVERIFY2(media.writeTone(mp3, 1, &error), qPrintable(error));
        QVERIFY2(media.writeSilence(gap, 1, &error), qPrintable(error));
        QVERIFY2(media.extractAudio(first, 0, speech, &error), qPrintable(error));
        QVERIFY2(media.joinAudio({mp3, gap, speech}, joinedAudio, &error), qPrintable(error));
        const double joinedSeconds = media.duration(joinedAudio, &error);
        QVERIFY2(qAbs(joinedSeconds - 4) < 0.6, qPrintable(QString::number(joinedSeconds) + " " + error));
    }

    void estimateCommandPrintsJson() {
        QProcess process;
        process.start(QCoreApplication::applicationDirPath() + "/grok-movie-maker",
                      {"estimate", "--resolution", "720p", "--seconds", "6", "--has-master", "--json"});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 0);
        const QJsonArray choices = QJsonDocument::fromJson(process.readAllStandardOutput()).object().value("choices").toArray();
        QCOMPARE(choices.size(), 5);
        QCOMPARE(choices.at(2).toObject().value("id").toString(), QString("span"));
        QVERIFY(qAbs(choices.at(2).toObject().value("estimateUsd").toDouble() - 0.86) < 0.0001);
        QCOMPARE(choices.first().toObject().value("estimateUsd").toDouble(), 0.44);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language, theme, and movies folder, so the test never depends
        // on the desktop's and never writes into the user's Movies.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("api-key"));
        backend.setMoviesFolder(dir.filePath("movies"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *empty = item(window->contentItem(), "emptyState");
        QVERIFY(empty);
        QVERIFY(empty->isVisible());

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        auto *dialog = window->findChild<QObject *>("newProjectDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        dialog->setProperty("resolution", "720p");
        auto *name = window->findChild<QObject *>("nameField");
        QVERIFY(name);
        name->setProperty("text", "Paper boat");
        QVERIFY(backend.createProject("Paper boat", "720p"));
        QTRY_VERIFY(backend.hasProject());
        auto *facts = item(window->contentItem(), "projectFacts");
        QVERIFY(facts);
        QVERIFY(facts->property("text").toString().contains("720p"));
        auto *choices = item(window->contentItem(), "choices");
        QVERIFY(choices);
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Until a starting still is chosen, the choices that need one are greyed out.
        {
            auto *choiceList = item(window->contentItem(), "choices");
            QVERIFY(item(window->contentItem(), "chooseStartStill")->isVisible());
            QVERIFY(item(window->contentItem(), "chooseEndStill")->isVisible());
            int enabledChoices = 0;
            for (auto *child : choiceList->childItems())
                if (child->inherits("QQuickButton") && child->isEnabled())
                    ++enabledChoices;
            QCOMPARE(enabledChoices, 1);
            if (const QString shot = qEnvironmentVariable("GMM_TEST_SHOT"); !shot.isEmpty()) {
                QTest::qWait(300);
                window->grabWindow().save(shot + ".stills.png");
            }
        }

        // The button under the fields generates a new segment, or makes the
        // selected one again; Add goes back to a new one.
        auto *go = item(window->contentItem(), "goButton");
        QVERIFY(go);
        QCOMPARE(go->property("text").toString(), QString("Generate"));
        {
            Media media;
            QString clipError;
            const QString projectDir = backend.moviesFolder() + "/Paper boat";
            QVERIFY2(media.writeColorClip(projectDir + "/segments/000.mp4", 320, 240, 2, "red", false, &clipError),
                     qPrintable(clipError));
            backend.setPrompt("The boat leaves");
            backend.finishGeneration(true, {}, {}, 0.5, 2, "segments/000.mp4", {});
            QCOMPARE(backend.segments().size(), 1);
            QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);
            auto *promptItem = item(window->contentItem(), "promptField");
            auto *add = item(window->contentItem(), "addSegment");
            QVERIFY(add);
            QVERIFY(QMetaObject::invokeMethod(add, "clicked"));
            QCOMPARE(promptItem->property("text").toString(), QString());
            promptItem->setFocus(false);
            auto *list = item(window->contentItem(), "segments");
            QVERIFY(list);
            const QPointF row = list->mapToScene(QPointF(20, 20));
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, row.toPoint());
            QTRY_COMPARE(backend.selectedSegment(), 0);
            QCOMPARE(go->property("text").toString(), QString("Regenerate"));
            QCOMPARE(promptItem->property("text").toString(), QString("The boat leaves"));
            QCOMPARE(item(window->contentItem(), "seconds")->property("value").toInt(), 2);
            if (const QString shot = qEnvironmentVariable("GMM_TEST_SHOT"); !shot.isEmpty()) {
                QTest::qWait(300);
                window->grabWindow().save(shot + ".redo.png");
            }
            QVERIFY(QMetaObject::invokeMethod(add, "clicked"));
            QCOMPARE(backend.selectedSegment(), -1);
            QCOMPARE(go->property("text").toString(), QString("Generate"));
            QCOMPARE(item(window->contentItem(), "seconds")->property("value").toInt(), 6);
            promptItem->setFocus(false);
            backend.undo();
            QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);
        }

        // A prompt longer than its box scrolls inside it instead of spilling out.
        auto *promptScroll = item(window->contentItem(), "promptScroll");
        QVERIFY(promptScroll);
        auto *prompt = item(window->contentItem(), "promptField");
        QVERIFY(prompt);
        prompt->setProperty("text", QStringLiteral("A paper boat drifts down the gutter. ").repeated(40));
        QTRY_VERIFY(promptScroll->property("contentHeight").toReal() > promptScroll->height());
        QCOMPARE(promptScroll->height(), 80.0);
        // Typing at the end keeps the line being typed in view.
        prompt->forceActiveFocus();
        prompt->setProperty("cursorPosition", prompt->property("text").toString().size());
        for (const char key : QByteArray("and on"))
            QTest::keyClick(window, key);
        auto *promptFlick = prompt->parentItem()->parentItem();
        QVERIFY(promptFlick);
        QTRY_VERIFY(promptFlick->property("contentY").toReal() + promptFlick->height()
                    >= prompt->property("cursorRectangle").toRectF().bottom());
        QTRY_VERIFY(promptFlick->property("contentY").toReal() <= prompt->property("cursorRectangle").toRectF().top());
        if (const QString shot = qEnvironmentVariable("GMM_TEST_SHOT"); !shot.isEmpty()) {
            QTest::qWait(300);
            window->grabWindow().save(shot);
        }
        bool clipped = false;
        for (auto *up = prompt->parentItem(); up && up != promptScroll->parentItem(); up = up->parentItem())
            clipped = clipped || up->clip();
        QVERIFY(clipped);
        QCOMPARE(backend.prompt(), prompt->property("text").toString());
        prompt->setProperty("text", QString());
        prompt->setFocus(false);
        QTRY_VERIFY(!prompt->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_G, Qt::ControlModifier);
        auto *silence = window->findChild<QObject *>("silenceDialog");
        QVERIFY(silence);
        QTRY_VERIFY2(silence->property("opened").toBool(), qPrintable(warnings.join('\n')));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!silence->property("visible").toBool());
        QCOMPARE(backend.soundtrackParts().size(), 0);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void spanConfirmKeepsBothStillsAndGenerateInside() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QImage start(1280, 720, QImage::Format_RGB32);
        start.fill(Qt::red);
        QImage end(1280, 720, QImage::Format_RGB32);
        end.fill(Qt::blue);
        QVERIFY(start.save(dir.filePath("start.png")));
        QVERIFY(end.save(dir.filePath("end.png")));

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("api-key"));
        backend.setMoviesFolder(dir.filePath("movies"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY2(!engine.rootObjects().isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        backend.presentSpanConfirm(dir.filePath("start.png"), dir.filePath("end.png"));
        auto *dialog = window->findChild<QObject *>("confirmDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("visible").toBool());
        QTRY_VERIFY(qAbs(dialog->property("scale").toReal() - 1.0) < 0.01);
        QTRY_VERIFY(dialog->property("width").toReal() > 400);
        QTRY_VERIFY(dialog->property("width").toReal() < window->width());

        auto *startImage = window->findChild<QQuickItem *>("spanStartImage");
        auto *endImage = window->findChild<QQuickItem *>("spanEndImage");
        auto *startFrame = window->findChild<QQuickItem *>("spanStart");
        auto *endFrame = window->findChild<QQuickItem *>("spanEnd");
        auto *generate = window->findChild<QQuickItem *>("generateButton");
        QVERIFY(startImage);
        QVERIFY(endImage);
        QVERIFY(startFrame);
        QVERIFY(endFrame);
        QVERIFY(generate);
        QTRY_COMPARE(startImage->property("status").toInt(), 1);
        QTRY_COMPARE(endImage->property("status").toInt(), 1);
        QVERIFY(startFrame->width() > 80);
        QVERIFY(endFrame->width() > 80);
        QVERIFY(startFrame->height() > 80);
        QVERIFY(endFrame->height() > 80);

        const QPointF startAt = startFrame->mapToScene(QPointF(0, 0));
        const QPointF endAt = endFrame->mapToScene(QPointF(0, 0));
        const QPointF generateAt = generate->mapToScene(QPointF(0, 0));
        QVERIFY(endAt.x() >= startAt.x() + startFrame->width() - 1);
        QVERIFY(startAt.x() >= -1);
        QVERIFY(endAt.x() + endFrame->width() <= window->width() + 1);
        QVERIFY(generateAt.x() >= 0);
        QVERIFY(generateAt.x() + generate->width() <= window->width() + 1);
        QVERIFY(generateAt.y() + generate->height() <= window->height() + 1);
        QVERIFY(startAt.y() + startFrame->height() <= generateAt.y() + 1);
        QVERIFY(endAt.y() + endFrame->height() <= generateAt.y() + 1);
        QVERIFY(generate->isVisible());
        QVERIFY(generate->property("highlighted").toBool());
        auto *generateBackground = qobject_cast<QQuickItem *>(generate->property("background").value<QObject *>());
        QVERIFY(generateBackground);
        const QColor generateColor = generateBackground->property("color").value<QColor>();
        QVERIFY2(generateColor.red() > 180 && generateColor.green() > 140,
                 qPrintable(generateColor.name()));

        window->grabWindow().save(QStringLiteral("/tmp/gmm-confirm.png"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(GrokMovieMakerTests)
#include "grok-movie-maker_tests.moc"
