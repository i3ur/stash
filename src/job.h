#pragma once

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QLockFile>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <memory>

// One rclone remote and where its backup lives on disk: "gdrive:" mirrors
// into gdrive-current and keeps whatever changed or vanished on Drive under
// gdrive-archive/<stamp>.
struct Remote {
    QString name;  // as rclone lists it, with the colon: "PI GDrive:"
    QString type;  // rclone backend: "drive", "s3", ...
    QString slug;  // file-name-safe: "pi-gdrive"
    QString root;
    QString mirror;
    QString archiveRoot;
    QString logFile;
    QString stateFile;
    QString lockFile;
    bool safeNames = false;  // export to a Windows file system (see Disk)

    static Remote make(const QString &name, const QString &type, const QString &root);
    // The whole backups folder as the source of an export to target: the
    // copy goes to target/Backups, files it replaces to Backups-replaced,
    // and the log and result stay in root/logs as export.log/export-last.json.
    static Remote forExport(const QString &root, const QString &target, bool safeNames = false);
    bool isExport() const { return type == QLatin1String("export"); }
    static QString slugFor(const QString &name);
    bool isValid() const { return !name.isEmpty(); }
    QJsonObject toJson() const;
};

// ~/Backups unless STASH_ROOT says otherwise (tests, or a backup disk).
QString defaultBackupsRoot();
// rclone from PATH unless STASH_RCLONE points somewhere else (tests).
QString rcloneProgram();
// Parses `rclone listremotes --long`.
QList<Remote> parseRemotes(const QString &output, const QString &root);
// Runs `rclone listremotes --long` and parses it; error is set on failure.
QList<Remote> listRemotes(const QString &root, QString *error = nullptr);

// The last result of each kind of job, as stored in <root>/logs/<slug>-last.json.
QJsonObject loadState(const Remote &remote);
bool saveResult(const Remote &remote, const QJsonObject &result);
// Archive folders, newest first, with their file counts and sizes.
QJsonArray listArchives(const Remote &remote);

// One rclone run. The GUI drives it from the event loop; the command line
// runs a local event loop around it. Every run appends to the remote's log.
class Job : public QObject {
    Q_OBJECT

public:
    enum Kind { Backup, DryRun, Check, Connect, Export };
    Q_ENUM(Kind)

    Job(Kind kind, const Remote &remote, QObject *parent = nullptr);
    ~Job() override;

    static QString kindName(Kind kind);
    static bool kindFromName(const QString &name, Kind *kind);
    static QStringList arguments(Kind kind, const Remote &remote, const QDateTime &now);
    // The rclone runs a job makes, one after another; an export copies, then
    // verifies the copy. arguments() is the first of them.
    static QList<QStringList> steps(Kind kind, const Remote &remote, const QDateTime &now);
    // Whether another Stash process holds the lock file at path.
    static bool lockHeld(const QString &path);
    // Maps rclone's error text to a short code the GUI and CLI explain.
    static QString problemFor(const QString &text);
    static QString problemMessage(const QString &code, const QString &remote);

    Kind kind() const { return m_kind; }
    const Remote &remote() const { return m_remote; }
    bool isRunning() const { return m_running; }
    double progress() const;
    QString currentFile() const { return m_currentFile; }
    int copied() const { return m_copied; }
    int archived() const { return m_archived; }
    // 0 while an export copies, 1 while it verifies the copy.
    int step() const { return m_step; }
    // Fields added to the result, such as the disk's label for an export.
    void setExtra(const QJsonObject &extra) { m_extra = extra; }
    QJsonObject extra() const { return m_extra; }
    QJsonObject result() const { return m_result; }

    void start();
    void cancel();
    // Parses one line of rclone's JSON log. Public so tests can feed it.
    void feed(const QByteArray &line);

signals:
    void lineAdded(const QString &text);
    void progressChanged();
    void stepChanged();
    void finished(bool ok);

private:
    void finish(int exitCode, bool crashed);
    void fail(const QString &problem);
    void log(const QString &text);
    void note(const QString &text);

    Kind m_kind;
    Remote m_remote;
    QProcess m_process;
    QTimer m_killTimer;
    QFile m_log;
    std::unique_ptr<QLockFile> m_lock;
    QByteArray m_stderr;
    QString m_problemText;
    QString m_forcedProblem;
    QString m_currentFile;
    QString m_archive;
    QDateTime m_started;
    QList<QStringList> m_steps;
    int m_step = 0;
    QString m_program;
    QJsonObject m_extra;
    bool m_running = false;
    bool m_cancelled = false;

    int m_copied = 0;
    int m_archived = 0;
    int m_errorCount = 0;
    int m_differences = -1;
    int m_matching = -1;
    QStringList m_duplicates;
    QStringList m_errors;
    QJsonObject m_stats;
    QJsonObject m_result;
};
