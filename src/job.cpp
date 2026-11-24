#include "job.h"

#include "disks.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

Remote Remote::make(const QString &name, const QString &type, const QString &root) {
    Remote r;
    r.name = name.endsWith(':') ? name : name + ':';
    r.type = type;
    r.slug = slugFor(r.name);
    r.root = root;
    r.mirror = root + "/" + r.slug + "-current";
    r.archiveRoot = root + "/" + r.slug + "-archive";
    r.logFile = root + "/logs/" + r.slug + "-backup.log";
    r.stateFile = root + "/logs/" + r.slug + "-last.json";
    r.lockFile = root + "/logs/" + r.slug + ".lock";
    return r;
}

Remote Remote::forExport(const QString &root, const QString &target, bool safeNames) {
    Remote r;
    r.type = "export";
    r.name = exportCopyPath(target);
    r.slug = "export";
    r.root = root;
    r.mirror = exportCopyPath(target);
    r.archiveRoot = exportReplacedPath(target);
    r.logFile = root + "/logs/export.log";
    r.stateFile = root + "/logs/export-last.json";
    r.lockFile = root + "/logs/export.lock";
    r.safeNames = safeNames;
    return r;
}

// "gdrive:" becomes "gdrive", matching folders made by hand before Stash, and a
// name like "My Drive:" becomes "my-drive", which a shell can use unquoted.
QString Remote::slugFor(const QString &name) {
    QString slug = name.toLower();
    if (slug.endsWith(':'))
        slug.chop(1);
    slug.replace(QRegularExpression("[^a-z0-9]+"), "-");
    while (slug.startsWith('-')) slug.remove(0, 1);
    while (slug.endsWith('-')) slug.chop(1);
    return slug.isEmpty() ? QStringLiteral("remote") : slug;
}

QJsonObject Remote::toJson() const {
    return {{"name", name}, {"type", type}, {"slug", slug}, {"mirror", mirror},
            {"archive", archiveRoot}, {"log", logFile}};
}

QString defaultBackupsRoot() {
    const QString env = qEnvironmentVariable("STASH_ROOT");
    return env.isEmpty() ? QDir::homePath() + "/Backups" : QDir(env).absolutePath();
}

QString rcloneProgram() {
    const QString env = qEnvironmentVariable("STASH_RCLONE");
    return env.isEmpty() ? QStandardPaths::findExecutable("rclone") : env;
}

QList<Remote> parseRemotes(const QString &output, const QString &root) {
    QList<Remote> remotes;
    // Names may contain spaces ("PI GDrive:"), so split at the last colon
    // that is followed by whitespace and a type.
    static const QRegularExpression line(R"(^(.+:)\s+(\S+)\s*$)");
    for (const QString &raw : output.split('\n', Qt::SkipEmptyParts)) {
        const auto match = line.match(raw.trimmed());
        if (match.hasMatch())
            remotes << Remote::make(match.captured(1), match.captured(2), root);
        else if (raw.trimmed().endsWith(':'))
            remotes << Remote::make(raw.trimmed(), {}, root);
    }
    return remotes;
}

QList<Remote> listRemotes(const QString &root, QString *error) {
    const QString program = rcloneProgram();
    if (program.isEmpty()) {
        if (error) *error = "noRclone";
        return {};
    }
    QProcess process;
    process.start(program, {"listremotes", "--long"});
    if (!process.waitForFinished(15000) || process.exitCode() != 0) {
        if (error) *error = Job::problemFor(QString::fromUtf8(process.readAllStandardError()));
        if (error && error->isEmpty()) *error = "failed";
        return {};
    }
    return parseRemotes(QString::fromUtf8(process.readAllStandardOutput()), root);
}

QJsonObject loadState(const Remote &remote) {
    QFile file(remote.stateFile);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

// Written beside the target and renamed over it, so a crash mid-write never
// leaves a half-written state file.
bool saveResult(const Remote &remote, const QJsonObject &result) {
    QJsonObject state = loadState(remote);
    state[result.value("kind").toString()] = result;
    QDir().mkpath(QFileInfo(remote.stateFile).absolutePath());
    QSaveFile file(remote.stateFile);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(state).toJson());
    return file.commit();
}

QJsonArray listArchives(const Remote &remote) {
    QJsonArray archives;
    QDir dir(remote.archiveRoot);
    const auto entries = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    for (const QFileInfo &entry : entries) {
        qint64 bytes = 0;
        int files = 0;
        QDirIterator it(entry.absoluteFilePath(), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            bytes += it.fileInfo().size();
            ++files;
        }
        archives.append(QJsonObject{{"name", entry.fileName()}, {"path", entry.absoluteFilePath()},
                                    {"files", files}, {"bytes", double(bytes)}});
    }
    return archives;
}

