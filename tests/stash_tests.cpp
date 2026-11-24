#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QLockFile>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "disks.h"
#include "job.h"
#include "theme.h"
#include "translator.h"

class StashTests : public QObject {
    Q_OBJECT

private slots:
    void slugsAreShellSafe()
    {
        QCOMPARE(Remote::slugFor("gdrive:"), QString("gdrive"));
        QCOMPARE(Remote::slugFor("PI GDrive:"), QString("pi-gdrive"));
        QCOMPARE(Remote::slugFor("::"), QString("remote"));
    }

    void pathsFollowTheUsersNotes()
    {
        const Remote r = Remote::make("gdrive:", "drive", "/b");
        QCOMPARE(r.mirror, QString("/b/gdrive-current"));
        QCOMPARE(r.archiveRoot, QString("/b/gdrive-archive"));
        QCOMPARE(r.logFile, QString("/b/logs/gdrive-backup.log"));
    }

    void parsesRemotesWithSpaces()
    {
        const auto remotes = parseRemotes("PI GDrive: drive \ngdrive:    drive\nbare:\n", "/b");
        QCOMPARE(remotes.size(), 3);
        QCOMPARE(remotes.at(0).name, QString("PI GDrive:"));
        QCOMPARE(remotes.at(0).type, QString("drive"));
        QCOMPARE(remotes.at(1).name, QString("gdrive:"));
        QCOMPARE(remotes.at(2).name, QString("bare:"));
    }

    void backupKeepsWhatDriveDropped()
    {
        const Remote r = Remote::make("gdrive:", "drive", "/b");
        const QDateTime now(QDate(2026, 11, 24), QTime(9, 5, 7));
        const QStringList args = Job::arguments(Job::Backup, r, now);
        QCOMPARE(args.mid(0, 3), (QStringList{"sync", "gdrive:", "/b/gdrive-current"}));
        QCOMPARE(args.at(args.indexOf("--backup-dir") + 1), QString("/b/gdrive-archive/2026-11-24_090507"));
        QVERIFY(!args.contains("--dry-run"));
        QVERIFY(Job::arguments(Job::DryRun, r, now).contains("--dry-run"));
        // Nothing ever writes to the remote: the remote is always the source.
        for (auto kind : {Job::Backup, Job::DryRun, Job::Check})
            QCOMPARE(Job::arguments(kind, r, now).at(1), QString("gdrive:"));
    }

    void recognisesProblems()
    {
        QCOMPARE(Job::problemFor("couldn't fetch token: invalid_grant: maybe token expired?"), QString("reconnect"));
        QCOMPARE(Job::problemFor("empty token found - please run \"rclone config reconnect x:\""), QString("reconnect"));
        QCOMPARE(Job::problemFor("dial tcp: lookup www.googleapis.com: no such host"), QString("offline"));
        QCOMPARE(Job::problemFor("didn't find section in config file"), QString("unknownRemote"));
        QCOMPARE(Job::problemFor("all fine"), QString());
    }

    void countsCopiesArchivesAndDuplicates()
    {
        Job job(Job::Backup, Remote::make("gdrive:", "drive", "/nonexistent"));
        job.feed(R"j({"level":"info","msg":"Copied (new)","object":"a.pdf"})j");
        job.feed(R"j({"level":"info","msg":"Copied (replaced existing)","object":"b.pdf"})j");
        job.feed(R"j({"level":"info","msg":"Moved (server-side)","object":"old.pdf"})j");
        job.feed(R"j({"level":"info","msg":"Moved into backup dir","object":"old.pdf"})j");
        job.feed(R"j({"level":"notice","msg":"Duplicate object found in source - ignoring","object":"Tax/x.pdf"})j");
        job.feed(R"j({"level":"info","msg":"x","stats":{"bytes":50,"totalBytes":200}})j");
        QCOMPARE(job.copied(), 2);
        QCOMPARE(job.archived(), 1);
        QCOMPARE(job.progress(), 0.25);
    }

