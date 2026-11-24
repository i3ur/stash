// Commands that need no display, so an agent (or a terminal) can run the same
// backups as the window. Follows the shape of Hype's src/cli.cpp: each
// command takes --json, exits 0 or 1, and writes errors to stderr.

#include "cli.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QSaveFile>
#include <QTextStream>

#include "disks.h"
#include "job.h"

namespace {

QTextStream out(stdout);
QTextStream err(stderr);

const char *usage = R"(Usage: stash [command] [options]

Back up rclone remotes (Google Drive) into ~/Backups, by hand.

Commands:
  open                      Open the window (the default)
  remotes                   List rclone remotes and their backup folders
  status [REMOTE]           Last backup, check, and connection result
  connect REMOTE            Test the login and show the storage used
  backup REMOTE [--dry-run] Mirror REMOTE into <root>/<slug>-current; anything
                            changed or deleted on Drive moves to
                            <root>/<slug>-archive/<timestamp>
  check REMOTE              Compare REMOTE with its mirror (size, one-way)
  export [DIR]              Copy the whole backups folder to DIR/Backups on a
                            USB disk (the plugged-in disk if DIR is left out),
                            then compare every file by checksum. Never deletes
                            on the disk; files it replaces go to
                            DIR/Backups-replaced/<timestamp>
  disks                     List plugged-in disks and the last export
  log REMOTE [-n LINES]     Show the end of REMOTE's backup log
  skill install [--dir DIR] Install the agent skill (default ~/.claude/skills/stash)

Options:
  --json                    Print the result as JSON on stdout
  --root DIR                Backups folder (default ~/Backups, or $STASH_ROOT)
  --verbose                 Print every file rclone copies or archives
  -h, --help                Show this help
  -v, --version             Show the version

Exit status is 0 on success and 1 on failure; errors go to stderr.
)";

struct Options {
    QStringList positional;
    bool json = false;
    bool dryRun = false;
    bool verbose = false;
    int lines = 40;
    QString root;
    QString dir;
};

bool parse(const QStringList &args, Options *options, QString *error) {
    for (int i = 0; i < args.size(); ++i) {
        const QString &a = args.at(i);
        auto value = [&](QString *target) {
            if (i + 1 >= args.size()) {
                *error = QString("%1 needs a value").arg(a);
                return false;
            }
            *target = args.at(++i);
            return true;
        };
        if (a == "--json") options->json = true;
        else if (a == "--dry-run") options->dryRun = true;
        else if (a == "--verbose") options->verbose = true;
        else if (a == "--root") { if (!value(&options->root)) return false; }
        else if (a == "--dir") { if (!value(&options->dir)) return false; }
        else if (a == "-n") {
            QString n;
            if (!value(&n)) return false;
            bool ok = false;
            options->lines = n.toInt(&ok);
            if (!ok || options->lines < 1) { *error = "-n needs a positive number"; return false; }
        } else if (a == "--help" || a == "--version") options->positional << a;
        else if (a.startsWith("--")) { *error = QString("unknown option %1").arg(a); return false; }
        else options->positional << a;
    }
    return true;
}

void print(const Options &options, const QJsonValue &json, const QString &text) {
    if (options.json)
        out << (json.isArray() ? QJsonDocument(json.toArray()) : QJsonDocument(json.toObject()))
                   .toJson(QJsonDocument::Indented);
    else
        out << text;
    out.flush();
}

int fail(const QString &message) {
    err << "stash: " << message << '\n';
    err.flush();
    return 1;
}

// Accepts "PI GDrive:", "PI GDrive", "pi-gdrive", or any case of them.
bool findRemote(const QString &root, const QString &wanted, Remote *found, QString *error) {
    QString listError;
    const QList<Remote> remotes = listRemotes(root, &listError);
    if (remotes.isEmpty()) {
        *error = listError.isEmpty() ? QString("rclone has no remotes; add one with: rclone config")
                                     : Job::problemMessage(listError, wanted);
        return false;
    }
    for (const Remote &r : remotes) {
        QString bare = r.name;
        bare.chop(1);
        if (r.name.compare(wanted, Qt::CaseInsensitive) == 0 || bare.compare(wanted, Qt::CaseInsensitive) == 0
            || r.slug == Remote::slugFor(wanted)) {
            *found = r;
            return true;
        }
    }
    QStringList names;
    for (const Remote &r : remotes) names << r.name;
    *error = QString("no remote called %1 (have: %2)").arg(wanted, names.join(", "));
    return false;
}

