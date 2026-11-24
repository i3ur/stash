---
name: stash
description: Run and check the user's manual Google Drive backups with the `stash` command (rclone into ~/Backups). Use when asked to back up Google Drive or another rclone remote, check that a backup is complete or can be restored, see when the last backup ran, restore a file from the backup or its archive, reconnect an expired Drive login, set up backups for another Google account, or copy the backups to a USB or external disk. Triggers: backup, back up Drive, export, external disk, USB disk, second copy, gdrive, rclone, ~/Backups, restore from backup, verify backup, mirror, archive, "is my backup up to date".
---

# Stash: manual Google Drive backups

The user backs up by hand. Never set up a timer, cron job, or systemd unit
for it unless they ask. `stash` (also an app in the launcher) wraps rclone
so the window and an agent run exactly the same backup.

**First, read `~/Backups/STASH-NOTES.md` if it exists.** It has this user's
details:

- which remote is which account
- the files under ~/Backups that must never be touched
- findings from earlier checks
- open items

Its rules add to the rules below. When you learn something about this
user's setup that the next agent will need, add it there, not to this file.

## Layout

For a remote such as `gdrive:` (slug `gdrive`) or `My Drive:` (slug `my-drive`):

| Path | What |
|---|---|
| `~/Backups/<slug>-current/` | Mirror of the remote. Docs/Sheets/Slides are exported as .docx/.xlsx/.pptx. |
| `~/Backups/<slug>-archive/<YYYY-MM-DD_HHMMSS>/` | Files that a backup found changed or deleted on Drive, moved out of the mirror at that time. Never pruned automatically. |
| `~/Backups/logs/<slug>-backup.log` | Every run, appended. |
| `~/Backups/logs/<slug>-last.json` | Last result of each kind (backup, dryrun, check, connect). |

## Commands

Every command takes `--json`, exits 0 or 1, and prints errors on stderr.

```bash
stash remotes --json            # remotes and their folders
stash status [REMOTE] --json    # last backup/dry run/check/connect, archives
stash connect REMOTE --json     # login works? storage used
stash backup REMOTE --dry-run --json   # what a backup would copy/archive
stash backup REMOTE --json      # the real backup
stash check REMOTE --json       # every Drive file in the mirror? (size, one-way)
stash log REMOTE -n 80          # end of the log
stash disks --json              # plugged-in disks, encrypted or not, last export
stash export [DIR] --json       # copy all of ~/Backups to a disk, then verify it
```

REMOTE may be `gdrive`, `gdrive:`, or the slug. Quote a name that has spaces.
A backup of several GB takes a long time. Run it in the background and wait
for it to exit rather than polling. It prints a progress line every 10 s on
stderr. The Stash window shows a run started from the command line too.

## Running a backup

1. Run `stash connect REMOTE --json`. If `problem` is `reconnect`, stop. Ask
   the user to run `! rclone config reconnect "REMOTE"` (it needs a browser
   login), or to press R in the Stash window. Don't try to do the OAuth flow
   yourself.
2. If the mirror doesn't exist yet, or the user hasn't backed up in a while,
   run with `--dry-run` first and report the counts: `copied` is what a
   backup would copy, `archived` is what it would move into the archive. A
   large `archived` count means files vanished from Drive. Show the user
   before the real run.
3. Run `stash backup REMOTE --json`, then `stash check REMOTE --json`.
   `differences: 0` means the backup is complete.
4. Report copied, archived (with the archive folder), errors, duplicates,
   and warnings. Quote `message` for any `problem`.

## Problems and what they mean

