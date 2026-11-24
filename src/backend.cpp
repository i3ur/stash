#include "backend.h"

#include "disks.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QLocale>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

Backend::Backend(const QString &root, QObject *parent)
    : QObject(parent), m_root(root.isEmpty() ? defaultBackupsRoot() : root) {
    m_clock.setInterval(30000);
    connect(&m_clock, &QTimer::timeout, this, [this] {
        m_now = QDateTime::currentDateTime();
        emit nowChanged();
    });
    m_clock.start();

    m_flush.setSingleShot(true);
    m_flush.setInterval(200);
    connect(&m_flush, &QTimer::timeout, this, &Backend::flushUpdates);

    // A backup started from the command line (by the user or an agent)
    // replaces a remote's -last.json, so the window re-reads it instead of
    // showing a problem that a later run already fixed.
    m_stateDebounce.setSingleShot(true);
    m_stateDebounce.setInterval(250);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_stateDebounce.start(); });
    connect(&m_stateDebounce, &QTimer::timeout, this, [this] {
        watchState();
        emit remotesChanged();
        loadCurrent();
        loadExport();
    });
    watchState();
    loadExport();

    // Plugging a disk in shows an export button within a few seconds.
    m_diskPoll.setInterval(3000);
    connect(&m_diskPoll, &QTimer::timeout, this, [this] { refreshDisks(); });
    m_diskPoll.start();
    refreshDisks(true);
}

void Backend::refreshDisks(bool force) {
    const QStringList mounts = externalMountPoints();
    if (!force && mounts == m_mountPoints)
        return;
    m_mountPoints = mounts;
    m_disks.clear();
    for (const QString &path : mounts)
        m_disks << diskFor(path).toJson().toVariantMap();
    emit disksChanged();
}

void Backend::loadExport() {
    m_lastExport = loadState(Remote::forExport(m_root, {})).value("export").toObject().toVariantMap();
    emit exportChanged();
}

QString Backend::runningKind() const {
    if (!running())
        return {};
    if (m_job->kind() == Job::Export && m_job->step() > 0)
        return QStringLiteral("verify");
    return Job::kindName(m_job->kind());
}

QString Backend::runningRemote() const {
    if (!running())
        return {};
    return m_job->kind() == Job::Export ? m_job->extra().value("label").toString() : m_job->remote().name;
}

void Backend::exportTo(const QString &path) {
    if (running())
        return;
    const QString problem = exportProblem(m_root, path);
    if (!problem.isEmpty()) {
        m_exportMessage = Job::problemMessage(problem, path);
        emit exportChanged();
        return;
    }
    const Disk disk = diskFor(path);
    auto job = std::make_unique<Job>(Job::Export, Remote::forExport(m_root, disk.path, disk.needsSafeNames()));
    job->setExtra(exportDetails(disk));
    m_exportMessage.clear();
    m_showingExportLog = true;
    emit exportChanged();
    startJob(std::move(job));
}

// Watches <root>/logs, or <root> until the first run creates logs/.
void Backend::watchState() {
    const auto paths = m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);
    for (const QString &path : {m_root + "/logs", m_root})
        if (QFileInfo(path).isDir()) {
            m_watcher.addPath(path);
            break;
        }
}

// The remote picked last time; on a first start, the first one whose login
// has worked, rather than whichever rclone happens to list first.
int Backend::preferredIndex() const {
    QFile file(QStandardPaths::writableLocation(QStandardPaths::StateLocation) + "/selected-remote");
    const QString last = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
    for (int i = 0; i < m_remotes.size(); ++i)
        if (m_remotes.at(i).name == last)
            return i;
    for (int i = 0; i < m_remotes.size(); ++i) {
        const QJsonObject state = loadState(m_remotes.at(i));
        if (state.value("connect").toObject().value("ok").toBool() || state.value("backup").toObject().value("ok").toBool())
            return i;
    }
    return m_remotes.isEmpty() ? -1 : 0;
}

Backend::~Backend() = default;

void Backend::setRemotes(const QList<Remote> &remotes) {
    m_remotes = remotes;
    m_listError.clear();
    emit remotesChanged();
    select(m_remotes.isEmpty() ? -1 : qBound(0, m_current, int(m_remotes.size()) - 1));
}

void Backend::refresh() {
    QString error;
    const QList<Remote> remotes = listRemotes(m_root, &error);
    m_remotes = remotes;
    m_listError = error;
    emit remotesChanged();
    m_current = -1;
    select(preferredIndex());
    if (m_remotes.isEmpty()) {
        m_problem = m_listError.isEmpty() ? QStringLiteral("noRemotes") : m_listError;
        emit stateChanged();
    }
}

