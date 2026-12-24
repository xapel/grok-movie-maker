#pragma once

#include <QString>
#include <QStringList>

struct MediaInfo {
    bool ok = false;
    QString error;
    double duration = 0;
    int width = 0;
    int height = 0;
    bool hasAudio = false;
};

// ffmpeg and ffprobe, called and waited on from a worker thread or a test,
// never from the GUI thread.
class Media {
public:
    explicit Media(const QString &ffmpeg = {}, const QString &ffprobe = {});

    bool available() const { return !m_ffmpeg.isEmpty() && !m_ffprobe.isEmpty(); }
    QString ffmpegPath() const { return m_ffmpeg; }

    MediaInfo probe(const QString &path) const;
    double duration(const QString &path, QString *error) const;
    bool convertImage(const QString &in, const QString &png, int width, int height, QString *error) const;
    bool writeColorClip(const QString &path, int width, int height, double seconds, const QString &color,
                        bool withAudio, QString *error) const;
    bool writeTone(const QString &path, double seconds, QString *error) const;
    bool extractLastFrame(const QString &video, const QString &png, QString *error) const;
    bool extractTail(const QString &video, double seconds, const QString &out, QString *error) const;
    bool fitFrame(const QString &in, const QString &out, int width, int height, QString *error) const;
    bool dropHeadAndFit(const QString &in, double skipSeconds, const QString &out, int width, int height,
                        QString *error) const;
    bool extractAudio(const QString &in, double skipSeconds, const QString &out, QString *error) const;
    bool writeSilence(const QString &path, double seconds, QString *error) const;
    bool concatVideo(const QStringList &inputs, const QString &out, QString *error) const;
    bool concatAudio(const QStringList &inputs, const QString &out, QString *error) const;
    // Joins clips that may differ in codec, rate, or channels, including MP3 and M4A.
    bool joinAudio(const QStringList &inputs, const QString &out, QString *error) const;
    // The picture runs its full length. Audio that is longer is cut at the end
    // of the picture; audio that is shorter is padded with silence.
    bool muxAudio(const QString &video, const QString &audio, const QString &out, QString *error) const;

private:
    bool run(const QString &program, const QStringList &args, QString *error) const;
    QString scaleFilter(int width, int height) const;

    QString m_ffmpeg;
    QString m_ffprobe;
};