Job::Job(Kind kind, const Remote &remote, QObject *parent)
    : QObject(parent), m_kind(kind), m_remote(remote) {
    m_killTimer.setSingleShot(true);
    m_killTimer.setInterval(4000);
    connect(&m_killTimer, &QTimer::timeout, &m_process, &QProcess::kill);
    connect(&m_process, &QProcess::readyReadStandardError, this, [this] {
        m_stderr += m_process.readAllStandardError();
        qsizetype newline;
        while ((newline = m_stderr.indexOf('\n')) >= 0) {
            feed(m_stderr.left(newline));
            m_stderr.remove(0, newline + 1);
        }
    });
    connect(&m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (!m_stderr.isEmpty())
            feed(m_stderr);
        m_stderr.clear();
        if (code == 0 && status == QProcess::NormalExit && !m_cancelled && m_step + 1 < m_steps.size()) {
            ++m_step;
            m_stats = {};
            note(QCoreApplication::translate("Job", "Copied. Comparing every file on the disk with the original…"));
            emit stepChanged();
            emit progressChanged();
            m_process.start(m_program, m_steps.at(m_step));
            return;
        }
        finish(code, status != QProcess::NormalExit);
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            fail("noRclone");
    });
}

Job::~Job() {
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(2000);
    }
}

QString Job::kindName(Kind kind) {
    switch (kind) {
    case Backup: return "backup";
    case DryRun: return "dryrun";
    case Check: return "check";
    case Connect: return "connect";
    case Export: return "export";
    }
    return {};
}

bool Job::kindFromName(const QString &name, Kind *kind) {
    // Export is left out: it needs a disk, not a remote (Backend::exportTo).
    for (Kind k : {Backup, DryRun, Check, Connect})
        if (kindName(k) == name) {
            *kind = k;
            return true;
        }
    return false;
}

// rclone's own encoding for Windows file systems: characters Drive allows
// but FAT, exFAT and NTFS don't are stored as look-alike Unicode characters.
static const char *kWindowsNames =
    "Slash,LtGt,DoubleQuote,Colon,Question,Asterisk,Pipe,BackSlash,Ctl,RightSpace,RightPeriod,InvalidUtf8,Dot";

QStringList Job::arguments(Kind kind, const Remote &remote, const QDateTime &now) {
    return steps(kind, remote, now).value(0);
}

QList<QStringList> Job::steps(Kind kind, const Remote &remote, const QDateTime &now) {
    const QStringList logging{"--use-json-log", "-v"};
    switch (kind) {
    case Export: {
        // copy, never sync: nothing on the disk is ever deleted, so a file
        // lost from ~/Backups survives there. A file the copy would replace
        // moves into Backups-replaced first. Then every file is compared by
        // checksum, which reads both copies in full.
        const QString prefix = remote.safeNames ? QString(":local,encoding='%1':").arg(kWindowsNames) : QString();
        const QStringList filters{"--exclude", "/logs/export*", "--exclude", "*.lock"};
        const QStringList copy = QStringList{"copy", remote.root, prefix + remote.mirror,
                                             "--backup-dir", prefix + remote.archiveRoot + "/" + now.toString("yyyy-MM-dd_HHmmss"),
                                             "--stats", "1s"} + filters + logging;
        const QStringList check = QStringList{"check", remote.root, prefix + remote.mirror, "--one-way",
                                              "--stats", "1s"} + filters + logging;
        return {copy, check};
    }
    case Backup:
    case DryRun: {
        // sync makes the mirror match Drive exactly, but nothing is lost
        // locally: whatever Drive changed or deleted moves into a timestamped
        // archive folder first. The time is part of the name so two backups
        // on one day never overwrite each other's archive.
        QStringList args{"sync", remote.name, remote.mirror,
                         "--backup-dir", remote.archiveRoot + "/" + now.toString("yyyy-MM-dd_HHmmss"),
                         "--drive-acknowledge-abuse", "--stats", "1s"};
        if (kind == DryRun)
            args << "--dry-run";
        return {args + logging};
    }
    case Check:
        // One-way and by size: every file on Drive
        // must be in the mirror; Google Docs export sizes are skipped by rclone.
        return {QStringList{"check", remote.name, remote.mirror, "--size-only", "--one-way"} + logging};
    case Connect:
        return {QStringList{"about", remote.name, "--json", "--use-json-log"}};
    }
    return {};
}

