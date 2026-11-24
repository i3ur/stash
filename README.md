# Stash

Back up Google Drive (or any rclone remote) into `~/Backups`, by hand, from a
small Omarchy app or from the command line, and keep a second, verified copy
on a USB disk.

![Stash, right after exporting the backups to a disk](docs/screenshot.png)

Each remote is mirrored into `~/Backups/<remote>-current`. Anything a backup
finds changed or deleted on Drive is not thrown away: the old copy moves to
`~/Backups/<remote>-archive/<date_time>/` first, so a mistaken delete or a bad
reorganisation on Drive can be undone. Nothing is ever written to Drive.

| Path | What |
|---|---|
| `~/Backups/<slug>-current/` | the mirror (Google Docs exported as .docx/.xlsx/.pptx) |
| `~/Backups/<slug>-archive/<YYYY-MM-DD_HHMMSS>/` | what each backup moved aside |
| `~/Backups/logs/<slug>-backup.log` | every run |
| `~/Backups/logs/<slug>-last.json` | last result of each kind |

The slug is the remote name in lowercase: `gdrive:` has the slug `gdrive`, and
`My Drive:` would have `my-drive`.

When a Drive login has expired, the window says so and **Reconnect** opens a
terminal running `rclone config reconnect` for the browser sign-in.

## A second copy on a disk

`~/Backups` sits on the same disk as everything else. **Export** copies the
whole folder to a USB disk you plug in now and then, so a dead or stolen
laptop doesn't take the backups with it.

- The copy goes to `Backups/` on the disk. Nothing there is ever deleted, so
  a file that later disappears from `~/Backups` is still on the disk.
- When a file on the disk is about to be replaced by a newer version, the old
  copy is moved to `Backups-replaced/<date_time>/` first.
- After copying, every file is compared with the original by checksum.
- The sidebar shows when the last export happened, in orange after 30 days.
  It warns before exporting to a disk that isn't LUKS-encrypted, because the
  backups hold personal documents.
- A disk on the same drive as `~/Backups` isn't accepted.

Format the disk as ext4 on LUKS if you can. On exFAT or NTFS, characters
Windows can't store (`: ? * " < > | \`) become look-alike characters in file
names.

## Shortcuts

| Key | Action |
|---|---|
| Space | Back up the selected remote (offers a dry run first time) |
| D | Dry run: show what a backup would copy and archive |
| C | Check that every file on Drive is in the mirror |
| T | Test the connection |
| R | Reconnect (sign in again) |
| Esc | Cancel the running job |
| O | Open the mirror folder |
| L | Open the full log |
| A | Switch between activity and archives |
| E | Export everything to the plugged-in disk |
| ↑ ↓ / K J | Previous / next remote |
| F5 | Reload remotes |
| ? | Show all shortcuts |
| Q | Quit (asks first while a job runs) |

## Command line

```sh
stash remotes [--json]
stash status [REMOTE] [--json]
stash connect REMOTE [--json]
stash backup REMOTE [--dry-run] [--json] [--verbose]
stash check REMOTE [--json]
stash log REMOTE [-n LINES]
stash disks [--json]                # plugged-in disks and the last export
stash export [DIR] [--json]         # copy ~/Backups to DIR/Backups and verify it
stash skill install [--dir DIR]
```

Every command exits 0 or 1 and writes errors on stderr. `--root DIR` (or
`STASH_ROOT`) uses another backups folder. Backups run only when you start
them; there is no timer.

`stash skill install` writes an agent skill to `~/.claude/skills/stash/` that
teaches an agent to run, check, and restore these backups safely.

## Build

```sh
bin/build     # build/stash
bin/test      # Qt Test, offscreen
bin/install   # makepkg -fsi: installs the app into the Omarchy launcher
```

Needs `qt6-base`, `qt6-declarative`, `qt6-wayland`, `rclone`, and `util-linux`
(`lsblk`, to tell whether a disk is encrypted).

## License

MIT. The theme and translator code follow Omacut and Monologue by David
Heinemeier Hansson (MIT).