QString when(const QString &iso) {
    const QDateTime time = QDateTime::fromString(iso, Qt::ISODate);
    return time.isValid() ? QLocale::c().toString(time, "yyyy-MM-dd HH:mm") : QString("never");
}

QString size(double bytes) {
    return QLocale::c().formattedDataSize(qint64(bytes), 1, QLocale::DataSizeTraditionalFormat);
}

QString describe(const QJsonObject &result) {
    if (result.isEmpty())
        return "never";
    QString text = when(result.value("finished").toString()) + "  "
                 + (result.value("ok").toBool() ? "ok" : "FAILED");
    const QString kind = result.value("kind").toString();
    if (kind == "backup" || kind == "dryrun")
        text += QString("  %1 %2, %3 %4").arg(result.value("copied").toInt())
                    .arg(kind == "dryrun" ? "to copy" : "copied").arg(result.value("archived").toInt())
                    .arg(kind == "dryrun" ? "to archive" : "archived");
    if (kind == "check" && result.value("differences").toInt(-1) >= 0)
        text += QString("  %1 differences, %2 matching").arg(result.value("differences").toInt())
                    .arg(result.value("matching").toInt());
    if (kind == "export")
        text += QString("  %1 copied, %2 replaced, %3 differences, %4 matching  -> %5")
                    .arg(result.value("copied").toInt()).arg(result.value("replaced").toInt())
                    .arg(result.value("differences").toInt()).arg(result.value("matching").toInt())
                    .arg(result.value("copy").toString());
    if (kind == "connect" && result.contains("storage")) {
        const QJsonObject s = result.value("storage").toObject();
        text += QString("  %1 used of %2").arg(size(s.value("used").toDouble()), size(s.value("total").toDouble()));
    }
    if (result.contains("message"))
        text += "\n      " + result.value("message").toString();
    return text;
}

int remotes(const Options &options) {
    QString error;
    const QList<Remote> list = listRemotes(options.root, &error);
    if (!error.isEmpty())
        return fail(Job::problemMessage(error, {}));
    QJsonArray json;
    QString text;
    for (const Remote &r : list) {
        json.append(r.toJson());
        text += QString("%1  (%2)\n  mirror:  %3\n  archive: %4\n").arg(r.name, r.type, r.mirror, r.archiveRoot);
    }
    print(options, json, text);
    return 0;
}

int status(const Options &options) {
    QList<Remote> list;
    if (options.positional.size() > 1) {
        Remote r;
        QString error;
        if (!findRemote(options.root, options.positional.at(1), &r, &error))
            return fail(error);
        list << r;
    } else {
        QString error;
        list = listRemotes(options.root, &error);
        if (!error.isEmpty())
            return fail(Job::problemMessage(error, {}));
    }
    QJsonArray json;
    QString text;
    for (const Remote &r : list) {
        const QJsonObject state = loadState(r);
        const QJsonArray archives = listArchives(r);
        QJsonObject item = r.toJson();
        item["mirrorExists"] = QFileInfo(r.mirror).isDir();
        item["last"] = state;
        item["archives"] = archives;
        json.append(item);
        text += QString("%1\n  mirror:  %2%3\n").arg(r.name, r.mirror, QFileInfo(r.mirror).isDir() ? "" : " (not created yet)");
        for (const char *kind : {"connect", "backup", "dryrun", "check"})
            text += QString("  %1 %2\n").arg(QString(kind) + ":", -9).arg(describe(state.value(kind).toObject()));
        text += QString("  archives: %1\n").arg(archives.size());
    }
    print(options, json, text);
    return 0;
}

QJsonObject runToEnd(Job &job, const Options &options);