bool Job::lockHeld(const QString &path) {
    if (!QFileInfo::exists(path))
        return false;
    QLockFile lock(path);
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0))
        return true;
    lock.unlock();
    return false;
}

QString Job::problemFor(const QString &text) {
    if (text.contains("invalid_grant") || text.contains("empty token found")
        || text.contains("config reconnect") || text.contains("token expired"))
        return "reconnect";
    if (text.contains("didn't find section in config file"))
        return "unknownRemote";
    if (text.contains("no such host") || text.contains("network is unreachable")
        || text.contains("dial tcp") || text.contains("i/o timeout"))
        return "offline";
    if (text.contains("no space left on device"))
        return "diskFull";
    if (text.contains("rateLimitExceeded") || text.contains("userRateLimitExceeded"))
        return "rateLimited";
    if (text.contains("read-only file system") || text.contains("permission denied"))
        return "readOnlyTarget";
    return {};
}

QString Job::problemMessage(const QString &code, const QString &remote) {
    auto tr = [](const char *s) { return QCoreApplication::translate("Job", s); };
    if (code == "reconnect")
        return tr("The login for %1 has expired or was never completed. Reconnect it, sign in in the browser, then try again.").arg(remote);
    if (code == "sharedClient")
        return tr("%1 uses rclone's shared Google client, which stops working during 2026. Set up your own client ID: https://rclone.org/drive/#making-your-own-client-id").arg(remote);
    if (code == "unknownRemote")
        return tr("rclone has no remote called %1.").arg(remote);
    if (code == "offline")
        return tr("Google Drive can't be reached. Check the network connection.");
    if (code == "diskFull")
        return tr("The disk is full. Free some space, then run the backup again.");
    if (code == "rateLimited")
        return tr("Google is rate-limiting this account. Wait a while, then run the backup again.");
    if (code == "noRclone")
        return tr("rclone isn't installed. Install it with: omarchy-pkg-add rclone");
    if (code == "busy")
        return tr("Another backup of %1 is already running.").arg(remote);
    if (code == "differences")
        return tr("The mirror doesn't match Drive. Run a backup, then check again.");
    if (code == "duplicates")
        return tr("Some folders on Drive hold two files with the same name; only one of each was copied. Run: rclone dedupe list %1").arg(remote);
    if (code == "noTarget")
        return tr("%1 isn't there. Plug the disk in, or check the folder.").arg(remote);
    if (code == "insideBackups")
        return tr("The copy can't go inside the backups folder, or the backups folder inside it.");
    if (code == "sameDisk")
        return tr("%1 is on the same disk as the backups, so it would be lost with them. Export to a separate disk.").arg(remote);
    if (code == "readOnlyTarget")
        return tr("Stash can't write to %1.").arg(remote);
    if (code == "exportDifferences")
        return tr("The copy on the disk doesn't match the backups. Export again; if it still differs, the disk may be failing.");
    if (code == "exportRunning")
        return tr("An export to a disk is running. Wait for it to finish.");
    if (code == "backupRunning")
        return tr("A backup is running. Export when it has finished.");
    if (code == "notEncrypted")
        return tr("The disk isn't encrypted. Anyone who finds it can read the backups.");
    if (code == "cancelled")
        return tr("Cancelled.");
    if (code == "failed")
        return tr("rclone failed. The log has the details.");
    return {};
}

double Job::progress() const {
    const double total = m_stats.value("totalBytes").toDouble();
    if (total > 0)
        return qBound(0.0, m_stats.value("bytes").toDouble() / total, 1.0);
    const double transfers = m_stats.value("totalTransfers").toDouble();
    if (transfers > 0)
        return qBound(0.0, m_stats.value("transfers").toDouble() / transfers, 1.0);
    const double checks = m_stats.value("totalChecks").toDouble();
    if (checks > 0)
        return qBound(0.0, m_stats.value("checks").toDouble() / checks, 1.0);
    return -1;
}

