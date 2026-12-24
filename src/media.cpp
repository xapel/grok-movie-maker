#include "media.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>

#include <algorithm>

namespace {

QString tool(const QString &given, const QString &name) {
    return given.isEmpty() ? QStandardPaths::findExecutable(name) : given;
}

} // namespace

Media::Media(const QString &ffmpeg, const QString &ffprobe)
    : m_ffmpeg(tool(ffmpeg, QStringLiteral("ffmpeg"))), m_ffprobe(tool(ffprobe, QStringLiteral("ffprobe"))) {}

bool Media::run(const QString &program, const QStringList &args, QString *error) const {
    if (program.isEmpty()) {
        if (error)
            *error = QStringLiteral("missing tool");
        return false;
    }
    QProcess process;
    process.start(program, args);
    if (!process.waitForStarted(5000)) {
        if (error)
            *error = process.errorString();
        return false;
    }
    // A few minutes covers a concat of a long master. The GUI thread never
    // waits here; the caller is a worker or a test.
    if (!process.waitForFinished(300000)) {
        process.kill();
        process.waitForFinished(2000);
        if (error)
            *error = QStringLiteral("timed out");
        return false;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (error)
            *error = QString::fromUtf8(process.readAllStandardError()).trimmed();
        return false;
    }
    return true;
}

MediaInfo Media::probe(const QString &path) const {
    MediaInfo info;
    if (m_ffprobe.isEmpty()) {
        info.error = QStringLiteral("ffprobe is not installed.");
        return info;
    }
    QProcess process;
    process.start(m_ffprobe, {"-v", "error", "-show_entries", "format=duration", "-show_entries", "stream=codec_type,width,height",
                              "-of", "json", path});
    if (!process.waitForStarted(5000) || !process.waitForFinished(20000)) {
        info.error = QStringLiteral("ffprobe timed out");
        return info;
    }
    if (process.exitCode() != 0) {
        info.error = QString::fromUtf8(process.readAllStandardError()).trimmed();
        return info;
    }
    const QJsonObject root = QJsonDocument::fromJson(process.readAllStandardOutput()).object();
    info.duration = root.value("format").toObject().value("duration").toString().toDouble();
    for (const auto &value : root.value("streams").toArray()) {
        const QJsonObject stream = value.toObject();
        if (stream.value("codec_type").toString() == QLatin1String("video") && info.width == 0) {
            info.width = stream.value("width").toInt();
            info.height = stream.value("height").toInt();
        } else if (stream.value("codec_type").toString() == QLatin1String("audio")) {
            info.hasAudio = true;
        }
    }
    // A still image has a picture and no duration: newer ffprobe reports none
    // for a PNG or JPEG. Callers that need a clip check the duration themselves.
    if (info.width < 1 || info.height < 1) {
        info.error = QStringLiteral("no picture");
        return info;
    }
    info.ok = true;
    return info;
}

double Media::duration(const QString &path, QString *error) const {
    QProcess process;
    process.start(m_ffprobe, {"-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", path});
    if (m_ffprobe.isEmpty() || !process.waitForStarted(5000) || !process.waitForFinished(20000)) {
        if (error)
            *error = QStringLiteral("ffprobe timed out");
        return 0;
    }
    if (process.exitCode() != 0) {
        if (error)
            *error = QString::fromUtf8(process.readAllStandardError()).trimmed();
        return 0;
    }
    return QString::fromUtf8(process.readAllStandardOutput()).trimmed().toDouble();
}

bool Media::convertImage(const QString &in, const QString &png, int width, int height, QString *error) const {
    QStringList args{"-y", "-i", in};
    if (width > 0 && height > 0)
        args << "-vf" << scaleFilter(width, height);
    args << "-frames:v" << "1" << png;
    return run(m_ffmpeg, args, error);
}

QString Media::scaleFilter(int width, int height) const {
    return QStringLiteral("scale=%1:%2:force_original_aspect_ratio=decrease,pad=%1:%2:(ow-iw)/2:(oh-ih)/2")
        .arg(width)
        .arg(height);
}

bool Media::writeColorClip(const QString &path, int width, int height, double seconds, const QString &color,
                           bool withAudio, QString *error) const {
    QStringList args{"-y", "-f", "lavfi", "-i",
                     QStringLiteral("color=c=%1:s=%2x%3:d=%4").arg(color).arg(width).arg(height).arg(seconds)};
    if (withAudio)
        args << "-f" << "lavfi" << "-i" << QStringLiteral("sine=frequency=440:duration=%1").arg(seconds);
    args << "-c:v" << "libx264" << "-pix_fmt" << "yuv420p";
    if (withAudio)
        args << "-c:a" << "aac" << "-shortest";
    else
        args << "-an";
    args << path;
    return run(m_ffmpeg, args, error);
}

bool Media::writeTone(const QString &path, double seconds, QString *error) const {
    return run(m_ffmpeg,
               {"-y", "-f", "lavfi", "-i", QStringLiteral("sine=frequency=440:duration=%1").arg(seconds), "-c:a",
                "libmp3lame", path},
               error);
}

bool Media::extractLastFrame(const QString &video, const QString &png, QString *error) const {
    return run(m_ffmpeg, {"-y", "-sseof", "-0.1", "-i", video, "-frames:v", "1", png}, error);
}