QVariantList Backend::remotes() const {
    QVariantList list;
    for (const Remote &remote : m_remotes) {
        const QJsonObject state = loadState(remote);
        QVariantMap item = remote.toJson().toVariantMap();
        item["lastBackup"] = state.value("backup").toObject().value("finished").toString();
        item["lastBackupOk"] = state.value("backup").toObject().value("ok").toBool();
        item["connected"] = state.value("connect").toObject().value("ok").toVariant();
        list << item;
    }
    return list;
}

QVariantMap Backend::remote() const {
    if (m_current < 0 || m_current >= m_remotes.size())
        return {};
    return m_remotes.at(m_current).toJson().toVariantMap();
}

bool Backend::mirrorExists() const {
    if (m_current < 0 || m_current >= m_remotes.size())
        return false;
    return QFileInfo(m_remotes.at(m_current).mirror).isDir();
}

QString Backend::problemMessage() const {
    if (m_problem == "noRemotes")
        return tr("rclone has no remotes yet. Add one with: rclone config");
    const QString name = m_current >= 0 && m_current < m_remotes.size() ? m_remotes.at(m_current).name : QString();
    return Job::problemMessage(m_problem, name);
}

void Backend::select(int index) {
    if (index < -1 || index >= m_remotes.size())
        return;
    if (index != m_current) {
        m_current = index;
        m_showingExportLog = false;
        emit currentChanged();
        if (index >= 0) {
            const QString dir = QStandardPaths::writableLocation(QStandardPaths::StateLocation);
            QDir().mkpath(dir);
            QSaveFile file(dir + "/selected-remote");
            if (file.open(QIODevice::WriteOnly)) {
                file.write(m_remotes.at(index).name.toUtf8());
                file.commit();
            }
        }
    }
    loadCurrent();
    // Asking Drive for its storage is cheap and tells at a glance whether the
    // login still works, which is the usual reason a backup fails.
    if (m_current >= 0 && !running())
        run("connect");
}

void Backend::loadCurrent() {
    m_state.clear();
    m_archives.clear();
    m_problem.clear();
    m_warnings.clear();
    if (m_current >= 0 && m_current < m_remotes.size()) {
        const Remote &remote = m_remotes.at(m_current);
        const QJsonObject state = loadState(remote);
        m_state = state.toVariantMap();
        m_archives = listArchives(remote).toVariantList();
        if (!running() && !m_showingExportLog)
            loadLogTail(remote);

        // The newest result decides what is wrong now; an older failure that
        // a later run fixed is history, not a problem.
        QJsonObject latest;
        for (const auto &value : state) {
            const QJsonObject result = value.toObject();
            if (result.value("finished").toString() > latest.value("finished").toString())
                latest = result;
        }
        m_problem = latest.value("problem").toString();
        if (m_problem == "cancelled")
            m_problem.clear();
        for (const char *kind : {"connect", "backup", "dryrun"})
            for (const auto &w : state.value(kind).toObject().value("warnings").toArray())
                if (!m_warnings.contains(w.toString()))
                    m_warnings << w.toString();
    }
    emit stateChanged();
}

void Backend::run(const QString &kindName) {
    Job::Kind kind;
    if (running() || m_current < 0 || m_current >= m_remotes.size() || !Job::kindFromName(kindName, &kind))
        return;

    startJob(std::make_unique<Job>(kind, m_remotes.at(m_current)));
}

void Backend::startJob(std::unique_ptr<Job> owned) {
    m_job = std::move(owned);
    Job *job = m_job.get();
    const Job::Kind kind = job->kind();
    if (kind != Job::Connect) {
        m_log.clear();
        emit logChanged();
    }
    connect(job, &Job::lineAdded, this, &Backend::appendLog);
    connect(job, &Job::progressChanged, this, [this] {
        m_progressPending = true;
        if (!m_flush.isActive())
            m_flush.start();
    });
    connect(job, &Job::stepChanged, this, &Backend::runningChanged);
    connect(job, &Job::finished, this, [this, job](bool) {
        flushUpdates();
        const QJsonObject result = job->result();
        if (job->kind() == Job::Export) {
            appendLog(result.value("ok").toBool()
                ? tr("Done: %1 copied, %2 replaced; all %3 files on the disk match.")
                      .arg(result.value("copied").toInt()).arg(result.value("replaced").toInt())
                      .arg(result.value("matching").toInt())
                : result.value("message").toString());
            loadExport();
            if (result.value("problem").toString() == "cancelled" || result.value("problem").toString() == "exportRunning"
                || result.value("problem").toString() == "backupRunning") {
                m_exportMessage = result.value("message").toString();
                emit exportChanged();
            }
            refreshDisks(true);
        } else if (job->kind() != Job::Connect) {
            const QString summary = result.value("ok").toBool()
                ? tr("Done.")
                : result.value("message").toString();
            appendLog(summary);
        }
        emit runningChanged();
        emit progressChanged();
        emit remotesChanged();
        if (m_current >= 0 && m_current < m_remotes.size() && m_remotes.at(m_current).name == job->remote().name) {
            loadCurrent();
            // A cancelled run leaves the last real result in place, but the
            // window still says it was cancelled.
            if (result.value("problem").toString() == "cancelled" || result.value("problem").toString() == "busy") {
                m_problem = result.value("problem").toString();
                emit stateChanged();
            }
        }
    });
    job->start();
    emit runningChanged();
}

