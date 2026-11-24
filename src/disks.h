#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

// A disk the backups folder can be exported to: a USB disk or other volume
// mounted under /run/media, /media or /mnt.
struct Disk {
    QString path;        // where the copy goes: the mount point, or the folder given
    QString label;       // the volume name, or the folder name without one
    QString device;      // /dev/sdb1, /dev/mapper/luks-…
    QString fileSystem;  // ext4, exfat, …
    qint64 bytesFree = 0;
    qint64 bytesTotal = 0;
    int encrypted = -1;  // 1 on LUKS, 0 when not, -1 when lsblk can't tell

    QJsonObject toJson() const;
    // Windows file systems can't store : ? * " < > | \ in names, which Drive
    // allows; rclone then writes look-alike characters instead.
    bool needsSafeNames() const;
};

// The fields an export adds to its result: which disk, and how safe it is.
QJsonObject exportDetails(const Disk &disk);
// Mount points of volumes that can take a copy; cheap enough to poll.
QStringList externalMountPoints();
// Mounted volumes that can take a copy. STASH_MEDIA, a folder whose
// subfolders stand in for disks, replaces the real mounts in tests.
QList<Disk> externalDisks();
// The disk holding path, which needn't be a mount point.
Disk diskFor(const QString &path);
// True when `lsblk -s -n -o TYPE DEVICE` lists a dm-crypt layer.
bool lsblkShowsEncryption(const QString &output);

// What the export writes and reads on the disk. The copy lives in a
// Backups folder there, and files it would overwrite in Backups-replaced.
QString exportCopyPath(const QString &target);
QString exportReplacedPath(const QString &target);
// Why root can't be exported to target, as a problem code, or empty.
QString exportProblem(const QString &root, const QString &target);
