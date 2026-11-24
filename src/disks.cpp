#include "disks.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QStorageInfo>

QJsonObject Disk::toJson() const {
    return {{"path", path}, {"label", label}, {"device", device}, {"fileSystem", fileSystem},
            {"bytesFree", double(bytesFree)}, {"bytesTotal", double(bytesTotal)},
            {"encrypted", encrypted < 0 ? QJsonValue() : QJsonValue(encrypted == 1)},
            {"copy", exportCopyPath(path)}};
}

bool Disk::needsSafeNames() const {
    static const QStringList windows{"vfat", "msdos", "exfat", "ntfs", "ntfs3", "fuseblk"};
    return windows.contains(fileSystem.toLower());
}

bool lsblkShowsEncryption(const QString &output) {
    for (const QString &line : output.split('\n', Qt::SkipEmptyParts))
        if (line.trimmed() == "crypt")
            return true;
    return false;
}

// lsblk walks from the partition down through any LUKS layer, so an
// encrypted disk shows "crypt" somewhere in the list.
static int encryptionOf(const QString &device) {
    const QString lsblk = QStandardPaths::findExecutable("lsblk");
    if (lsblk.isEmpty() || !device.startsWith("/dev/"))
        return -1;
    QProcess process;
    process.start(lsblk, {"-s", "-n", "-o", "TYPE", device});
    if (!process.waitForFinished(5000) || process.exitCode() != 0)
        return -1;
    return lsblkShowsEncryption(QString::fromUtf8(process.readAllStandardOutput())) ? 1 : 0;
}

Disk diskFor(const QString &path) {
    Disk disk;
    disk.path = QDir(path).absolutePath();
    const QStorageInfo storage(disk.path);
    disk.device = QString::fromUtf8(storage.device());
    disk.fileSystem = QString::fromUtf8(storage.fileSystemType());
    disk.bytesFree = storage.bytesAvailable();
    disk.bytesTotal = storage.bytesTotal();
    disk.label = storage.rootPath() == disk.path && !storage.name().isEmpty() ? storage.name()
                                                                            : QFileInfo(disk.path).fileName();
    // Stand-in disks (STASH_MEDIA) say whether they count as encrypted with
    // STASH_MEDIA_ENCRYPTED=1 or 0, so tests can reach both paths.
    if (qEnvironmentVariableIsSet("STASH_MEDIA"))
        disk.encrypted = qEnvironmentVariableIsSet("STASH_MEDIA_ENCRYPTED") ? qEnvironmentVariableIntValue("STASH_MEDIA_ENCRYPTED") : -1;
    else
        disk.encrypted = encryptionOf(disk.device);
    return disk;
}

QJsonObject exportDetails(const Disk &disk) {
    return {{"target", disk.path}, {"label", disk.label}, {"fileSystem", disk.fileSystem},
            {"encrypted", disk.encrypted < 0 ? QJsonValue() : QJsonValue(disk.encrypted == 1)}};
}

QStringList externalMountPoints() {
    QStringList paths;
    const QString media = qEnvironmentVariable("STASH_MEDIA");
    if (!media.isEmpty()) {
        for (const QFileInfo &entry : QDir(media).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            paths << entry.absoluteFilePath();
        return paths;
    }
    for (const QStorageInfo &volume : QStorageInfo::mountedVolumes()) {
        const QString root = volume.rootPath();
        if (!volume.isValid() || !volume.isReady() || volume.isReadOnly())
            continue;
        if (root.startsWith("/run/media/") || root.startsWith("/media/") || root.startsWith("/mnt/"))
            paths << root;
    }
    paths.sort();
    return paths;
}

QList<Disk> externalDisks() {
    QList<Disk> disks;
    for (const QString &path : externalMountPoints())
        disks << diskFor(path);
    return disks;
}

QString exportCopyPath(const QString &target) {
    return QDir(target).absolutePath() + "/Backups";
}

QString exportReplacedPath(const QString &target) {
    return QDir(target).absolutePath() + "/Backups-replaced";
}

QString exportProblem(const QString &root, const QString &target) {
    const QFileInfo info(target);
    if (!info.isDir())
        return "noTarget";
    const QString from = QDir(root).canonicalPath() + "/";
    const QString to = QDir(target).canonicalPath() + "/";
    if (to.startsWith(from) || from.startsWith(to))
        return "insideBackups";
    // A second copy on the disk that holds the first protects against
    // nothing the export is for, so it is refused rather than done quietly.
    if (QStorageInfo(root).device() == QStorageInfo(target).device()
        && !qEnvironmentVariableIsSet("STASH_ALLOW_SAME_DISK"))
        return "sameDisk";
    if (!QFileInfo(QDir(target).absolutePath()).isWritable())
        return "readOnlyTarget";
    return {};
}
