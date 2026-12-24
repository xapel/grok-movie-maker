#pragma once

#include "filepicker.h"
#include "media.h"
#include "project.h"

#include <QObject>
#include <QVariantList>

#include <optional>

class QEventLoopLocker;

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool hasProject READ hasProject NOTIFY projectChanged)
    Q_PROPERTY(QString projectName READ projectName NOTIFY projectChanged)
    Q_PROPERTY(QString resolution READ resolution NOTIFY projectChanged)
    Q_PROPERTY(int frameWidth READ frameWidth NOTIFY projectChanged)
    Q_PROPERTY(int frameHeight READ frameHeight NOTIFY projectChanged)
    Q_PROPERTY(double durationSeconds READ durationSeconds NOTIFY projectChanged)
    Q_PROPERTY(QString soundtrackName READ soundtrackName NOTIFY projectChanged)
    Q_PROPERTY(double soundtrackSeconds READ soundtrackSeconds NOTIFY projectChanged)
    Q_PROPERTY(QVariantList soundtrackParts READ soundtrackParts NOTIFY projectChanged)
    Q_PROPERTY(QVariantList segments READ segments NOTIFY projectChanged)
    Q_PROPERTY(QVariantList choices READ choices NOTIFY choicesChanged)
    Q_PROPERTY(int addedSeconds READ addedSeconds WRITE setAddedSeconds NOTIFY choicesChanged)
    Q_PROPERTY(QString prompt READ prompt WRITE setPrompt NOTIFY promptChanged)
    Q_PROPERTY(bool dropAudio READ dropAudio WRITE setDropAudio NOTIFY dropAudioChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool previewBuilding READ previewBuilding NOTIFY busyChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool hasApiKey READ hasApiKey NOTIFY apiKeyChanged)
    Q_PROPERTY(bool ffmpegMissing READ ffmpegMissing NOTIFY statusChanged)
    Q_PROPERTY(QString lastFrameUrl READ lastFrameUrl NOTIFY projectChanged)
    Q_PROPERTY(QString previewUrl READ previewUrl NOTIFY previewChanged)
    Q_PROPERTY(int previewRevision READ previewRevision NOTIFY previewChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY projectChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY projectChanged)
    Q_PROPERTY(bool confirmOpen READ confirmOpen NOTIFY confirmChanged)
    Q_PROPERTY(QString confirmModel READ confirmModel NOTIFY confirmChanged)
    Q_PROPERTY(int confirmSeconds READ confirmSeconds NOTIFY confirmChanged)
    Q_PROPERTY(double confirmUsd READ confirmUsd NOTIFY confirmChanged)
    Q_PROPERTY(double confirmPast READ confirmPast NOTIFY confirmChanged)
    Q_PROPERTY(bool confirmScales READ confirmScales NOTIFY confirmChanged)
    Q_PROPERTY(bool confirmSpan READ confirmSpan NOTIFY confirmChanged)
    Q_PROPERTY(QString startFrameUrl READ startFrameUrl NOTIFY confirmChanged)
    Q_PROPERTY(QString endFrameUrl READ endFrameUrl NOTIFY confirmChanged)
    Q_PROPERTY(QString choiceId READ choiceId NOTIFY projectChanged)
    Q_PROPERTY(int selectedSegment READ selectedSegment NOTIFY projectChanged)
    Q_PROPERTY(QString startStillUrl READ startStillUrl NOTIFY projectChanged)
    Q_PROPERTY(QString endStillUrl READ endStillUrl NOTIFY projectChanged)
    Q_PROPERTY(bool startStillFixed READ startStillFixed NOTIFY projectChanged)
    Q_PROPERTY(bool hasPrior READ hasPrior NOTIFY projectChanged)
    Q_PROPERTY(bool redoHasFollowers READ redoHasFollowers NOTIFY projectChanged)