void Backend::cancel() {
    if (running())
        m_job->cancel();
}

// rclone reports every file on its own line, thousands a second while it
// lists a big Drive. Redrawing the activity list per line froze the window,
// so lines and progress are collected and shown a few times a second.
void Backend::appendLog(const QString &line) {
    m_log << QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss") + "  " + line;
    if (m_log.size() > 2 * kLogLines)
        m_log = m_log.mid(m_log.size() - kLogLines);
    m_logPending = true;
    if (!m_flush.isActive())
        m_flush.start();
}

void Backend::flushUpdates() {
    m_flush.stop();
    if (m_log.size() > kLogLines)
        m_log = m_log.mid(m_log.size() - kLogLines);
    if (m_logPending) {
        m_logPending = false;
        emit logChanged();
    }
    if (m_progressPending) {
        m_progressPending = false;
        emit progressChanged();
    }
}

// rclone asks for the browser login in a terminal; the window can't do that
// part, so it opens one and keeps it open until the user has read the result.
void Backend::reconnect() {
    if (m_current < 0 || m_current >= m_remotes.size())
        return;
    const QString terminal = QStandardPaths::findExecutable("xdg-terminal-exec");
    const QString program = rcloneProgram();
    if (terminal.isEmpty() || program.isEmpty()) {
        m_problem = program.isEmpty() ? QStringLiteral("noRclone") : QString();
        appendLog(tr("Run this in a terminal: rclone config reconnect \"%1\"").arg(m_remotes.at(m_current).name));
        emit stateChanged();
        return;
    }
    const QString script = QStringLiteral(
        "\"$1\" config reconnect \"$2\"; echo; printf '%s' \"$3\"; read -r _");
    QProcess::startDetached(terminal, {"sh", "-c", script, "sh", program, m_remotes.at(m_current).name,
                                       tr("Press Enter to close, then test the connection in Stash.")});
    appendLog(tr("Opened a terminal to reconnect %1. When you've signed in, press T to test.")
                  .arg(m_remotes.at(m_current).name));
}

void Backend::openPath(const QString &path) {
    if (QFileInfo::exists(path))
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    else
        appendLog(tr("%1 doesn't exist yet.").arg(path));
}

QString Backend::formatBytes(double bytes) const {
    return QLocale().formattedDataSize(qint64(bytes), 1, QLocale::DataSizeTraditionalFormat);
}

QString Backend::ago(const QString &iso, const QDateTime &now, const QString &) const {
    const QDateTime time = QDateTime::fromString(iso, Qt::ISODate);
    if (!time.isValid())
        return tr("never");
    const qint64 minutes = time.secsTo(now) / 60;
    if (minutes < 1)
        return tr("just now");
    if (minutes < 60)
        return tr("%n minutes ago", "", int(minutes));
    if (minutes < 60 * 24)
        return tr("%n hours ago", "", int(minutes / 60));
    if (minutes < 60 * 24 * 45)
        return tr("%n days ago", "", int(minutes / (60 * 24)));
    return QLocale().toString(time.date(), QLocale::ShortFormat);
}

// The activity pane starts with the end of the remote's log, so the window
// shows what the last runs did even after a restart, or a CLI run.
void Backend::loadLogTail(const Remote &remote) {
    m_log.clear();
    QFile file(remote.logFile);
    if (file.open(QIODevice::ReadOnly)) {
        if (file.size() > 64 * 1024)
            file.seek(file.size() - 64 * 1024);
        QStringList lines = QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts);
        if (file.pos() > 0 && file.size() > 64 * 1024 && !lines.isEmpty())
            lines.removeFirst();  // most likely cut in half by the seek
        m_log = lines.mid(qMax(0, int(lines.size()) - kLogLines));
        // Logs written before the timestamp format settled used ISO's "T".
        for (QString &line : m_log)
            if (line.size() > 10 && line.at(10) == 'T')
                line[10] = ' ';
    }
    emit logChanged();
}
