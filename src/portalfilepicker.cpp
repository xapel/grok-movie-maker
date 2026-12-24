// Portal file picking follows Omacut (MIT, David Heinemeier Hansson).
#include "portalfilepicker.h"

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QStandardPaths>

#include <initializer_list>

namespace {

struct PortalFilterRule {
    uint type;
    QString pattern;
};

using PortalFilterRules = QList<PortalFilterRule>;

struct PortalFileFilter {
    QString name;
    PortalFilterRules rules;
};

using PortalFileFilters = QList<PortalFileFilter>;

QDBusArgument &operator<<(QDBusArgument &argument, const PortalFilterRule &rule) {
    argument.beginStructure();
    argument << rule.type << rule.pattern;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, PortalFilterRule &rule) {
    argument.beginStructure();
    argument >> rule.type >> rule.pattern;
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const PortalFileFilter &filter) {
    argument.beginStructure();
    argument << filter.name << filter.rules;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, PortalFileFilter &filter) {
    argument.beginStructure();
    argument >> filter.name >> filter.rules;
    argument.endStructure();
    return argument;
}

void registerPortalFilterTypes() {
    static const bool registered = [] {
        qDBusRegisterMetaType<PortalFilterRule>();
        qDBusRegisterMetaType<PortalFilterRules>();
        qDBusRegisterMetaType<PortalFileFilter>();
        qDBusRegisterMetaType<PortalFileFilters>();
        return true;
    }();
    Q_UNUSED(registered);
}

PortalFileFilter namedFilter(const QString &name, std::initializer_list<const char *> patterns, const char *mime = nullptr) {
    PortalFileFilter filter;
    filter.name = name;
    if (mime)
        filter.rules.append({1, QString::fromUtf8(mime)});
    for (const char *pattern : patterns)
        filter.rules.append({0, QString::fromUtf8(pattern)});
    return filter;
}

QString portalToken() {
    return QStringLiteral("grokmoviemaker_%1").arg(QRandomGenerator::global()->generate());
}

QByteArray portalPathBytes(const QString &path) {
    QByteArray bytes = path.toUtf8();
    bytes.append('\0');
    return bytes;
}

QString openFolder() {
    const QString videos = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    return QDir(videos).exists() ? videos : QDir::homePath();
}

} // namespace

PortalFilePicker::PortalFilePicker(QObject *parent) : FilePicker(parent) {
    registerPortalFilterTypes();
}

PortalFilePicker::~PortalFilePicker() {
    closePendingRequest();
}

void PortalFilePicker::pick(Kind kind, const QUrl &suggested) {
    const QFileInfo target(suggested.toLocalFile());
    QVariantMap options;
    options.insert(QStringLiteral("modal"), true);
    options.insert(QStringLiteral("multiple"), false);

    QString method = QStringLiteral("OpenFile");
    QString title;
    switch (kind) {
    case SeedClip: {
        const PortalFileFilter filter = namedFilter(tr("Video files"), {"*.mp4", "*.mov", "*.mkv", "*.webm"}, "video/*");
        options.insert(QStringLiteral("accept_label"), tr("Open"));
        options.insert(QStringLiteral("filters"), QVariant::fromValue(PortalFileFilters{filter, namedFilter(tr("All files"), {"*"})}));
        options.insert(QStringLiteral("current_filter"), QVariant::fromValue(filter));
        options.insert(QStringLiteral("current_folder"), portalPathBytes(openFolder()));
        title = tr("Open a clip");
        break;
    }
    case Still: {
        const PortalFileFilter filter = namedFilter(tr("Still images"), {"*.png", "*.jpg", "*.jpeg", "*.webp"}, "image/*");
        // Folio floats with no title bar, so the accept button is the label the user sees.
        options.insert(QStringLiteral("accept_label"), tr("Starting still"));
        options.insert(QStringLiteral("filters"), QVariant::fromValue(PortalFileFilters{filter}));
        options.insert(QStringLiteral("current_filter"), QVariant::fromValue(filter));
        options.insert(QStringLiteral("current_folder"), portalPathBytes(openFolder()));
        title = tr("Choose the starting still");
        break;
    }
    case EndStill: {
        const PortalFileFilter filter = namedFilter(tr("Still images"), {"*.png", "*.jpg", "*.jpeg", "*.webp"}, "image/*");
        options.insert(QStringLiteral("accept_label"), tr("Ending still"));
        options.insert(QStringLiteral("filters"), QVariant::fromValue(PortalFileFilters{filter}));
        options.insert(QStringLiteral("current_filter"), QVariant::fromValue(filter));
        options.insert(QStringLiteral("current_folder"), portalPathBytes(openFolder()));
        title = tr("Choose the ending still");
        break;
    }
    case Soundtrack: {
        PortalFileFilter filter = namedFilter(tr("Audio"), {"*.mp3", "*.m4a"}, "audio/mpeg");
        filter.rules.append({1, QStringLiteral("audio/mp4")});
        options.insert(QStringLiteral("accept_label"), tr("Open"));
        options.insert(QStringLiteral("filters"), QVariant::fromValue(PortalFileFilters{filter}));
        options.insert(QStringLiteral("current_filter"), QVariant::fromValue(filter));
        options.insert(QStringLiteral("current_folder"), portalPathBytes(openFolder()));
        title = tr("Open a soundtrack");
        break;
    }
    case ProjectDirectory:
        options.insert(QStringLiteral("accept_label"), tr("Open"));
        options.insert(QStringLiteral("directory"), true);
        options.insert(QStringLiteral("current_folder"), portalPathBytes(openFolder()));
        title = tr("Open a project");
        break;
    case ExportFile: {
        const PortalFileFilter filter = namedFilter(tr("MP4 video"), {"*.mp4"});
        method = QStringLiteral("SaveFile");
        options.insert(QStringLiteral("accept_label"), tr("Export"));
        options.insert(QStringLiteral("filters"), QVariant::fromValue(PortalFileFilters{filter}));
        options.insert(QStringLiteral("current_filter"), QVariant::fromValue(filter));
        options.insert(QStringLiteral("current_folder"),
                       portalPathBytes(target.absolutePath().isEmpty() ? openFolder() : target.absolutePath()));
        options.insert(QStringLiteral("current_name"), target.fileName().isEmpty() ? QStringLiteral("movie.mp4") : target.fileName());
        title = tr("Export the movie");
        break;
    }
    }
    requestFile(method, title, options, kind);
}