void Job::start() {
    if (m_running)
        return;
    m_running = true;
    m_started = QDateTime::currentDateTime();
    QDir().mkpath(m_remote.root + "/logs");

    // A GUI and an agent on the command line must not sync the same mirror
    // at once. Connection tests only read, so they skip the lock.
    if (m_kind != Connect) {
        m_lock = std::make_unique<QLockFile>(m_remote.lockFile);
        m_lock->setStaleLockTime(0);
        if (!m_lock->tryLock(0)) {
            m_lock.reset();
            fail("busy");
            return;
        }
        // An export reads every mirror, so it waits for backups, and they
        // wait for it; otherwise the export's check would find differences.
        if (m_remote.isExport()) {
            const auto locks = QDir(m_remote.root + "/logs").entryInfoList({"*.lock"}, QDir::Files);
            for (const QFileInfo &lock : locks)
                if (lock.absoluteFilePath() != m_remote.lockFile && lockHeld(lock.absoluteFilePath())) {
                    fail("backupRunning");
                    return;
                }
        } else if (lockHeld(m_remote.root + "/logs/export.lock")) {
            fail("exportRunning");
            return;
        }
    }

    const QString program = rcloneProgram();
    if (program.isEmpty()) {
        fail("noRclone");
        return;
    }

    m_program = program;
    m_steps = steps(m_kind, m_remote, m_started);
    const QStringList args = m_steps.value(0);
    const int backupDir = args.indexOf("--backup-dir");
    if (backupDir >= 0 && (m_kind == Backup || m_kind == Export))
        m_archive = args.value(backupDir + 1);

    // The window tests the connection every time a remote is selected, so a
    // test only reaches the log when it fails (see finish()).
    m_log.setFileName(m_remote.logFile);
    if (m_kind != Connect) {
        if (!m_log.open(QIODevice::Append | QIODevice::Text))
            emit lineAdded(QCoreApplication::translate("Job", "Can't write the log at %1.").arg(m_remote.logFile));
        log(QString("==== %1 %2 started").arg(kindName(m_kind), m_remote.name));
    }
    m_process.start(program, args);
}

void Job::cancel() {
    if (!m_running || m_process.state() == QProcess::NotRunning)
        return;
    m_cancelled = true;
    m_process.terminate();
    m_killTimer.start();
}

void Job::feed(const QByteArray &raw) {
    const QByteArray line = raw.trimmed();
    if (line.isEmpty())
        return;
    const QJsonObject entry = QJsonDocument::fromJson(line).object();
    if (entry.isEmpty()) {
        if (m_problemText.size() < 256 * 1024)
            m_problemText += QString::fromUtf8(line) + '\n';
        note(QString::fromUtf8(line));
        return;
    }

    if (entry.contains("stats")) {
        m_stats = entry.value("stats").toObject();
        emit progressChanged();
        return;
    }

    const QString msg = entry.value("msg").toString();
    const QString object = entry.value("object").toString();
    const QString level = entry.value("level").toString();
    const QString skipped = entry.value("skipped").toString();
    // Only what can explain a failure is kept for problemFor(); keeping every
    // file line of a big Drive would grow without bound.
    if ((level != "info" && skipped.isEmpty() && !msg.startsWith("Copied")) || msg.contains("client_id"))
        if (m_problemText.size() < 256 * 1024)
            m_problemText += msg + '\n';

    QString text;
    static const QRegularExpression count(R"((\d+) (differences found|matching files))");
    const auto counted = count.match(msg);
    if (msg.startsWith("Copied") || skipped == "copy") {
        ++m_copied;
        m_currentFile = object;
        text = (skipped.isEmpty() ? QCoreApplication::translate("Job", "Copied %1")
                                  : QCoreApplication::translate("Job", "Would copy %1")).arg(object);
        emit progressChanged();
    } else if (msg.startsWith("Moved (server-side)") || skipped == "move into backup dir"
               || skipped == "move") {
        // The mirror is local, so every move is into the archive. rclone says
        // "Moved into backup dir" only for deleted files, and a replaced
        // file's old copy shows up only as this server-side move.
        ++m_archived;
        if (m_kind == Export)
            text = QCoreApplication::translate("Job", "Replaced %1; the old copy is kept in Backups-replaced").arg(object);
        else
            text = (skipped.isEmpty() ? QCoreApplication::translate("Job", "Archived %1")
                                      : QCoreApplication::translate("Job", "Would archive %1")).arg(object);
    } else if (msg.startsWith("Duplicate object found")) {
        m_duplicates << object;
        text = QCoreApplication::translate("Job", "Duplicate name on Drive, copied only one: %1").arg(object);
    } else if (counted.hasMatch()) {
        (counted.captured(2) == "matching files" ? m_matching : m_differences) = counted.captured(1).toInt();
        text = msg;
    } else if (msg == "Moved into backup dir" || msg.startsWith("Set directory")
               || skipped == "set directory modification time" || msg.contains("shared Google Drive client_id")) {
        // Bookkeeping that the line before or after already says, or the
        // client ID notice, which the window shows as a banner instead.
        if (msg.contains("client_id"))
            log(msg);
        return;
    } else if (level == "error" || level == "critical") {
        const QString error = object.isEmpty() ? msg : object + ": " + msg;
        ++m_errorCount;
        if (m_errors.size() < 200)
            m_errors << error;
        text = error;
    } else {
        text = object.isEmpty() ? msg : object + ": " + msg;
    }
    note(text);
}

