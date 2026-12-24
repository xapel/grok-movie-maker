#include "cli.h"

#include "media.h"
#include "pricing.h"
#include "project.h"

#include <QCoreApplication>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdio>

namespace {

void print(FILE *stream, const QString &text) {
    fprintf(stream, "%s\n", qPrintable(text));
}

int fail(const QString &message) {
    print(stderr, message);
    return 1;
}

QString argument(const QStringList &args, const QString &name, const QString &fallback = {}) {
    const int index = args.indexOf(name);
    return index >= 0 && index + 1 < args.size() ? args.at(index + 1) : fallback;
}

void printHelp() {
    print(stdout, QStringLiteral(
                      "grok-movie-maker open\n"
                      "grok-movie-maker estimate --resolution 720p --seconds 6 --json\n"
                      "grok-movie-maker export PROJECT_DIR MOVIE.mp4\n"
                      "grok-movie-maker --help\n"
                      "grok-movie-maker --version"));
}

int estimateCommand(const QStringList &args) {
    const QString resolution = argument(args, QStringLiteral("--resolution"));
    if (resolution != QLatin1String("480p") && resolution != QLatin1String("720p") && resolution != QLatin1String("1080p"))
        return fail(QStringLiteral("estimate needs --resolution 480p, 720p, or 1080p"));
    bool ok = false;
    const int seconds = argument(args, QStringLiteral("--seconds"), QStringLiteral("6")).toInt(&ok);
    if (!ok || seconds < 1 || seconds > 15)
        return fail(QStringLiteral("estimate needs --seconds from 1 to 15"));
    const bool hasMaster = args.contains(QStringLiteral("--has-master"));
    QuoteContext context;
    context.tier = tierFromName(resolution);
    context.addedSeconds = seconds;
    context.hasMaster = hasMaster;
    context.masterSeconds = hasMaster ? 6 : 0;
    QJsonArray choices;
    for (const Quote &quote : quotesFor(context)) {
        choices.append(QJsonObject{{"id", quote.id},
                                   {"model", quote.model},
                                   {"available", quote.available},
                                   {"reason", quote.reason},
                                   {"estimateUsd", quote.estimateUsd},
                                   {"scales", quote.scales},
                                   {"apiResolution", quote.apiResolution},
                                   {"addedSeconds", quote.addedSeconds}});
    }
    fprintf(stdout, "%s", QJsonDocument(QJsonObject{{"choices", choices}}).toJson().constData());
    return 0;
}

int exportCommand(const QStringList &args) {
    if (args.size() < 3)
        return fail(QStringLiteral("export needs a project directory and an output file"));
    Project project;
    QString error;
    if (!project.load(args.at(1), &error))
        return fail(QStringLiteral("could not read that project"));
    if (project.segments().isEmpty())
        return fail(QStringLiteral("nothing to export"));
    QString target = args.at(2);
    if (!target.endsWith(QLatin1String(".mp4"), Qt::CaseInsensitive))
        target += QStringLiteral(".mp4");
    const QString part = target + QStringLiteral(".part");
    Media media;
    bool ok = false;
    if (!project.soundtrack().isEmpty())
        ok = media.muxAudio(project.masterPath(), project.absolute(project.soundtrack()), part, &error);
    else if (QFile::exists(project.directory() + QStringLiteral("/master-audio.m4a")))
        ok = media.muxAudio(project.masterPath(), project.directory() + QStringLiteral("/master-audio.m4a"), part, &error);
    else
        ok = QFile::copy(project.masterPath(), part);
    if (!ok || ::rename(part.toUtf8().constData(), target.toUtf8().constData()) != 0) {
        QFile::remove(part);
        return fail(error.isEmpty() ? QStringLiteral("could not export the movie") : error);
    }
    if (args.contains(QStringLiteral("--json")))
        fprintf(stdout, "%s", QJsonDocument(QJsonObject{{"path", target}}).toJson().constData());
    return 0;
}

} // namespace

int runCommand(int argc, char **argv) {
    QStringList args;
    for (int i = 1; i < argc; ++i)
        args << QString::fromLocal8Bit(argv[i]);
    if (args.isEmpty() || args.first() == QLatin1String("open"))
        return -1;

    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("grok-movie-maker"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));

    const QString command = args.first();
    if (command == QLatin1String("--help") || command == QLatin1String("-h")) {
        printHelp();
        return 0;
    }
    if (command == QLatin1String("--version") || command == QLatin1String("-v")) {
        print(stdout, QStringLiteral("grok-movie-maker 0.1.0"));
        return 0;
    }
    if (command == QLatin1String("estimate"))
        return estimateCommand(args);
    if (command == QLatin1String("export"))
        return exportCommand(args);
    return fail(QStringLiteral("unknown command: %1").arg(command));
}