    void runsABackupAndRemembersIt()
    {
        QTemporaryDir dir;
        const QString rclone = fakeRclone(dir.path(),
            R"j({"level":"info","msg":"Copied (new)","object":"a.pdf"})j" "\n"
            R"j({"level":"info","msg":"Moved (server-side)","object":"gone.pdf"})j" "\n", 0);
        qputenv("STASH_RCLONE", rclone.toUtf8());
        const Remote r = Remote::make("gdrive:", "drive", dir.path());

        Job job(Job::Backup, r);
        QSignalSpy done(&job, &Job::finished);
        job.start();
        QVERIFY(done.wait(5000));
        QCOMPARE(done.first().first().toBool(), true);
        QCOMPARE(job.result().value("copied").toInt(), 1);
        QCOMPARE(job.result().value("archived").toInt(), 1);
        QVERIFY(job.result().value("archive").toString().startsWith(r.archiveRoot + "/"));

        const QJsonObject state = loadState(r);
        QCOMPARE(state.value("backup").toObject().value("ok").toBool(), true);
        QFile log(r.logFile);
        QVERIFY(log.open(QIODevice::ReadOnly));
        QVERIFY(log.readAll().contains("Copied a.pdf"));
        qunsetenv("STASH_RCLONE");
    }

    void expiredLoginIsReported()
    {
        QTemporaryDir dir;
        qputenv("STASH_RCLONE", fakeRclone(dir.path(),
            R"j({"level":"critical","msg":"Failed to create file system: couldn't fetch token: invalid_grant"})j" "\n"
            R"j({"level":"notice","msg":"This remote uses rclone's shared Google Drive client_id, which is being retired"})j" "\n", 1).toUtf8());
        Job job(Job::Connect, Remote::make("PI GDrive:", "drive", dir.path()));
        QSignalSpy done(&job, &Job::finished);
        job.start();
        QVERIFY(done.wait(5000));
        QCOMPARE(job.result().value("ok").toBool(), false);
        QCOMPARE(job.result().value("problem").toString(), QString("reconnect"));
        QCOMPARE(job.result().value("warnings").toArray().first().toString(), QString("sharedClient"));
        qunsetenv("STASH_RCLONE");
    }

    void oneBackupPerRemoteAtATime()
    {
        QTemporaryDir dir;
        qputenv("STASH_RCLONE", fakeRclone(dir.path(), "", 0).toUtf8());
        const Remote r = Remote::make("gdrive:", "drive", dir.path());
        QDir().mkpath(dir.path() + "/logs");
        saveResult(r, QJsonObject{{"kind", "backup"}, {"ok", true}, {"finished", "2026-11-01T10:00:00"}});
        QLockFile other(r.lockFile);
        QVERIFY(other.tryLock(0));

        Job job(Job::Backup, r);
        QSignalSpy done(&job, &Job::finished);
        job.start();
        QCOMPARE(done.size(), 1);
        QCOMPARE(job.result().value("problem").toString(), QString("busy"));
        // The refused run must not replace the last real result.
        QCOMPARE(loadState(r).value("backup").toObject().value("finished").toString(), QString("2026-11-01T10:00:00"));
        qunsetenv("STASH_RCLONE");
    }

    void exportNeverDeletesOnTheDisk()
    {
        const Remote r = Remote::forExport("/home/u/Backups", "/run/media/u/Disk");
        const auto steps = Job::steps(Job::Export, r, QDateTime(QDate(2026, 11, 24), QTime(9, 5, 7)));
        QCOMPARE(steps.size(), 2);
        // copy adds and replaces but never deletes; sync would delete on the disk.
        QCOMPARE(steps.at(0).first(), QString("copy"));
        QCOMPARE(steps.at(0).at(1), QString("/home/u/Backups"));
        QCOMPARE(steps.at(0).at(2), QString("/run/media/u/Disk/Backups"));
        const int dir = steps.at(0).indexOf("--backup-dir");
        QCOMPARE(steps.at(0).value(dir + 1), QString("/run/media/u/Disk/Backups-replaced/2026-11-24_090507"));
        QVERIFY(steps.at(0).contains("/logs/export*"));
        // The check compares checksums, not just sizes.
        QCOMPARE(steps.at(1).first(), QString("check"));
        QVERIFY(!steps.at(1).contains("--size-only"));
        QVERIFY(steps.at(1).contains("--one-way"));
        QCOMPARE(r.stateFile, QString("/home/u/Backups/logs/export-last.json"));

        const Remote windows = Remote::forExport("/home/u/Backups", "/run/media/u/STICK", true);
        const auto encoded = Job::steps(Job::Export, windows, QDateTime::currentDateTime());
        QVERIFY(encoded.at(0).at(2).startsWith(":local,encoding='"));
        QVERIFY(encoded.at(0).at(2).endsWith(":/run/media/u/STICK/Backups"));
        QCOMPARE(encoded.at(1).at(2), encoded.at(0).at(2));
    }

    void exportRefusesUnsafeTargets()
    {
        QTemporaryDir dir;
        const QString root = dir.path() + "/Backups";
        QDir().mkpath(root + "/logs");
        QDir().mkpath(dir.path() + "/disk");
        QCOMPARE(exportProblem(root, dir.path() + "/missing"), QString("noTarget"));
        QCOMPARE(exportProblem(root, root + "/logs"), QString("insideBackups"));
        QCOMPARE(exportProblem(root, dir.path()), QString("insideBackups"));
        qunsetenv("STASH_ALLOW_SAME_DISK");
        QCOMPARE(exportProblem(root, dir.path() + "/disk"), QString("sameDisk"));
        qputenv("STASH_ALLOW_SAME_DISK", "1");
        QCOMPARE(exportProblem(root, dir.path() + "/disk"), QString());
        qunsetenv("STASH_ALLOW_SAME_DISK");
    }

    void readsEncryptionFromLsblk()
    {
        QVERIFY(lsblkShowsEncryption("crypt\npart\ndisk\n"));
        QVERIFY(lsblkShowsEncryption("disk\npart\ncrypt\n"));
        QVERIFY(!lsblkShowsEncryption("part\ndisk\n"));
        QVERIFY(!lsblkShowsEncryption(""));
    }

    // Runs the real rclone on two folders: the copy keeps what the backups
    // lost, sets aside what it replaced, and verifies every file.
    void exportKeepsEverythingOnTheDisk()
    {
        if (QStandardPaths::findExecutable("rclone").isEmpty())
            QSKIP("rclone isn't installed");
        qunsetenv("STASH_RCLONE");
        qputenv("STASH_ALLOW_SAME_DISK", "1");
        QTemporaryDir dir;
        const QString root = dir.path() + "/Backups";
        const QString disk = dir.path() + "/disk";
        QDir().mkpath(root + "/gdrive-current/Tax");
        QDir().mkpath(disk);
        write(root + "/gdrive-current/Tax/2025.pdf", "first");
        write(root + "/gdrive-current/gone.txt", "only here");

        auto run = [&](const QDateTime &) {
            Job job(Job::Export, Remote::forExport(root, disk));
            job.setExtra(QJsonObject{{"label", "disk"}, {"encrypted", false}});
            QSignalSpy done(&job, &Job::finished);
            job.start();
            [&] { QVERIFY(done.wait(30000)); }();
            return job.result();
        };
        QJsonObject result = run({});
        QVERIFY2(result.value("ok").toBool(), qPrintable(result.value("message").toString()));
        QCOMPARE(result.value("copied").toInt(), 2);
        QCOMPARE(result.value("differences").toInt(), 0);
        QCOMPARE(result.value("matching").toInt(), 2);
        QCOMPARE(result.value("warnings").toArray().first().toString(), QString("notEncrypted"));

        QTest::qWait(1100);  // the next run's replaced folder gets its own second
        write(root + "/gdrive-current/Tax/2025.pdf", "second");
        QFile::remove(root + "/gdrive-current/gone.txt");
        result = run({});
        QVERIFY(result.value("ok").toBool());
        QCOMPARE(result.value("replaced").toInt(), 1);
        QFile copy(disk + "/Backups/gdrive-current/Tax/2025.pdf");
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QCOMPARE(copy.readAll(), QByteArray("second"));
        QVERIFY(QFile::exists(disk + "/Backups/gdrive-current/gone.txt"));
        QFile old(result.value("replacedTo").toString() + "/gdrive-current/Tax/2025.pdf");
        QVERIFY(old.open(QIODevice::ReadOnly));
        QCOMPARE(old.readAll(), QByteArray("first"));
        QCOMPARE(loadState(Remote::forExport(root, disk)).value("export").toObject().value("ok").toBool(), true);
        // Its own log and result stay out of the copy.
        QVERIFY(!QFile::exists(disk + "/Backups/logs/export.log"));
        qunsetenv("STASH_ALLOW_SAME_DISK");
    }

    void exportAndBackupsWaitForEachOther()
    {
        QTemporaryDir dir;
        qputenv("STASH_RCLONE", fakeRclone(dir.path(), "", 0).toUtf8());
        const Remote drive = Remote::make("gdrive:", "drive", dir.path());
        const Remote exported = Remote::forExport(dir.path(), dir.path() + "/../disk");
        QDir().mkpath(dir.path() + "/logs");
        {
            QLockFile backup(drive.lockFile);
            QVERIFY(backup.tryLock(0));
            Job job(Job::Export, exported);
            job.start();
            QCOMPARE(job.result().value("problem").toString(), QString("backupRunning"));
            QVERIFY(loadState(exported).isEmpty());
        }
        {
            QLockFile running(exported.lockFile);
            QVERIFY(running.tryLock(0));
            Job job(Job::Backup, drive);
            job.start();
            QCOMPARE(job.result().value("problem").toString(), QString("exportRunning"));
            QVERIFY(loadState(drive).isEmpty());
        }
        qunsetenv("STASH_RCLONE");
    }

    void listsArchivesNewestFirst()
    {
        QTemporaryDir dir;
        const Remote r = Remote::make("gdrive:", "drive", dir.path());
        for (const char *name : {"2026-11-01_100000", "2026-11-20_090000"}) {
            QDir().mkpath(r.archiveRoot + "/" + name + "/sub");
            QFile f(r.archiveRoot + "/" + name + "/sub/x.txt");
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("12345");
        }
        const QJsonArray archives = listArchives(r);
        QCOMPARE(archives.size(), 2);
        QCOMPARE(archives.at(0).toObject().value("name").toString(), QString("2026-11-20_090000"));
        QCOMPARE(archives.at(0).toObject().value("files").toInt(), 1);
        QCOMPARE(archives.at(0).toObject().value("bytes").toInt(), 5);
    }

    void backendShowsTheNewestProblem()
    {
        QTemporaryDir dir;
        qputenv("STASH_RCLONE", "/nonexistent/rclone");
        const Remote r = Remote::make("gdrive:", "drive", dir.path());
        saveResult(r, QJsonObject{{"kind", "connect"}, {"ok", false}, {"problem", "reconnect"}, {"finished", "2026-11-01T10:00:00"}});
        saveResult(r, QJsonObject{{"kind", "backup"}, {"ok", true}, {"finished", "2026-11-02T10:00:00"}});
        Backend backend(dir.path());
        backend.setRemotes({r});
        QTRY_VERIFY(!backend.running());
        // The connection test on select fails (no rclone), and is newest.
        QCOMPARE(backend.problem(), QString("noRclone"));
        QCOMPARE(backend.remotes().first().toMap().value("lastBackupOk").toBool(), true);
        qunsetenv("STASH_RCLONE");
    }

    void windowFollowsRunsFromTheCommandLine()
    {
        QTemporaryDir dir;
        qputenv("STASH_RCLONE", "/nonexistent/rclone");
        const Remote r = Remote::make("gdrive:", "drive", dir.path());
        QDir().mkpath(dir.path() + "/logs");
        Backend backend(dir.path());
        backend.setRemotes({r});
        QTRY_COMPARE(backend.problem(), QString("noRclone"));
        // Another process records a later, successful run.
        saveResult(r, QJsonObject{{"kind", "dryrun"}, {"ok", true}, {"finished", "2099-01-01T00:00:00"}});
        QTRY_COMPARE(backend.problem(), QString());
        QVERIFY(backend.state().contains("dryrun"));
        qunsetenv("STASH_RCLONE");
    }

    void startsOnARemoteThatWorks()
    {
        QStandardPaths::setTestModeEnabled(true);
        QFile::remove(QStandardPaths::writableLocation(QStandardPaths::StateLocation) + "/selected-remote");
        QTemporaryDir dir;
        qputenv("STASH_RCLONE", "/nonexistent/rclone");
        const QString list = dir.filePath("rclone");
        write(list, "#!/bin/sh\nprintf 'PI GDrive: drive\\ngdrive: drive\\n'\n");
        QFile::setPermissions(list, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        qputenv("STASH_RCLONE", list.toUtf8());
        saveResult(Remote::make("gdrive:", "drive", dir.path()),
                   QJsonObject{{"kind", "connect"}, {"ok", true}, {"finished", "2026-11-24T10:00:00"}});
        {
            Backend backend(dir.path());
            backend.refresh();
            QCOMPARE(backend.remote().value("name").toString(), QString("gdrive:"));
            backend.select(0);
        }
        Backend again(dir.path());
        again.refresh();
        QCOMPARE(again.remote().value("name").toString(), QString("PI GDrive:"));
        qunsetenv("STASH_RCLONE");
    }

    void aBigDriveDoesNotFloodTheWindow()
    {
        QTemporaryDir dir;
        const QString rclone = dir.filePath("rclone");
        write(rclone, "#!/bin/sh\n"
                      "i=0; while [ $i -lt 30000 ]; do "
                      "echo '{\"level\":\"notice\",\"msg\":\"Skipped copy as --dry-run is set\",\"skipped\":\"copy\",\"object\":\"f'$i'\"}'; "
                      "i=$((i+1)); done >&2\n");
        QFile::setPermissions(rclone, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        qputenv("STASH_RCLONE", rclone.toUtf8());

        Backend backend(dir.path());
        backend.setRemotes({Remote::make("big:", "drive", dir.path())});
        QTRY_VERIFY_WITH_TIMEOUT(!backend.running(), 30000);

        QSignalSpy logs(&backend, &Backend::logChanged);
        QSignalSpy progress(&backend, &Backend::progressChanged);
        QElapsedTimer timer;
        timer.start();
        backend.run("dryrun");
        QTRY_VERIFY_WITH_TIMEOUT(!backend.running(), 30000);

        QCOMPARE(backend.state().value("dryrun").toMap().value("copied").toInt(), 30000);
        QVERIFY2(logs.size() < 200, qPrintable(QString::number(logs.size())));
        QVERIFY2(progress.size() < 200, qPrintable(QString::number(progress.size())));
        QVERIFY(backend.log().size() <= 300);
        qunsetenv("STASH_RCLONE");
    }

    void agoReadsNaturally()
    {
        Backend backend(QDir::tempPath());
        const QDateTime now(QDate(2026, 11, 24), QTime(12, 0));
        QCOMPARE(backend.ago("", now), QString("never"));
        QCOMPARE(backend.ago("2026-11-24T11:55:00", now), QString("5 minutes ago"));
        QCOMPARE(backend.ago("2026-11-21T11:00:00", now), QString("3 days ago"));
    }

    void themeFallsBack()
    {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QString("black"));
    }

    void themeReadsAccent()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("theme");
        write(dir.path() + "/theme/colors.toml", "accent = \"#112233\"\n");
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#112233"));
        QCOMPARE(theme.accentForeground(), QString("white"));
    }

    void translatorFollowsTheLanguageFile()
    {
        QTemporaryDir dir;
        write(dir.path() + "/language", "de\n");
        Translator translator(dir.path() + "/language", ":/i18n");
        QCOMPARE(translator.language(), QString("de"));
        QCOMPARE(translator.translate("Main", "Back up"), QString("Sichern"));
        QCOMPARE(translator.translate("Backend", "%n days ago", nullptr, 1), QString("vor %n Tag"));
    }

    void translatorFallsBackToEnglish()
    {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void everyGermanStringKeepsItsPlaceholders()
    {
        QFile file(":/i18n/de.json");
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject catalog = QJsonDocument::fromJson(file.readAll()).object();
        QVERIFY(catalog.size() > 50);
        static const QRegularExpression placeholder("%[0-9n]");
        for (auto it = catalog.begin(); it != catalog.end(); ++it) {
            const auto expected = it.key().count(placeholder);
            const QJsonValue v = it.value();
            const QStringList forms = v.isObject() ? QStringList{v.toObject().value("one").toString(), v.toObject().value("other").toString()}
                                                   : QStringList{v.toString()};
            for (const QString &form : forms)
                if (it.key().contains("%n"))
                    QVERIFY2(form.contains("%n"), qPrintable(it.key()));
                else
                    QVERIFY2(form.count(placeholder) == expected, qPrintable(it.key()));
        }
    }

private:
    static void write(const QString &path, const QByteArray &contents)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(contents);
    }

    // A stand-in for rclone that prints the given JSON log on stderr.
    static QString fakeRclone(const QString &dir, const QByteArray &stderrLines, int exitCode)
    {
        write(dir + "/stderr.txt", stderrLines);
        const QString path = dir + "/rclone";
        write(path, "#!/bin/sh\ncat '" + dir.toUtf8() + "/stderr.txt' >&2\nexit " + QByteArray::number(exitCode) + "\n");
        QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        return path;
    }
};

QTEST_MAIN(StashTests)
#include "stash_tests.moc"
