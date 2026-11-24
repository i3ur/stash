# Stash

Back up Google Drive (or any rclone remote) into `~/Backups`, by hand, from a
small Omarchy app or from the command line.

![Stash](docs/screenshot.png)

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

Needs `qt6-base`, `qt6-declarative`, `qt6-wayland`, and `rclone`.

## License

MIT. The theme and translator code follow Omacut and Monologue by David
Heinemeier Hansson (MIT).