void Job::note(const QString &text) {
    log(text);
    emit lineAdded(text);
}

void Job::log(const QString &text) {
    if (m_log.isOpen()) {
        m_log.write((QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss") + "  " + text + '\n').toUtf8());
        m_log.flush();
    }
}

void Job::fail(const QString &problem) {
    if (!m_running)
        return;
    m_forcedProblem = problem;
    finish(-1, false);
}

void Job::finish(int exitCode, bool crashed) {
    if (!m_running)
        return;
    m_running = false;
    m_killTimer.stop();

    QJsonObject result{
        {"kind", kindName(m_kind)},
        {"remote", m_remote.name},
        {"started", m_started.toString(Qt::ISODate)},
        {"finished", QDateTime::currentDateTime().toString(Qt::ISODate)},
        {"exitCode", exitCode},
    };

    bool ok = exitCode == 0 && !crashed && !m_cancelled;
    if (m_kind == Connect) {
        const QJsonObject about = QJsonDocument::fromJson(m_process.readAllStandardOutput()).object();
        if (about.isEmpty())
            ok = false;
        else
            result["storage"] = about;
    } else if (m_kind == Export) {
        result["copy"] = m_remote.mirror;
        result["copied"] = m_copied;
        result["replaced"] = m_archived;
        if (m_archived > 0)
            result["replacedTo"] = QString(m_archive).remove(QRegularExpression("^:local,[^/]*"));
        result["differences"] = m_differences;
        result["matching"] = m_differences >= 0 && m_matching < 0 ? 0 : m_matching;
        result["errors"] = QJsonArray::fromStringList(m_errors.mid(0, 50));
        result["errorCount"] = m_errorCount;
        if (!m_stats.isEmpty())
            result["stats"] = m_stats;
        for (auto it = m_extra.begin(); it != m_extra.end(); ++it)
            result[it.key()] = it.value();
    } else {
        result["mirror"] = m_remote.mirror;
        result["copied"] = m_copied;
        result["archived"] = m_archived;
        result["errors"] = QJsonArray::fromStringList(m_errors.mid(0, 50));
        result["errorCount"] = m_errorCount;
        result["duplicates"] = QJsonArray::fromStringList(m_duplicates);
        if (!m_stats.isEmpty())
            result["stats"] = m_stats;
        if (m_kind == Backup && m_archived > 0)
            result["archive"] = m_archive;
        if (m_kind == Check) {
            // rclone leaves out the "matching" line when nothing matched.
            result["differences"] = m_differences;
            result["matching"] = m_differences >= 0 && m_matching < 0 ? 0 : m_matching;
        }
    }
    result["ok"] = ok;

    QString problem;
    if (!m_forcedProblem.isEmpty())
        problem = m_forcedProblem;
    else if (m_cancelled)
        problem = "cancelled";
    else if (!ok)
        problem = problemFor(m_problemText);
    if (!ok && problem.isEmpty())
        problem = m_kind == Check && m_differences > 0 ? "differences"
                : m_kind == Export && m_differences > 0 ? "exportDifferences" : "failed";
    if (m_kind == Export && problem == "busy")
        problem = "exportRunning";
    if (!problem.isEmpty()) {
        result["problem"] = problem;
        result["message"] = problemMessage(problem, m_remote.name);
    }
    QStringList warnings;
    if (m_problemText.contains("shared Google Drive client_id"))
        warnings << "sharedClient";
    if (!m_duplicates.isEmpty())
        warnings << "duplicates";
    if (m_kind == Export && m_extra.value("encrypted") == QJsonValue(false))
        warnings << "notEncrypted";
    if (!warnings.isEmpty())
        result["warnings"] = QJsonArray::fromStringList(warnings);

    m_result = result;
    if (m_kind == Connect && !ok && m_log.open(QIODevice::Append | QIODevice::Text))
        log(m_problemText.trimmed().section('\n', -1));
    log(QString("==== %1 %2 %3").arg(kindName(m_kind), m_remote.name,
                                       ok ? QStringLiteral("finished") : "failed: " + problem));
    m_log.close();
    m_lock.reset();
    // A failed run is worth remembering, but a cancelled one, or one that
    // never started because another was running, must not replace the last
    // real result.
    static const QStringList notRun{"busy", "exportRunning", "backupRunning"};
    if (!m_cancelled && !notRun.contains(m_forcedProblem))
        saveResult(m_remote, m_result);
    emit finished(ok);
}
