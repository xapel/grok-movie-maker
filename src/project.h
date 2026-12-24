#pragma once

#include "pricing.h"

#include <QString>
#include <QVector>

struct Segment {
    QString mode;
    QString model;
    QString prompt;
    double addedSeconds = 0;
    bool dropAudio = true;
    double estimateUsd = 0;
    double actualUsd = -1;
    QString video;
    QString audio;
    // Copies, inside the project, of the stills the segment was made from, so
    // it can be made again from the same ones. Empty when it used none.
    QString startStill;
    QString endStill;
};

// One piece of the master soundtrack. A file is a copy inside the project.
// Silence is a gap, in seconds, with no file of its own.
struct SoundtrackPart {
    bool silence = false;
    QString file;
    QString name;
    double seconds = 0;
};

class Project {
public:
    bool create(const QString &directory, ResolutionTier tier, QString *error);
    bool load(const QString &directory, QString *error);
    bool save(QString *error) const;

    QString directory() const { return m_directory; }
    ResolutionTier tier() const { return m_tier; }
    int width() const { return m_width; }
    int height() const { return m_height; }
    double duration() const { return m_duration; }
    QString soundtrack() const { return m_soundtrack; }
    double soundtrackDuration() const { return m_soundtrackDuration; }
    const QVector<SoundtrackPart> &soundtrackParts() const { return m_parts; }
    const QVector<Segment> &segments() const { return m_segments; }
    bool canUndo() const { return !m_segments.isEmpty(); }
    bool canRedo() const { return !m_redo.isEmpty(); }

    void setFrame(int width, int height);
    void setSoundtrack(const QString &relativePath, double duration);
    void setSoundtrackParts(const QVector<SoundtrackPart> &parts, const QString &mixRelative);
    void clearSoundtrack();
    void addSegment(const Segment &segment);
    // Puts a segment in the place of another, for one that is made again.
    bool replaceSegment(int index, const Segment &segment);
    bool undo();
    bool redo();
    void setDuration(double seconds) { m_duration = seconds; }

    QString masterPath() const;
    QString absolute(const QString &relative) const;

private:
    QString m_directory;
    ResolutionTier m_tier = ResolutionTier::P720;
    int m_width = 0;
    int m_height = 0;
    double m_duration = 0;
    QString m_soundtrack;
    double m_soundtrackDuration = 0;
    QVector<SoundtrackPart> m_parts;
    QVector<Segment> m_segments;
    QVector<Segment> m_redo;
};