int runJob(Job::Kind kind, const Options &options) {
    if (options.positional.size() < 2)
        return fail(QString("%1 needs a remote, e.g. stash %1 gdrive").arg(options.positional.at(0)));
    Remote remote;
    QString error;
    if (!findRemote(options.root, options.positional.at(1), &remote, &error))
        return fail(error);

    Job job(kind, remote);
    if (!options.json)
        err << Job::kindName(kind) << ' ' << remote.name << " -> " << remote.mirror << '\n';
    const QJsonObject result = runToEnd(job, options);
    QString text = describe(result) + '\n';
    if (result.contains("archive"))
        text += "  archive: " + result.value("archive").toString() + '\n';
    for (const auto &e : result.value("errors").toArray())
        text += "  error: " + e.toString() + '\n';
    for (const auto &d : result.value("duplicates").toArray())
        text += "  duplicate on Drive: " + d.toString() + '\n';
    for (const auto &w : result.value("warnings").toArray())
        if (w.toString() == "sharedClient")
            text += "  warning: " + Job::problemMessage("sharedClient", remote.name) + '\n';
    print(options, result, text);
    if (!result.value("ok").toBool() && result.contains("message"))
        err << "stash: " << result.value("message").toString() << '\n';
    return result.value("ok").toBool() ? 0 : 1;
}

// Runs a job to the end, with a progress line on stderr now and then.
QJsonObject runToEnd(Job &job, const Options &options) {
    const Job::Kind kind = job.kind();
    QEventLoop loop;
    QElapsedTimer sinceReport;
    sinceReport.start();
    QObject::connect(&job, &Job::finished, &loop, &QEventLoop::quit);
    QObject::connect(&job, &Job::lineAdded, [&](const QString &line) {
        if (options.verbose) { err << line << '\n'; err.flush(); }
    });
    // A Drive backup can take an hour; a line every few seconds shows it is
    // alive without flooding an agent's context with file names.
    QObject::connect(&job, &Job::progressChanged, [&] {
        if (options.verbose || sinceReport.elapsed() < 10000)
            return;
        sinceReport.restart();
        const double p = job.progress();
        const QString pct = p >= 0 ? QString("%1%").arg(int(p * 100)) : QString("…");
        if (kind == Job::Export && job.step() > 0)
            err << pct << "  verifying the copy\n";
        else
            err << pct << "  " << job.copied() << (kind == Job::DryRun ? " to copy" : " copied") << '\n';
        err.flush();
    });
    QObject::connect(&job, &Job::stepChanged, [&] {
        err << "copied; comparing every file on the disk with the original\n";
        err.flush();
    });
    err.flush();
    job.start();
    if (job.isRunning())
        loop.exec();
    return job.result();
}

QJsonObject lastExport(const QString &root) {
    return loadState(Remote::forExport(root, {})).value("export").toObject();
}

int disks(const Options &options) {
    const QList<Disk> list = externalDisks();
    QJsonArray json;
    QString text;
    for (const Disk &d : list) {
        json.append(d.toJson());
        text += QString("%1  %2  %3 free of %4  %5%6\n").arg(d.label, d.path, size(d.bytesFree), size(d.bytesTotal), d.fileSystem,
                    d.encrypted == 1 ? "  encrypted" : d.encrypted == 0 ? "  NOT encrypted" : "");
    }
    if (list.isEmpty())
        text += "No disk plugged in (looked under /run/media, /media and /mnt).\n";
    const QJsonObject last = lastExport(options.root);
    text += "last export: " + describe(last) + '\n';
    print(options, QJsonObject{{"disks", json}, {"lastExport", last}}, text);
    return 0;
}