bool PortalFilePicker::connectToRequestPath(const QString &path) {
    m_pendingPath = path;
    return QDBusConnection::sessionBus().connect(
        QStringLiteral("org.freedesktop.portal.Desktop"), m_pendingPath, QStringLiteral("org.freedesktop.portal.Request"),
        QStringLiteral("Response"), this, SLOT(handleResponse(uint,QVariantMap)));
}

void PortalFilePicker::closePendingRequest() {
    if (m_pendingPath.isEmpty())
        return;
    // Send directly rather than through QDBusInterface, whose constructor
    // blocks on synchronous Introspect and could stall shutdown if the portal hung.
    QDBusConnection::sessionBus().send(
        QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.portal.Desktop"), m_pendingPath,
                                       QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Close")));
}

void PortalFilePicker::requestFile(const QString &method, const QString &title, QVariantMap options, Kind kind) {
    // A request whose Response never arrives must not wedge every later dialog.
    if (m_pending) {
        closePendingRequest();
        clearPending();
    }

    QDBusConnection bus = QDBusConnection::sessionBus();
    QDBusInterface portal(QStringLiteral("org.freedesktop.portal.Desktop"), QStringLiteral("/org/freedesktop/portal/desktop"),
                          QStringLiteral("org.freedesktop.portal.FileChooser"), bus);
    if (!portal.isValid()) {
        emit failed(tr("The XDG desktop portal file chooser is not available."));
        return;
    }

    const QString token = portalToken();
    options.insert(QStringLiteral("handle_token"), token);
    QString sender = bus.baseService().mid(1);
    sender.replace(QLatin1Char('.'), QLatin1Char('_'));
    const QString predictedPath = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);

    m_pending = true;
    m_pendingKind = kind;
    if (!connectToRequestPath(predictedPath)) {
        clearPending();
        emit failed(tr("Could not listen for the portal file picker response."));
        return;
    }

    const int generation = ++m_pendingGeneration;
    auto *watcher = new QDBusPendingCallWatcher(portal.asyncCall(method, QString(), title, options), this);
    m_pendingWatcher = watcher;
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, generation] {
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        watcher->deleteLater();
        if (m_pendingWatcher == watcher)
            m_pendingWatcher = nullptr;
        if (generation != m_pendingGeneration || !m_pending)
            return;
        if (reply.isError()) {
            clearPending();
            emit failed(tr("The portal file picker failed: %1").arg(reply.error().message()));
            return;
        }
        const QString actualPath = reply.value().path();
        if (actualPath != m_pendingPath) {
            QDBusConnection::sessionBus().disconnect(
                QStringLiteral("org.freedesktop.portal.Desktop"), m_pendingPath,
                QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"), this,
                SLOT(handleResponse(uint,QVariantMap)));
            if (!connectToRequestPath(actualPath)) {
                clearPending();
                emit failed(tr("Could not listen for the portal file picker response."));
            }
        }
    });
}

void PortalFilePicker::handleResponse(uint response, const QVariantMap &results) {
    const Kind kind = m_pendingKind;
    clearPending();
    const QStringList uris = results.value(QStringLiteral("uris")).toStringList();
    if (response != 0 || uris.isEmpty()) {
        emit cancelled(int(kind));
        return;
    }
    emit selected(int(kind), QUrl(uris.first()));
}

void PortalFilePicker::clearPending() {
    if (m_pendingWatcher) {
        m_pendingWatcher->deleteLater();
        m_pendingWatcher = nullptr;
    }
    if (!m_pendingPath.isEmpty()) {
        QDBusConnection::sessionBus().disconnect(
            QStringLiteral("org.freedesktop.portal.Desktop"), m_pendingPath, QStringLiteral("org.freedesktop.portal.Request"),
            QStringLiteral("Response"), this, SLOT(handleResponse(uint,QVariantMap)));
    }
    m_pendingPath.clear();
    m_pending = false;
}
