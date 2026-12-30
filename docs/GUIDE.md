# The guide

[README](../README.md) is the short version.

Housewerk finds what fills the local file systems of a Linux machine and cleans what you tick: caches, leftovers, logs,
old kernels and packages, container images and stale build output. It also explores disk space, frees memory, checks
processes, schedules cleans and keeps a history.

It comes as three programs over one engine:

- `housewerk`: the command line. It needs only a terminal, so it works on a server over SSH, as a user or as root, and
  prints JSON for scripts.
- `housewerk-gui`: a window (Dear ImGui) over the same engine.
- `housewerk-light`: a static command line with the core features, for old systems (Linux 3.10 and newer).

`housewerk` is also released as one static file (`housewerk-static`) that needs no shared library, for systems where a
package or the tarball does not fit.

Housewerk is built on [taktwerk](https://github.com/Emre-Balci/taktwerk), a C++17 foundation library, and its terminal UI on
[bordwerk](https://github.com/Emre-Balci/bordwerk).
Version 0.1.0 is not released yet: see [CHANGELOG.md](../CHANGELOG.md).

## What it cleans

Items are sorted into groups that say how safe they are. Only items with something to free are listed.

| Group | What is in it |
|---|---|
| `safe` | Browser, Electron app, thumbnail, crash report and download caches that refill by themselves |
| `developer` | Build and package caches (Maven, Gradle, Cargo, Go, ...), old IDE data, stale project build output, container build caches |
| `personal` | The trash, installers and disk images in Downloads, AI model caches |
| `system` | Package manager caches, orphaned packages, old kernels, journal and rotated logs. Needs root |
| `packages` | The biggest installed packages, snaps, flatpaks, AppImages. Removed one named item at a time |
| `hidden` | Other users' homes, `/root`, container storage: sized only as root |
| `reference` | Swap files, databases, VM images: shown for information, never cleaned |

Each item says whether it is ticked by default. Only pure leftovers and caches that refill unnoticed are; anything that
costs a long rebuild or a download, or that holds your data is left unticked, and items of `packages`,
`hidden` and `reference` are never ticked for you. Run `housewerk scan` to see what applies to your machine. Sizes are
measured on disk (hard links once); on copy-on-write file systems what a clean frees can be less than the size shown.

Beyond the cleaner:

| Command | What it does |
|---|---|
| `explore` | A text tree of what fills a folder, biggest first (a panel in the window) |
| `list-all` | Every file and folder with its category and kind, and totals |
| `find-files` | Large, old and duplicate files in your Downloads, Documents, Pictures, Videos, Music and Desktop (or the folders you name). Duplicates are compared byte by byte, and the oldest copy is the one to keep. It only reads; to clean them, turn on "Large, old and duplicate files as cleaner items" in the window's settings (`"finder_items": true` in `settings.json`): they then appear in the personal group, never ticked, and go to the trash |
| `memory`, `free-memory` | How memory is used; gives idle memory back (dropping caches and compacting need root) |
| `check-processes` | Looks for processes worth a look: heavy use, stuck, leftover, disguised. It changes nothing and a finding is a hint, not proof |
| `processes` | The busiest processes by CPU, memory or disk (`--sort`), and the machine's CPU, memory, load and how many processes run, are stuck or are zombies. With `--watch`, live: a screen redrawn every second with sparklines of the CPU and memory, until Ctrl+C (one line per second in a pipe, JSON Lines with `--json`). It only reads. Also live tiles and forms in `housewerk tui`, and the Live tab of the window's Processes panel |
| `send-signal` | Sends a process the signal you choose: SIGTERM (asks it to end), SIGKILL (ends it at once), SIGSTOP and SIGCONT (pause and resume), SIGHUP, SIGINT, SIGQUIT, SIGUSR1, SIGUSR2. Without `--signal` it offers a numbered menu, then asks before sending (`--yes` in scripts), and tells whether the process ended, paused or runs again. It refuses process 1, kernel threads, the system's and your desktop's services, and what Housewerk runs in; other users' processes need root (it offers sudo). Also a TUI form and a choice in the window's Processes panel |
| `check-restart` | After upgrades: which services, sessions and programs still run code an upgrade replaced, with the command that restarts each, and whether to reboot (newer kernel, `/run/reboot-required`). It only reads; with `--nagios`, a Nagios/Icinga check. Run it with `sudo` to see every service |
| `log-growth` | Which logs and journals grow fastest, the journald and logrotate limits in force, and the limits to set: the file to write and its lines (Housewerk writes none of them). Rates are estimated from the files' times at once, and measured once its own runs cover a day. Run it with `sudo` to see every log (not in `housewerk-light`) |
| `network` | The network at a glance (and live with `--watch`: a screen redrawn every second with sparklines of what comes in and goes out, the busiest programs and the connections; one line per second in a pipe; `housewerk close-connection --local=A --remote=B` closes one connection you choose, as root, after asking, never the one you work over): what each interface and each program sends and receives, which ports are in use and which program and user waits on each, every connection (in or out, its program and rate), the other machines connected to this one and who is logged in. `--usage`, `--ports`, `--connections` and `--who` choose parts. It only reads. Run it with `sudo` to see other users' programs. Also the window's Network panel and a card of `housewerk tui` (not in `housewerk-light`) |
| `summary` | This machine at a glance: what the cleaner could free by group, the free space of each file system, what needs a restart and whether to reboot. It only reads |
| `fleet` | Several servers at a glance: runs `housewerk summary` on each over ssh (keys or ssh-agent only; `--sudo` runs `sudo -n housewerk` there), several at once, with one row per server, why a server did not answer, and the totals. Servers on the command line or in `--hosts=FILE`. It only reads, there and here. Also the window's Fleet panel (not in `housewerk-light`, which can still be one of the servers) |
| `schedule` | A systemd timer that cleans on a schedule (not in `housewerk-light`) |
| `check-space` | Exits with 1 when a file system is low on free space, and can notify or run a program; with `--nagios`, a Nagios/Icinga check |
| `metrics` | What the cleaner could free, by group and file system, in the Prometheus text format (for node_exporter's textfile collector; not in `housewerk-light`) |
| `history` | What past cleans freed |
| `update-check` | Asks GitHub whether a newer version exists (see below) |
| `exclusions`, `custom-items` | Paths and items kept out of every clean; your own items |
| `interactive` | A guided text mode: tick items by number |
| `edit` | Housewerk's own text editor (nano-like: ^S saves, ^Q quits, ^F finds, ^G goes to a line, ^Z undoes). It refuses links, keeps line ends, never overwrites a file that changed on disk without asking, and as root asks once more before saving a system file. In the TUI's file manager, Enter on a file opens it in the editor (also "Edit (Housewerk)" under a, the actions); in the window, "Edit..." on a file of the Explorer panel |
| `tui` | A full-screen terminal UI (over SSH too): the cleaner, the explorer, memory and processes as forms, a dashboard of free space and memory, and a file manager that can empty a folder through the cleaner's checks. As root the file manager is read-only (not in `housewerk-light`) |

`housewerk help` lists every command and `housewerk help <command>` shows its options. A man page and shell completions
(bash, zsh, fish) are installed by the packages.

### Monitoring

`housewerk check-space --nagios` is a Nagios/Icinga plugin: `--warning` and `--critical` are the free space (percent,
or `--warning-gb`/`--critical-gb`) below which it reports WARNING or CRITICAL; it prints one status line with
performance data and exits 0, 1, 2 or 3 (UNKNOWN).

`housewerk metrics` scans (read-only, with `scan`'s options) and writes Prometheus metrics: what each group could free
on each file system (`housewerk_reclaimable_bytes`, `housewerk_reclaimable_items`), how the scan went, and what the cleans
in the history freed. With `--output=FILE` it replaces the file atomically, so node_exporter's textfile collector never
reads half of it. Run it from your own timer, for example as root every hour:

```
# /etc/cron.d/housewerk-metrics
17 * * * * root housewerk metrics --all-users --output=/var/lib/prometheus/node-exporter/housewerk.prom
```

The figures are estimates, as in `scan`: caches refill, and space shared with other files is counted as an upper
bound.

## Install

Version 0.1.0 has no published release yet, so none of these downloads exists until it does.

- **Debian, Ubuntu and derivatives (`.deb`), Fedora, RHEL and derivatives (`.rpm`)**: two packages, `housewerk` (the
  command line, man page, completions, polkit policy) and `housewerk-gui` (the window and its menu entry), which depends
  on `housewerk`. The packages enable and start nothing. The `housewerk` in the package is the static one below, so the
  package needs no library; `housewerk-gui` is linked against the system's libraries.
- **CLI tarball** (`housewerk-<version>-linux-<arch>.tar.gz`): the static `housewerk` with its license, as a folder.
- **Static `housewerk`** (`housewerk-static-<version>-linux-<arch>`): the whole command line and `housewerk tui` in one
  file linked against musl, which needs no shared library and runs on any Linux 4.18 or newer whatever its libc. It
  has no update check (no network code); the man page and completions come with the packages. It reads users and
  groups from `/etc/passwd` and `/etc/group` (and nscd when it runs), not through NSS modules: users and groups that
  exist only in LDAP or SSSD are not seen, so on such a machine `--all-users` misses their homes and their
  supplementary groups are not given to the worker that cleans their files. There, build from source (below). Save it
  as `housewerk` and make it executable.
- **`housewerk-light`**: one static binary (musl) for old systems: RHEL/CentOS 7, Ubuntu 14.04, Debian 8 and similar.
  It has only the core features (scan, plan, clean, explore, list-all, check-space, exclusions, custom items,
  history, interactive). No window, no schedule, no memory or process tools, no `serve`.
- **AppImage**: the window, when the release provides it.
- **Arch Linux (AUR)**: `packaging/arch/PKGBUILD`, split into `housewerk` and `housewerk-gui`.
- **From source**: see below.

Each release has a `SHA256SUMS` file, signed; verify downloads with `sha256sum -c SHA256SUMS`.

### From source

```bash
git clone https://github.com/Emre-Balci/housewerk.git
cd housewerk
git submodule update --init
git -C external/letterwerk submodule update --init external/stb
cmake --preset gcc-release && cmake --build --preset gcc-release
./build/gcc-release/housewerk help
```

You need CMake 3.21 or newer (older distributions ship an older one: install it from pip or Kitware), Ninja and GCC 9
or newer (or Clang). The window also needs GLFW 3.3 and OpenGL headers (`libglfw3-dev`, `libgl-dev`); it is skipped
where they are missing. The preset `headless` builds without the window, as on a server, and `light` builds the
`housewerk-light` feature set. See [CONTRIBUTING.md](../CONTRIBUTING.md) for all presets.

## Quick start

```bash
housewerk scan                                # what could be cleaned, per group and item
housewerk plan --group=safe                   # exactly which folders and files would go; changes nothing
housewerk clean --group=safe --dry-run        # shows the plan and the size, changes nothing
housewerk clean --group=safe                  # shows the plan, asks "Continue? [y/N]", then cleans
```

`--yes` skips the question (needed in scripts), `--trash` moves your own files to the trash instead of deleting them
(`--no-trash` deletes for good what goes to the trash by default: the file finder's items),
`--json` prints machine-readable output, `--item=ID` picks single items, `--mount=PATH` limits to one file system.
Other useful commands:

```bash
housewerk explore ~ --depth=2                 # what fills your home
housewerk check-space --threshold-percent=10  # exit code 1 when free space is below 10 percent
housewerk check-space --nagios --warning=20 --critical=10   # a Nagios/Icinga check: status line, exit 0/1/2/3
housewerk history --last=10
housewerk tui                                 # the same commands in a full-screen terminal UI
sudo housewerk scan --group=system            # system items need root
```

When a command could not do all you asked without root (`plan` or `clean` of items that need root, `free-memory
--drop-caches`, or `network`, `check-restart` and `log-growth` that could not see other users' programs, processes or
logs), it asks on a terminal: "Run it again as root? sudo asks for your password. [y/N]". On yes, `sudo` runs the same
command and asks for your password itself, in the terminal; Housewerk never sees it. The command run as root shows its
own plan and asks its own questions, as `sudo housewerk ...` typed by hand would. Nothing is asked in scripts, with
`--json`, or when stdin or stdout is not a terminal. In the terminal UI, System > Run as root (sudo) closes it, lets
sudo ask for your password, and opens the terminal UI as root; quitting that one brings you back, and a command that
needed root says so in its output.

On a desktop, start `housewerk-gui`. It never runs as root. For system items choose Engine > This computer as
administrator: the window asks polkit (`pkexec`) to start `housewerk serve --stdio` as root and talks to it; the window
itself stays unprivileged. To clean a server, choose Engine > Connect to a server... and type its name as for ssh
(`admin@server1`, or an alias of `~/.ssh/config`): the window runs `housewerk serve --stdio` there through ssh, with
`sudo -n` if you tick "As administrator". It cannot type a password, so use an ssh key or ssh-agent, connect once
with ssh in a terminal so the server is in `known_hosts`, and for sudo allow housewerk without a password. Only the
cleaner works on the server; the other panels keep showing this computer and say so.

In the terminal UI, System > Connect to a server opens the server's own terminal UI in the same terminal
(`ssh -t server1 [sudo] housewerk tui`): every form, the dashboard and the file manager run on the server, and quitting
there brings you back. There is a terminal, so ssh and sudo may ask for passwords. The window and the terminal UI
share the list of recent servers.

Exit codes: 0 ok, 1 some items failed or were skipped (or, for `check-space` and `update-check`, the condition was
found), 2 bad arguments, 3 aborted, 4 cancelled. `check-space --nagios` uses the Nagios plugin codes instead: 0 OK,
1 WARNING, 2 CRITICAL, 3 UNKNOWN (also for a bad option), with one status line and performance data on stdout.

## What Housewerk promises, and what it does not

Housewerk deletes files, often as root, so these rules are enforced in the engine, not in the front ends:

- Nothing is deleted that was not in the plan you confirmed (or that a scheduled policy allowed). The plan records the
  device and inode of each folder it will delete; if that changed since planning, the folder is skipped.
- The deleting code never follows a symbolic link, never crosses into another file system, and deletes relative to an
  open directory, so a path swapped for a link while it runs cannot redirect it.
- Protected paths (`/`, `/usr`, `/etc`, `/home`, every home, `/var/lib`, mount points and others), paths too broad to
  empty, pseudo file systems and your own exclusions are refused for every item, built-in or your own.
- As root, a user's files are deleted with that user's credentials, never root's.
- A scheduled or non-interactive clean only touches the groups its policy allows. Programs and packages are removed
  only when you name them one by one.
- Texts say what comes back: caches refill (the next start of a program can be slower, a build can download again),
  freed memory is used again, some changes need a restart, and sizes marked "about" or "up to" are estimates.

Nothing replaces your judgement or a backup. If you are unsure, start with `--dry-run`. `system` cleans can offer a
snapshot first (`--snapshot`, where snapper, timeshift or btrfs is present).

## Supported systems

- `housewerk` and `housewerk-gui`: the Ubuntu 20.04 / RHEL 8 generation and newer (glibc 2.28, Linux 4.18). Where a newer
  kernel interface is missing, such as cgroup v2 on a cgroup v1 system, the feature that needs it says so.
- The static `housewerk`: any Linux 4.18 or newer with any libc (it brings its own).
- `housewerk-light`: any Linux 3.10 or newer with any libc.

## Updates and privacy

Housewerk sends nothing anywhere unless you ask. `housewerk update-check` asks GitHub once, on request, whether a newer
version exists; it only tells you and never downloads or installs. The window has a setting for a weekly check that is
off by default, and it never runs as root. Distribution packages are built without the update check: your package
manager updates Housewerk.

## Coming from Cleanux

Housewerk is the successor of Cleanux, with new names everywhere. It does not read Cleanux's files. To keep yours, copy
them before the first start, as the user and, if you cleaned as root, as root:

| Cleanux | Housewerk |
|---|---|
| `cleanux`, `cleanux-gui`, `cleanux-light` | `housewerk`, `housewerk-gui`, `housewerk-light` |
| `~/.config/cleanux`, `~/.local/state/cleanux` | `~/.config/housewerk`, `~/.local/state/housewerk` |
| `/etc/cleanux`, `/var/lib/cleanux` | `/etc/housewerk`, `/var/lib/housewerk` |
| `cleanux-clean.timer` | `housewerk-clean.timer`: remove the old timer with `cleanux schedule remove`, then set it again |
| the metrics `cleanux_*` | `housewerk_*`: change your dashboards and alerts |
| `"common"` in `version --json` | `"taktwerk"` |

`housewerk fleet` and the window's "Connect to a server" need `housewerk` on the servers too.

## The merge gate

Every pull request runs [hemmwerk](https://github.com/Emre-Balci/hemmwerk), a set of strict checks: warnings, clang-tidy,
narrowing, ignored results, recursion, test builds with GCC, Clang and four sanitizers, and fuzzing. On Ubuntu 26.04 (WSL
is fine):

```bash
bash hemmwerk/checks/install_tools.sh      # once
python3 hemmwerk/checks/run.py             # every check of a merge
python3 hemmwerk/checks/run.py planted     # does every check find its planted faults?
```

`gate/gate.toml` has the settings, and the reason for each check that is off. The gate covers
the engine, `src/core` and `src/platform`: the code that decides what is deleted, and deletes it. The catalog, the
features, the terminal UI and the window are built and tested by the CI workflow only. `gate/baseline.txt` lists the old
findings that may stay until somebody changes their line; it can only shrink.

## More

[ARCHITECTURE.md](ARCHITECTURE.md) (how it is put together and why), [FEATURES.md](FEATURES.md) (every feature),
[CONTRIBUTING.md](../CONTRIBUTING.md), [CHANGELOG.md](../CHANGELOG.md).

## License

MIT, see [LICENSE](../LICENSE).