public:
    explicit Backend(const QString &keyFile = {}, QObject *parent = nullptr);
    ~Backend() override;

    bool hasProject() const { return m_project.has_value(); }
    QString projectName() const;
    QString resolution() const;
    int frameWidth() const;
    int frameHeight() const;
    double durationSeconds() const;
    QString soundtrackName() const;
    double soundtrackSeconds() const;
    QVariantList soundtrackParts() const;
    QVariantList segments() const;
    QVariantList choices() const { return m_choices; }
    int addedSeconds() const { return m_addedSeconds; }
    void setAddedSeconds(int seconds);
    QString prompt() const { return m_prompt; }
    void setPrompt(const QString &prompt);
    bool dropAudio() const { return m_dropAudio; }
    void setDropAudio(bool drop);
    // A preview being written counts as busy: nothing that would change the
    // movie under it is taken until it is done.
    bool busy() const { return m_busy || m_previewBuilding; }
    bool previewBuilding() const { return m_previewBuilding; }
    QString error() const { return describe(m_errorCode, m_errorDetail); }
    QString status() const { return describe(m_statusCode, {}); }
    void retranslate();
    bool hasApiKey() const { return m_hasApiKey; }
    bool ffmpegMissing() const { return !m_media.available(); }
    QString lastFrameUrl() const;
    QString previewUrl() const { return m_previewUrl; }
    // Counts the previews written: preview.mp4 keeps its address when it is
    // rewritten, so the player reloads when this changes.
    int previewRevision() const { return m_previewRevision; }
    bool canUndo() const { return m_project && m_project->canUndo() && !busy(); }
    bool canRedo() const { return m_project && m_project->canRedo() && !busy(); }
    bool confirmOpen() const { return m_confirmOpen; }
    QString confirmModel() const { return m_confirmModel; }
    int confirmSeconds() const { return m_confirmSeconds; }
    double confirmUsd() const { return m_confirmUsd; }
    double confirmPast() const { return m_confirmPast; }
    bool confirmScales() const { return m_confirmScales; }
    bool confirmSpan() const { return m_confirmSpan; }
    QString startFrameUrl() const { return m_startFrameUrl; }
    QString endFrameUrl() const { return m_endFrameUrl; }
    QString choiceId() const { return m_choiceId; }
    // The segment being made again, or -1 while a new one is being added.
    int selectedSegment() const { return redoing() ? m_selected : -1; }
    // Whether there is movie before the segment being made: all of it for a
    // new segment, the segments ahead of it for one made again.
    bool hasPrior() const { return priorSeconds() >= 0.05; }
    bool redoHasFollowers() const { return redoing() && m_selected < m_project->segments().size() - 1; }

    Q_INVOKABLE bool createProject(const QString &name, const QString &resolution);
    Q_INVOKABLE void openProject();
    Q_INVOKABLE bool loadProject(const QString &directory);
    Q_INVOKABLE void choose(const QString &id);
    // The stills the segment is made from, chosen ahead of generating. The
    // starting one is the last frame ahead of the segment when there is one.
    QString startStillUrl() const;
    QString endStillUrl() const;
    bool startStillFixed() const { return hasPrior(); }
    Q_INVOKABLE void pickStartStill();
    Q_INVOKABLE void pickEndStill();
    Q_INVOKABLE void clearStartStill();
    Q_INVOKABLE void clearEndStill();
    // What the file picker hands over. Public so a test can set a still.
    void setStartStill(const QString &path);
    void setEndStill(const QString &path);
    // Marks a way of making the segment without starting it.
    Q_INVOKABLE void pickChoice(const QString &id);
    // Starts the marked choice: a new segment, or the selected one again.
    Q_INVOKABLE void generate();
    // Fills the fields from a segment so it can be made again.
    Q_INVOKABLE void selectSegment(int index);
    // Back to adding a segment at the end, with the fields at their defaults.
    Q_INVOKABLE void newSegment();
    Q_INVOKABLE void acceptConfirm();
    Q_INVOKABLE void dismissConfirm();
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void pickSoundtrack();
    Q_INVOKABLE void addSilence(int afterIndex, double seconds);
    Q_INVOKABLE void removeSoundtrackPart(int index);
    Q_INVOKABLE void clearSoundtrack();
    Q_INVOKABLE void exportMovie();
    Q_INVOKABLE void exportTo(const QString &path);
    Q_INVOKABLE bool setApiKey(const QString &key);
    Q_INVOKABLE void play();
    Q_INVOKABLE QString moviesFolder() const;
    void setMoviesFolder(const QString &path) { m_moviesFolder = path; }
    // Takes a finished clip into the movie: at the end, or in place of the
    // selected segment. Public so a test can hand it one without calling Grok.
    void finishGeneration(bool ok, const QString &errorCode, const QString &detail, double actualUsd, double addedSeconds,
                          const QString &video, const QString &audio);
    // Opens the span confirmation around two local stills so a test can measure it.
    void presentSpanConfirm(const QString &startPath, const QString &endPath);

signals:
    void projectChanged();
    void choicesChanged();
    void promptChanged();
    void dropAudioChanged();
    void busyChanged();
    void errorChanged();
    void statusChanged();
    void apiKeyChanged();
    void previewChanged();
    void replayPreview();
    void confirmChanged();

private:
    void setError(const QString &code, const QString &detail = {});
    void setStatus(const QString &code);
    void refreshChoices();
    void publish();
    QString readKey() const;
    void onPicked(int kind, const QUrl &url);
    void onPickCancelled(int kind);
    void clearPick();
    void prepareCurrent();
    void finishPrepare(bool ok, const QString &errorCode, int width, int height);
    bool rebuild(QString *error);
    void beginJob();
    void endJob();
    void clearPreview();
    void refreshPreview();
    void setPreviewBuilding(bool building);
    bool redoing() const { return m_project && m_selected >= 0 && m_selected < m_project->segments().size(); }
    double priorSeconds() const;
    void dropSelection();
    QString keepStill(const QString &path) const;
    void appendSoundtrackFile(const QString &path);
    bool commitSoundtrack(const QVector<SoundtrackPart> &parts, const QString &mixRelative, bool staged);
    void loadDemo();
    QString describe(const QString &code, const QString &detail) const;

    Media m_media;
    FilePicker *m_picker = nullptr;
    std::optional<Project> m_project;
    QString m_keyFile;
    bool m_hasApiKey = false;
    int m_addedSeconds = 6;
    QString m_prompt;
    bool m_dropAudio = false;
    bool m_busy = false;
    QString m_errorCode;
    QString m_errorDetail;
    QString m_statusCode;
    QVariantList m_choices;
    QString m_choiceId;
    int m_selected = -1;
    QString m_inputPath;
    QString m_endSource;
    QString m_endPath;
    QString m_startFrameUrl;
    QString m_endFrameUrl;
    // The stills chosen for the segment in the fields, as files.
    QString m_startSource;
    double m_skipSeconds = 0;
    double m_sourceSeconds = 0;
    bool m_confirmOpen = false;
    QString m_confirmModel;
    int m_confirmSeconds = 0;
    double m_confirmUsd = 0;
    double m_confirmPast = 0;
    bool m_confirmScales = false;
    bool m_confirmSpan = false;
    QString m_moviesFolder;
    QString m_previewUrl;
    int m_previewRevision = 0;
    // The newest preview asked for; an older one that finishes late is dropped.
    int m_previewJob = 0;
    bool m_previewBuilding = false;
    bool m_playWhenReady = false;
    QEventLoopLocker *m_locker = nullptr;
};