int exportBackups(const Options &options) {
    QString target = options.positional.value(1);
    if (target.isEmpty()) {
        const QList<Disk> list = externalDisks();
        if (list.size() != 1) {
            QStringList paths;
            for (const Disk &d : list) paths << d.path;
            return fail(list.isEmpty() ? QString("no disk plugged in; plug one in, or name a folder: stash export DIR")
                                       : QString("several disks are plugged in; name one: %1").arg(paths.join(", ")));
        }
        target = list.first().path;
    }
    target = QDir(target).absolutePath();
    const QString problem = exportProblem(options.root, target);
    if (!problem.isEmpty())
        return fail(Job::problemMessage(problem, target));

    const Disk disk = diskFor(target);
    Job job(Job::Export, Remote::forExport(options.root, disk.path, disk.needsSafeNames()));
    job.setExtra(exportDetails(disk));
    if (disk.encrypted == 0)
        err << "stash: warning: " << Job::problemMessage("notEncrypted", {}) << '\n';
    if (!options.json)
        err << "export " << options.root << " -> " << exportCopyPath(target) << '\n';
    const QJsonObject result = runToEnd(job, options);
    QString text = describe(result) + '\n';
    if (result.contains("replacedTo"))
        text += "  replaced files kept in: " + result.value("replacedTo").toString() + '\n';
    for (const auto &e : result.value("errors").toArray())
        text += "  error: " + e.toString() + '\n';
    print(options, result, text);
    if (!result.value("ok").toBool() && result.contains("message"))
        err << "stash: " << result.value("message").toString() << '\n';
    return result.value("ok").toBool() ? 0 : 1;
}

int showLog(const Options &options) {
    if (options.positional.size() < 2)
        return fail("log needs a remote, e.g. stash log gdrive");
    Remote remote;
    QString error;
    if (!findRemote(options.root, options.positional.at(1), &remote, &error))
        return fail(error);
    QFile file(remote.logFile);
    if (!file.open(QIODevice::ReadOnly))
        return fail(QString("no log yet at %1").arg(remote.logFile));
    QStringList lines = QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts);
    lines = lines.mid(qMax(0, int(lines.size()) - options.lines));
    print(options, QJsonArray::fromStringList(lines), lines.join('\n') + '\n');
    return 0;
}

int installSkill(const Options &options) {
    if (options.positional.value(1) != "install")
        return fail("usage: stash skill install [--dir DIR]");
    const QString dir = options.dir.isEmpty() ? QDir::homePath() + "/.claude/skills/stash" : options.dir;
    QFile source(":/skill/SKILL.md");
    if (!source.open(QIODevice::ReadOnly))
        return fail("the bundled skill is missing from this build");
    if (!QDir().mkpath(dir))
        return fail(QString("can't create %1").arg(dir));
    QSaveFile target(dir + "/SKILL.md");
    if (!target.open(QIODevice::WriteOnly) || target.write(source.readAll()) < 0 || !target.commit())
        return fail(QString("can't write %1/SKILL.md").arg(dir));
    print(options, QJsonObject{{"installed", dir + "/SKILL.md"}}, QString("Installed %1/SKILL.md\n").arg(dir));
    return 0;
}

}  // namespace

bool isCliCommand(int argc, char *argv[]) {
    if (argc < 2)
        return false;
    const QString first = QString::fromLocal8Bit(argv[1]);
    return first != "open";
}

int runCli(const QStringList &arguments) {
    Options options;
    QString error;
    if (!parse(arguments.mid(1), &options, &error))
        return fail(error + "\n\n" + usage);
    if (options.root.isEmpty())
        options.root = defaultBackupsRoot();
    else
        options.root = QDir(options.root).absolutePath();

    const QString command = options.positional.value(0);
    if (command == "-h" || command == "--help" || command == "help" || arguments.contains("-h")
        || arguments.contains("--help")) {
        out << usage;
        return 0;
    }
    if (command == "-v" || command == "--version") {
        out << "stash " << QCoreApplication::applicationVersion() << '\n';
        return 0;
    }
    if (command == "remotes") return remotes(options);
    if (command == "status") return status(options);
    if (command == "connect") return runJob(Job::Connect, options);
    if (command == "backup") return runJob(options.dryRun ? Job::DryRun : Job::Backup, options);
    if (command == "check") return runJob(Job::Check, options);
    if (command == "log") return showLog(options);
    if (command == "export") return exportBackups(options);
    if (command == "disks") return disks(options);
    if (command == "skill") return installSkill(options);
    return fail(QString("unknown command %1\n\n%2").arg(command.isEmpty() ? arguments.value(1) : command, usage));
}