bool Media::extractTail(const QString &video, double seconds, const QString &out, QString *error) const {
    const MediaInfo info = probe(video);
    if (!info.ok) {
        if (error)
            *error = info.error;
        return false;
    }
    const double start = std::max(0.0, info.duration - seconds);
    return run(m_ffmpeg,
               {"-y", "-ss", QString::number(start, 'f', 3), "-i", video, "-t", QString::number(seconds, 'f', 3), "-an",
                "-c:v", "libx264", "-pix_fmt", "yuv420p", "-movflags", "+faststart", out},
               error);
}

bool Media::fitFrame(const QString &in, const QString &out, int width, int height, QString *error) const {
    return run(m_ffmpeg,
               {"-y", "-i", in, "-an", "-vf", scaleFilter(width, height), "-c:v", "libx264", "-pix_fmt", "yuv420p",
                "-movflags", "+faststart", out},
               error);
}

bool Media::dropHeadAndFit(const QString &in, double skipSeconds, const QString &out, int width, int height,
                           QString *error) const {
    return run(m_ffmpeg,
               {"-y", "-ss", QString::number(std::max(0.0, skipSeconds), 'f', 3), "-i", in, "-an", "-vf",
                scaleFilter(width, height), "-c:v", "libx264", "-pix_fmt", "yuv420p", "-movflags", "+faststart", out},
               error);
}

bool Media::extractAudio(const QString &in, double skipSeconds, const QString &out, QString *error) const {
    return run(m_ffmpeg,
               {"-y", "-ss", QString::number(std::max(0.0, skipSeconds), 'f', 3), "-i", in, "-vn", "-c:a", "aac", out},
               error);
}

bool Media::writeSilence(const QString &path, double seconds, QString *error) const {
    return run(m_ffmpeg,
               {"-y", "-f", "lavfi", "-i", "anullsrc=r=48000:cl=stereo", "-t", QString::number(seconds, 'f', 3), "-c:a",
                "aac", path},
               error);
}

bool Media::concatVideo(const QStringList &inputs, const QString &out, QString *error) const {
    if (inputs.isEmpty()) {
        if (error)
            *error = QStringLiteral("nothing to join");
        return false;
    }
    if (inputs.size() == 1)
        return run(m_ffmpeg,
                   {"-y", "-i", inputs.first(), "-an", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-movflags", "+faststart",
                    out},
                   error);

    const QString listPath = out + QStringLiteral(".list");
    QFile list(listPath);
    if (!list.open(QIODevice::WriteOnly)) {
        if (error)
            *error = QStringLiteral("could not write the concat list");
        return false;
    }
    for (const QString &input : inputs)
        list.write("file '" + input.toUtf8().replace('\'', "'\\''") + "'\n");
    list.close();
    const bool ok = run(m_ffmpeg, {"-y", "-f", "concat", "-safe", "0", "-i", listPath, "-an", "-c:v", "libx264",
                                   "-pix_fmt", "yuv420p", "-movflags", "+faststart", out},
                        error);
    list.remove();
    return ok;
}

bool Media::concatAudio(const QStringList &inputs, const QString &out, QString *error) const {
    const QString listPath = out + QStringLiteral(".list");
    QFile list(listPath);
    if (!list.open(QIODevice::WriteOnly)) {
        if (error)
            *error = QStringLiteral("could not write the concat list");
        return false;
    }
    for (const QString &input : inputs)
        list.write("file '" + input.toUtf8().replace('\'', "'\\''") + "'\n");
    list.close();
    const bool ok =
        run(m_ffmpeg, {"-y", "-f", "concat", "-safe", "0", "-i", listPath, "-c:a", "aac", out}, error);
    list.remove();
    return ok;
}

bool Media::joinAudio(const QStringList &inputs, const QString &out, QString *error) const {
    if (inputs.isEmpty()) {
        if (error)
            *error = QStringLiteral("nothing to join");
        return false;
    }
    // One clip is re-encoded so the container is AAC. Several clips are
    // normalized first: the concat demuxer refuses a mix of MP3 and M4A.
    if (inputs.size() == 1)
        return run(m_ffmpeg, {"-y", "-i", inputs.first(), "-c:a", "aac", out}, error);

    QStringList args{"-y"};
    for (const QString &input : inputs)
        args << "-i" << input;
    QString filter;
    for (int i = 0; i < inputs.size(); ++i) {
        filter += QStringLiteral("[%1:a]aformat=sample_fmts=fltp:sample_rates=48000:channel_layouts=stereo[a%1];")
                      .arg(i);
    }
    for (int i = 0; i < inputs.size(); ++i)
        filter += QStringLiteral("[a%1]").arg(i);
    filter += QStringLiteral("concat=n=%1:v=0:a=1[a]").arg(inputs.size());
    args << "-filter_complex" << filter << "-map" << "[a]" << "-c:a" << "aac" << out;
    return run(m_ffmpeg, args, error);
}

bool Media::muxAudio(const QString &video, const QString &audio, const QString &out, QString *error) const {
    // apad makes the audio outlast the picture, and -shortest then ends the
    // file when the picture ends, so a short soundtrack does not cut the movie.
    // Playback writes preview.mp4.part, and ffmpeg will not guess MP4 from .part.
    return run(m_ffmpeg,
               {"-y", "-i", video, "-i", audio, "-filter_complex", "[1:a]apad[a]", "-map", "0:v", "-map", "[a]",
                "-c:v", "copy", "-c:a", "aac", "-shortest", "-f", "mp4", out},
               error);
}
