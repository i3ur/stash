#pragma once

#include <QDateTime>
#include <QFileSystemWatcher>
#include <QObject>
#include <QTimer>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <memory>

#include "job.h"

// The window's state: the remotes, the selected one's last results and
// archives, and the one rclone job that may be running.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList remotes READ remotes NOTIFY remotesChanged)
    Q_PROPERTY(int current READ current NOTIFY currentChanged)
    Q_PROPERTY(QVariantMap remote READ remote NOTIFY currentChanged)
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)
    Q_PROPERTY(QVariantList archives READ archives NOTIFY stateChanged)
    Q_PROPERTY(bool mirrorExists READ mirrorExists NOTIFY stateChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY stateChanged)
    Q_PROPERTY(QString problemMessage READ problemMessage NOTIFY stateChanged)
    Q_PROPERTY(QStringList warnings READ warnings NOTIFY stateChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString runningKind READ runningKind NOTIFY runningChanged)
    Q_PROPERTY(QString runningRemote READ runningRemote NOTIFY runningChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString currentFile READ currentFile NOTIFY progressChanged)
    Q_PROPERTY(int copied READ copied NOTIFY progressChanged)
    Q_PROPERTY(QStringList log READ log NOTIFY logChanged)
    Q_PROPERTY(QString root READ root CONSTANT)
    Q_PROPERTY(QDateTime now READ now NOTIFY nowChanged)

public:
    explicit Backend(const QString &root = {}, QObject *parent = nullptr);
    ~Backend() override;

    QVariantList remotes() const;
    int current() const { return m_current; }
    QVariantMap remote() const;
    QVariantMap state() const { return m_state; }
    QVariantList archives() const { return m_archives; }
    bool mirrorExists() const;
    QString problem() const { return m_problem; }
    QString problemMessage() const;
    QStringList warnings() const { return m_warnings; }
    bool running() const { return m_job && m_job->isRunning(); }
    QString runningKind() const { return running() ? Job::kindName(m_job->kind()) : QString(); }
    QString runningRemote() const { return running() ? m_job->remote().name : QString(); }
    double progress() const { return running() ? m_job->progress() : -1; }
    QString currentFile() const { return running() ? m_job->currentFile() : QString(); }
    int copied() const { return running() ? m_job->copied() : 0; }
    QStringList log() const { return m_log; }
    QString root() const { return m_root; }
    QDateTime now() const { return m_now; }

    // For tests: use these remotes instead of asking rclone.
    void setRemotes(const QList<Remote> &remotes);

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void select(int index);
    Q_INVOKABLE void run(const QString &kind);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void reconnect();
    Q_INVOKABLE void openPath(const QString &path);
    Q_INVOKABLE QString formatBytes(double bytes) const;
    // "5 minutes ago". QML passes now and the language so the binding
    // re-renders as time passes and when the Omarchy language changes.
    Q_INVOKABLE QString ago(const QString &iso, const QDateTime &now, const QString &language = {}) const;

signals:
    void remotesChanged();
    void currentChanged();
    void stateChanged();
    void runningChanged();
    void progressChanged();
    void logChanged();
    void nowChanged();

private:
    void loadCurrent();
    void appendLog(const QString &line);
    void flushUpdates();
    void loadLogTail(const Remote &remote);
    void watchState();
    int preferredIndex() const;

    QString m_root;
    QList<Remote> m_remotes;
    QString m_listError;
    int m_current = -1;
    QVariantMap m_state;
    QVariantList m_archives;
    QString m_problem;
    QStringList m_warnings;
    QStringList m_log;
    std::unique_ptr<Job> m_job;
    QDateTime m_now = QDateTime::currentDateTime();
    QTimer m_clock;
    QTimer m_flush;
    bool m_logPending = false;
    bool m_progressPending = false;
    static constexpr int kLogLines = 300;
    QFileSystemWatcher m_watcher;
    QTimer m_stateDebounce;
};