| `problem` / `warnings` | Meaning, what to do |
|---|---|
| `reconnect` | The OAuth token expired or is empty. The user runs `rclone config reconnect "REMOTE"`. If it keeps expiring every 7 days, the Google Cloud consent screen is in *Testing*. Set it to *In production*. |
| `sharedClient` (warning) | The remote uses rclone's shared client ID, which stops working during 2026. Recreate the remote with the user's own client ID (https://rclone.org/drive/#making-your-own-client-id). Never ask for or handle the client secret in chat. |
| `duplicates` (warning) | A folder on Drive has two files with the same name, and only one was copied. Run `rclone dedupe list REMOTE` to see them. Don't run `dedupe rename` or any other mode without asking: they can trash copies on Drive. To fetch a missing copy, find its ID with `rclone lsf REMOTE: -R --format ipt`, then download it with `rclone backend copyid REMOTE: <ID> <file>`. Save it in a folder outside the mirror: the next backup would move it into the archive. |
| `differences` | Check found files missing from the mirror. Run a backup, then check again. |
| `busy` | Another backup of that remote is running (window or CLI). |
| `offline`, `rateLimited`, `diskFull`, `noRclone` | As named. Report it, don't work around it. |

## Second copy on a disk (export)

`stash export` copies the whole backups folder to `DIR/Backups` on a USB
disk. Leave out DIR when exactly one disk is plugged in. Then it compares
every file by checksum.

- **Nothing on the disk is deleted.** A file the export replaces moves to
  `DIR/Backups-replaced/<timestamp>/` first.
- **Only export when the user asks,** and only to a disk they name or the one
  plugged in. Run `stash disks --json` first.
- **Unencrypted disks.** If `encrypted` is false, tell the user before you
  export: the backups hold IDs and tax papers. The result then carries the
  `notEncrypted` warning.
- **What success looks like:** `ok: true`, `differences: 0`, and `matching`
  roughly equal to the number of files in ~/Backups. Report `copied`,
  `replaced`, and `replacedTo`.
- **Problems you may see:**
  - `sameDisk`: the target is on the laptop's own disk. Don't work around it.
  - `backupRunning` / `exportRunning`: wait for the other run to finish.
  - `exportDifferences`: run the export again. If the disk still differs, it
    may be failing.
- **Restoring from the disk:** copy files out of `DIR/Backups/`, the same
  way as from ~/Backups.
- **Windows-formatted disks** (exFAT, NTFS) store `: ? *` and similar
  characters in names as look-alike characters.

## Restoring

- From the mirror: copy the file out of `~/Backups/<slug>-current/`.
- An older version or a file deleted on Drive: find it under
  `~/Backups/<slug>-archive/*/<same path>`. Look in the newest folder first.
- Back to Drive: run `rclone copy "<local path>" "REMOTE:<folder>" --dry-run`
  and show the output, then run it without `--dry-run`. Always use `copy`
  toward Drive, never `sync`, so nothing on Drive gets deleted.

## Checking that a backup can be restored

Use this when the user asks "can I restore?" or "check my backups".
`stash check` compares sizes only. These two steps go further. Both only read.

1. Compare checksums with Drive:
   `cd ~/Backups && rclone check REMOTE: <slug>-current --one-way`.
   The result should be `0 differences`. "N hashes could not be checked" is
   normal: those are Google Docs, which have no checksum.
2. Make sure the files open. Walk the mirror with `find -print0` and test
   each file by its type. Don't print what's inside any file.
   - PDFs: `pdfinfo`.
   - .docx/.xlsx/.pptx/.zip files: `unzip -tqq`.
   - JPEG and PNG images: check the first bytes of the file.

   Report the counts and the names of files that fail.

Leave out the failures that `STASH-NOTES.md` already explains. Some files
fail for a known reason, such as a password-protected PDF, or `._*` files,
which are metadata a Mac leaves behind. For any other failure, compare the
file's md5 with Drive (`rclone md5sum REMOTE:"path"`). If they match, the
file was already broken on Drive. If they don't, the backup damaged it. Add
new findings to the notes file.

What the backup does not protect against. Tell the user when it matters:

- **Losing the disk.** The backup is on the same disk as everything else, so
  a dead disk takes it too. `stash export` to a USB disk fixes this. Check
  `lastExport` in `stash disks --json` and mention it when it's over a month
  old or never happened.
- **Google Docs history.** Google Docs come back as .docx/.xlsx/.pptx,
  without comments, version history, or sharing settings.
- **Google Photos, Gmail, and the Drive trash.** None of them are in the
  backup. Photos go through Google Takeout.
- **Same-name files.** When a folder on Drive has two files with the same
  name, only one is copied (the `duplicates` warning).

## Rules

- **Read-only toward Drive.** A backup only downloads. Never run `sync`,
  `move`, `delete`, `purge`, or `dedupe` against a remote unless the user
  asks.
- **Never delete anything in `~/Backups` or in `Backups`/`Backups-replaced`
  on an export disk:** mirrors, archives, logs, or the user's own snapshots
  and notes. If disk space is the issue, report the
  archive sizes from `stash status --json` and let the user choose.
- **Keep file contents private.** The mirror holds personal documents (IDs,
  tax papers, payslips). Don't print what's inside a file or upload it
  anywhere. File names in summaries are fine.
- **New Google account.** The user creates the remote with their own client
  ID and does the browser login themselves. Then back it up with
  `stash backup NEWREMOTE --dry-run` and `stash backup NEWREMOTE`. Add the
  new account to `STASH-NOTES.md`.
