#pragma once

#include <QObject>
#include <QUrl>

// Tests substitute their own picker. The window uses PortalFilePicker.
class FilePicker : public QObject {
    Q_OBJECT

public:
    enum Kind { SeedClip, Still, Soundtrack, ProjectDirectory, ExportFile, EndStill };
    Q_ENUM(Kind)

    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    ~FilePicker() override = default;

    virtual void pick(Kind kind, const QUrl &suggested = {}) = 0;

signals:
    void selected(int kind, const QUrl &url);
    void cancelled(int kind);
    void failed(const QString &message);
};
