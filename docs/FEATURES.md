# Features

Every feature of DiskCleaner, an older cleaner for Windows, and its Linux counterpart, then what Housewerk adds. The
"Phase" column is the order in which they were built. A feature is done when it works from the CLI
(with `--json`) and, where it has a window in DiskCleaner, in the GUI.

## 1. Cleaning catalog

DiskCleaner's seven groups become seven groups with the same safety meaning:

| DiskCleaner group | Housewerk group | Linux contents (examples; the catalog files are the full list) | Phase |
|---|---|---|---|
| Safe to delete now | `safe` | `~/.cache/thumbnails`; browser caches (Firefox, Chrome, Chromium, Brave, Vivaldi, Opera, Edge, plus their snap/flatpak copies); Electron app caches (VS Code, Cursor, VSCodium, Slack, Discord, Teams, Element, Spotify's Electron part); Steam shader cache; user crash reports; package manager download caches (npm, pip, Yarn 1, pnpm, NuGet, Composer, Poetry, Corepack, node-gyp); old VS Code server builds and extension versions; the VS Code C++ cache; old files in `/tmp` and `/var/tmp` of this user; `~/.xsession-errors` when large; flatpak apps' caches (`~/.var/app/*/cache`); `.desktop` files and `~/.local/bin` links of programs that are gone | 5 |
| Developer caches | `developer` | Maven, Gradle, Cargo, Go, Deno, Yarn 2+, Bun, uv, vcpkg, Dart/Flutter, sbt/Ivy, Coursier, ccache/sccache, Bazel, Playwright/Puppeteer/Cypress/Selenium browsers, Electron downloads, JetBrains caches of old IDE versions, `conda clean --all` per install, Docker and Podman build cache and unused images (`docker builder prune`, `system prune`, `image prune -a`; never volumes), caches moved by environment variables (`npm_config_cache`, `GOCACHE`, `CARGO_HOME`, `GRADLE_USER_HOME`...), stale project build output | 5 |
| Your own files and apps | `personal` | The trash (per file system, freedesktop.org spec), `lost+found` contents (root), installers and images in Downloads (`.deb`, `.rpm`, `.AppImage`, `.iso`, `.run`, `.img`), Spotify and Telegram caches, AI models (Hugging Face, PyTorch hub, Ollama, LM Studio, GPT4All) | 5 |
| Needs administrator rights | `system` (root) | apt/dnf/yum/pacman/zypper/apk package caches; orphaned packages (`apt autoremove`, `dnf autoremove`, `pacman -Qdtq`); removed packages' leftover configuration (dpkg `rc`); old kernels (keeping the running and newest); journal (`journalctl --vacuum-size/time`); rotated logs in `/var/log` (`*.gz`, `*.[0-9]`, `*.old`); `/var/crash` and systemd coredumps; old files in `/tmp` and `/var/tmp` of every user; disabled snap revisions; unused flatpak runtimes; rootful Docker/Podman and `crictl rmi --prune`; snapd's cache; old `/var/cache/*` of known tools (man-db is left: small) | 5 |
| Installed programs | `packages` | The biggest installed packages (dpkg `Installed-Size`, `rpm -qa --qf`, `pacman -Qi`), snaps, flatpaks and AppImages, plus per-user tool installs (nvm, pyenv, rustup toolchains, SDKMAN candidates, JetBrains Toolbox apps). Removed by their own package manager, one named item at a time | 5 |
| Hidden without administrator rights | `hidden` | Other users' homes, `/root`, `/var/lib/docker`, `/var/lib/containers` — sized only as root | 5 |
| Don't delete | `reference` | Swap files, `/var/lib/docker` volumes, VM images (`/var/lib/libvirt/images`), databases (`/var/lib/mysql`, `/var/lib/postgresql`), snaps themselves, WSL's own system folders. Shown, never tickable | 5 |

Behaviour kept from DiskCleaner:

| DiskCleaner | Housewerk | Phase |
|---|---|---|
| Every fixed drive is checked; Drive column; Show drive filter; free space per drive | Every local file system from `/proc/self/mountinfo` (ext4, xfs, btrfs, zfs, f2fs, bcachefs, ntfs3...); "File system" column with the mount point; `--mount`; free space per file system | 3, 4, 6 |
| Only items with something to free are listed; Refresh; WSL distro timeout | Same; slow probes (package managers, container engines) time out with a status | 3 |
| Details pane; open in Explorer; multi-select, Space, Ctrl+A, context menu | Details pane; open in the file manager (`xdg-open`); same keys and menu | 6 |
| Sort, search, size filter, totals of visible rows | Same | 6 |
| Plan confirmation with the exact file list | Same; the plan also lists commands and records device/inode | 3 |
| Dry run | Same | 3 |
| Files in use skipped; items skipped while their program runs | Program guard by process name/executable; open files are deleted (Linux allows it) but freed space counts only what the file system actually freed, and the status says when space is still held by a running program | 3 |
| Restart-pending check | `needs_restart_check`: refuse kernel removal while a reboot is pending (`/var/run/reboot-required`, `needs-restarting -r`) | 5 |
| Run as administrator; other-account warning | `sudo housewerk ...` (CLI) or `pkexec` backend (GUI); as root, user items target `SUDO_USER`/`PKEXEC_UID` or `--user`, with that user's credentials | 3, 6 |
| Exclusions file (`path`, wildcards, `item:<name>`), enforced in the engine | Same format, `item:<id>`; also a root-owned system policy | 3 |
| Recycle Bin option for your own files | Trash option (freedesktop.org) | 3 |
| Restore point before admin cleanups | Optional snapshot (snapper, timeshift, btrfs) before `system` cleans | 5 |
| True on-disk sizes, hard links once, freed = free-space delta | `st_blocks`, (dev, inode) once, `statvfs` delta; "up to" on copy-on-write file systems | 2, 3 |
| Persistent log with rotation | Same, in `$XDG_STATE_HOME` or `/var/log/housewerk` | 3 |
| Hardened VS Code settings edit (JSONC, atomic) | Same file under `~/.config/Code/User/settings.json` (and VSCodium, Cursor) | 5 |
| Stale project folders (node_modules, bin/obj, target, .venv, __pycache__, .gradle/build, CMake builds), roots and age settable | Same rules; default roots `~/src`, `~/source`, `~/projects`, `~/Projects`, `~/dev`, `~/code`, `~/repos`, `~/Repositories`, `~/go/src`, those that exist | 5 |
| Docker prune with dry-run size | Docker and Podman (rootful and rootless), `docker system df` style sizing | 5 |
| Store apps | Snaps and flatpaks | 5 |
| Old .NET SDKs | Old .NET SDKs and runtimes in `~/.dotnet` and `/usr/share/dotnet`, and old JDKs | 5 |
| Conda installs (dry-run JSON probe) | Same | 5 |
| Shortcuts/Apps entries of removed programs | Dangling `.desktop` files, menu entries and links | 5 |
| Squirrel leftovers, old VS Code extensions, old Visual Studio data | Old VS Code / VS Code server extensions and builds; old JetBrains IDE data | 5 |
| WSL items (run inside each distro) | Native: those items are simply the Linux catalog. Inside WSL, Windows drives are never walked | 5 |
| Compact WSL virtual disk | Not applicable on Linux; inside WSL the description points to DiskCleaner. `fstrim` hint for thin-provisioned disks and VMs (new) | 5 |

## 2. Custom items

| DiskCleaner | Housewerk | Phase |
|---|---|---|
| `custom-items.json`: name, description, group (safe/dev/yours), action (delete/deleteContents), paths, minAgeDays, guardProcess, checkedByDefault; validation rules; "(custom)" suffix | Same schema in `$XDG_CONFIG_HOME/housewerk/custom-items.json` (root: `/etc/housewerk/`), plus `id` and `tags`. Same rules: only `safe`, `developer`, `personal`; only deletion; absolute paths; not protected or too broad; a wildcard at least 3 levels below `/` and never in the home's first level. `housewerk custom-items check` validates without a scan; the GUI edits it in place | 4 |

## 3. Command line

| DiskCleaner | Housewerk | Phase |
|---|---|---|
| `--scan [--json] [--group] [--drive]` | `housewerk scan` | 4 |
| `--clean (--group | --item | --ticked) [--drive] [--dry-run] [--yes] [--recycle] [--json]`; plan printed, `Continue? [y/N]`, no-console abort | `housewerk clean` (`--trash` for `--recycle`), `housewerk plan` | 4 |
| Programs only by named `--item --yes`; `--group admin` needs `--yes` | Packages only by named `--item --yes`; `--group system` needs `--yes` and root | 4 |
| `--list-all` | `housewerk list-all` (JSON Lines streamed with `--json`) | 7 |
| `--check-space` | `housewerk check-space` | 8 |
| `--memory`, `--free-memory` | `housewerk memory`, `housewerk free-memory` | 9 |
| `--check-processes [--seconds] [--json]` | `housewerk check-processes` | 10 |
| `--help`, `--version`, exit codes 0-4, `--custom-items <file>` | Same, plus `help <command>`, man page and completions | 4, 11 |
| (no console of its own on Windows) | Native terminal program; `housewerk interactive` for a guided text mode | 4 |

## 4. Space explorer and list-all

| DiskCleaner | Housewerk | Phase |
|---|---|---|
| Space explorer window: scan a drive or folder, tree of size/share/name, 30 largest folders and files per folder, "other", reference rows for pagefile/hiberfil, catalog item covering a folder, open/copy/exclude | GUI panel and `housewerk explore` (a text tree in the terminal). Reference rows: swap files, `/proc/kcore`-like pseudo files are skipped, other file systems shown as "mount point, not counted" | 7 |
| List all: every file and folder with category and kind, totals per category, kind and item | Same; kinds by extension and, for files without one, ELF/script detection | 7 |

## 5. Scheduling, low-space check, history, updates

| DiskCleaner | Housewerk | Phase |
|---|---|---|
| Task Scheduler: daily/weekly clean of ticked `safe` (+`dev`) items; not on battery, 2-hour limit | systemd user timer (`Persistent=true`, `ConditionACPower=true`, `RuntimeMaxSec=2h`, `Nice`, `IOSchedulingClass=idle`); as root a system timer limited to the policy's groups; cron fallback without systemd | 8 |
| Check-space task at sign-in and every 6 hours, Windows notification | systemd timer; notification through `notify-send`/D-Bus on a desktop, the journal (`logger`) and an optional `--exec` hook on a server; exit code for monitoring | 8 |
| Scheduled run refused for other groups | Same check in the engine, and the policy file | 8 |
| History (`history.jsonl`, 1000 lines, window with totals) | Same, `housewerk history`, History panel | 8 |
| Opt-in weekly update check against GitHub | `housewerk update-check [--json]` on request; in the window the setting `update_check` (off by default) and a weekly background check, never as root, through `takt::net`; compiled out in distribution packages (`HOUSE_UPDATE_CHECK=OFF`), where `update-check` says the package manager updates Housewerk. It only tells that a newer version exists | 11 |

## 6. Free up memory

| DiskCleaner | Housewerk | Phase |
|---|---|---|
| Status: in use, available, commit, biggest processes | `/proc/meminfo` (available, cached, dirty, swap, `Committed_AS`/`CommitLimit`), memory pressure (PSI), zram/zswap, per-process RSS, anonymous, swap and PSS | 9 |
| Trim working sets of own processes (no admin) | Reclaim memory of the user's own cgroup (`memory.reclaim` in the user's systemd slice, where delegated) | 9 |
| Admin: system-wide trim, modified list, standby lists, file cache | Root: `memory.reclaim` on a chosen cgroup or the root; `sync` then `drop_caches` (page cache; slab separately); `compact_memory`. The cache drops are never ticked by default, as DiskCleaner's standby list | 9 |
| Honest texts; before/after available memory | Same | 9 |

## 7. Check processes

The same rule set, translated. Findings, severities and "worth a look, not proof" wording are kept.

| DiskCleaner finding | Housewerk finding (source) | Phase |
|---|---|---|
| HighCpu (machine share, one core spinning) | Same (`/proc/<pid>/stat` over the sample) | 10 |
| HighMemory | Same (RSS/PSS ≥ 1 GB and 20% of RAM) | 10 |
| HandleLeak | Many open descriptors (≥ 10,000, or ≥ 80% of its `RLIMIT_NOFILE`) | 10 |
| GdiLeak | Near its limits: threads near the cgroup's `pids.max`, memory near `memory.max` | 10 |
| ManyThreads | Same (≥ 1,000) | 10 |
| Frozen | Stopped (`T`), or in a frozen cgroup | 10 |
| NotResponding | Stuck in uninterruptible sleep (`D`) for the whole sample (hung I/O, NFS) | 10 |
| Leftover | Idle helper (node, python, java, dotnet, language servers, ssh-agent...) without a terminal whose parent ended (re-parented to init or a subreaper) | 10 |
| Zombies (ended processes kept alive) | Zombies (`Z`) grouped by name, with the parent that does not reap them | 10 |
| ManyCopies | Same | 10 |
| HighDiskIo | Same (`/proc/<pid>/io`; other users' only as root) | 10 |
| HighNetwork | Per-process TCP bytes from `sock_diag` (`tcp_info`), mapped to processes through socket inodes (others' only as root) | 10 |
| ManyConnections | Same | 10 |
| WindowsNameImpostor | System name impostor: a kernel-thread-looking name (`[kworker/0:1]`) with an executable, or a daemon name (sshd, systemd, cron, dbus-daemon) running from outside the system folders, or one letter away from one | 10 |
| HiddenExtension | Disguised name: `invoice.pdf` with an executable, right-to-left override, trailing spaces | 10 |
| RunsFromRecycleBin | Runs from the trash | 10 |
| UnsignedInUserFolder | Not from a package, in a writable folder: executable not owned by any package (`dpkg -S`, `rpm -qf`, `pacman -Qo`) running from `/tmp`, `/dev/shm`, `/var/tmp` (suspicious) or a home's hidden folder (warning) | 10 |
| RunsFromTemp | Packaged-looking program from Downloads or `/tmp` (note) | 10 |
| ImageDeleted | Program file deleted while running; a file replaced by a package upgrade is only a note ("restart to use the new version"), an anonymous `memfd:` executable is suspicious | 10 |
| ListensUnsigned | Listens on a port, not from a package | 10 |
| End process... (refuses self, critical, core) | SIGTERM, then SIGKILL after a wait, after confirming; refuses PID 1, kernel threads, itself, the session's own sshd and shell, systemd, dbus, the display server and other users' processes without root. Send a signal (owner, 2026-12-21; step 82): one signal the person chooses from TERM, INT, HUP, QUIT, KILL, STOP, CONT, USR1 and USR2, after the same refusals and the same-program check (start time, pidfd), then whether it ended, paused or runs again; `housewerk send-signal PID [--signal=NAME] [--yes]` (a numbered menu on a terminal when no signal is named, a question unless --yes), a TUI form, and a choice in the window's End process popup. Before step 82 the CLI never ended anything | 10, 82 |

New Linux findings: `LD_PRELOAD` set in a process's environment (own or as root), a tracer attached (`TracerPid`),
services still using deleted libraries after an upgrade (the `needrestart` check, as a note per service).

Live monitoring (owner, 2026-12-21; step 83): `housewerk processes [--sort=cpu|memory|io] [--seconds=N] [--top=N]
[--json]` measures once; with `--watch [--count=N]` it follows live, a sample every interval (1 s) until Ctrl+C or
`--count`. On a terminal one screen is redrawn: the machine's CPU and the memory in use, each with a sparkline of the
last two minutes and its peak, the cores, the load (/proc/loadavg) and swap, how many processes and threads there are,
how many run, are stuck in D and are zombies, and the busiest processes by CPU (100% is one core, as top), memory or
disk (another user's disk use only as root: "-"). In a pipe, one line per sample, or JSON Lines with `--json`. It reads
/proc only (no executables, environments or descriptors each second). The TUI's dashboard has live "CPU" (a gauge)
and "Load (1 min)" tiles, and "Top processes" and "Watch processes" forms; the window's Processes panel has a Live
tab (refreshed every second while shown, Pause, by CPU, memory or disk) with CPU and memory graphs and the table,
where a selected process can be ended or sent a signal through the End process dialog.

## 8. Distribution and project

| DiskCleaner | Housewerk | Phase |
|---|---|---|
| CI build and tests, release workflow, exe + SHA256 | GitHub Actions: presets, container tests, release of `.deb`, `.rpm`, AppImage, CLI tarball + SHA256 | 1, 11 |
| Code signing | Signed release checksums (minisign or GPG) and signed repository metadata later | 11 |
| Scoop, winget | AUR, a PPA/COPR later, Flathub is not suitable (the sandbox hides the files to clean) | 11 |
| Version header, About box | `housewerk version`, About panel, generated version header | 1 |
| Strings to resources | One string table (`core/text`), translations later | 6 |
| Dark mode, DPI | Theme following the desktop, content scale | 6 |
| LICENSE, CHANGELOG, CONTRIBUTING, issue templates | Same | 1 |

## 9. New in Housewerk (beyond DiskCleaner)

Planned after parity (phase 12 of the roadmap), in rough order of value for servers:

1. **Remote cleaning from the window**: the GUI drives `ssh host housewerk serve --stdio` (the design already needs this
   for pkexec). Step 68: Engine > Connect to a server..., with ssh keys or ssh-agent only (BatchMode), optionally
   through `sudo -n` there, and the servers that worked remembered. Only the cleaner works remotely for now; the
   other panels say they show this computer (they need protocol methods of their own). Step 72: the terminal UI's
   System > Connect to a server opens the server's own TUI in the same terminal (`ssh -t host [sudo] housewerk tui`)
   and comes back when it is quit; the recent servers are the window's list.
2. **All users** (`--all-users`, root): one pass over every account's caches on a shared server, each with the
   user's own credentials (planned in phase 5, listed here as new).
3. **Terminal UI** (`housewerk tui`): the cleaner list and the explorer with keyboard navigation in a terminal,
   ncdu-like, for servers. Built on bordwerk (ARCHITECTURE.md 8.1): the commands as forms, a dashboard, a file manager whose
   "Empty this folder" goes through the engine. Step 63; a tickable cleaner list in the TUI is still to come.
4. **Monitoring output**: a Prometheus textfile exporter (`housewerk metrics`) for reclaimable bytes per group and file
   system; a Nagios-style `check-space` mode. Steps 66 (`check-space --nagios`) and 67 (`housewerk metrics`).
5. **Services to restart** after upgrades (deleted libraries in use), with the command to restart each. Step 69:
   `housewerk check-restart [--json | --nagios]`, the Restarts panel and a TUI form. Reads `/proc/<pid>/maps` for
   system code (under /usr, /lib*, /bin, /sbin, /opt) marked "(deleted)", groups by systemd unit (cgroup v2, or v1's
   `name=systemd`): system services (`systemctl restart`), systemd itself (`daemon-reexec`), user services (as the
   user, `systemctl --user restart`), login sessions (log out and in), containers and other programs (restart them).
   Reboot: the newest installed kernel of the running flavour (`/usr/lib/modules`) against the running one, the
   running kernel's modules removed (Arch), `/run/reboot-required` and its packages; not compared in a container
   or under WSL. Only reads; never restarts anything. `--nagios`: WARNING when something needs a restart or reboot,
   UNKNOWN without root.
6. **Large and old files finder**, and **duplicate files** (by size, then hash) in chosen folders, as personal items.
   Step 70: `housewerk find-files [PATH...] [--large] [--old] [--duplicates] [--json]`, a report and a TUI form. By
   default it searches the account's user folders (Downloads, Documents, Pictures, Videos, Music, Desktop, from
   `user-dirs.dirs`); hidden files only with `--hidden`; no link followed, no other file system entered, a file with
   several hard links counted once. Large: at least `--large-mb` (250). Old: not changed for `--old-days` (730) and at
   least `--min-mb` (1). Duplicates: same size, same sample hash (first and last 64 KiB), then compared byte by byte,
   so a set is never a guess; the oldest copy is the one to keep. Reads only. Step 71: the same as cleaner items,
   for each user who turns them on (`finder_items` in settings, a checkbox in the window): one per large file, per
   old file and per duplicate set, in the personal group, never ticked, left out of the total, and to the trash
   unless the clean says `--no-trash`. The copy kept is never an item, nor is any file of a listed set a large or
   old item. A set's action ("remove-copies") compares each copy with the kept file again when planning, and
   plans nothing when the kept file is gone; the plan's identity (with ctime) refuses a copy changed after that.
7. **Log growth watch**: which logs and journals grow fastest, and journald/logrotate limits to set. Step 74:
   `housewerk log-growth [--top=N]` and a TUI form (System > Log growth). It walks /var/log (no link followed, no
   other file system entered) and groups each log with its rotated copies (`.1`, `.2.gz`, `-20261201`, `.old`);
   the journal's folders count as one log each. A rate is estimated at once from the files' times: the bytes
   written since the last rotation (the newest copy's time) or since the file was made (statx's birth time), and for
   the journal, the bytes kept over the time its archived files cover (their names hold their first entry's time).
   Each run keeps the sizes it saw (`log-sizes.txt` in the state folder; one sample an hour, 90 days, 32 per log);
   once they cover a day the rate is the measured one, rotations included. Limits: journald's SystemMaxUse,
   MaxRetentionSec and Storage from journald.conf and its drop-ins (or the default, 10% of the file system up to
   4 GiB), and the logrotate rules of /etc/logrotate.conf and what it includes. Advice only, never written by
   Housewerk: a journald drop-in when the default keeps far more than 30 days, how to find what logs most when the
   limit keeps less than a week, a rule for a large log no logrotate rule covers, a `maxsize` for a rule that lets a
   log reach 512 MiB between rotations. Not in housewerk-light; without root, logs it cannot read are counted.
8. **Fleet mode**: run `scan --json` over a list of hosts through ssh and aggregate. Step 75: `housewerk summary
   [--json]` (also in housewerk-light) tells one machine at a glance: what the cleaner could free by group, the free
   space of each local file system, and the counts of `check-restart` with whether to reboot. `housewerk fleet
   [SERVER...] [--servers=A,B] [--hosts=FILE] [--sudo] [--parallel=N] [--timeout=SECONDS] [--json]` runs `housewerk
   summary --json` on each server over ssh (keys or ssh-agent only, BatchMode, to servers already in known_hosts;
   `sudo -n` with --sudo), 8 at a time by default, and shows a row per server (could free, least free space,
   restarts, reboot), why each silent one did not answer (ssh, sudo asking for a password, Housewerk missing or too
   old), and the totals by group. A TUI form (System > Servers at a glance) with the recent servers filled in. Only
   reads, there and here; never cleans. Step 76: the window's Fleet panel: the servers typed (the recent ones
   filled in) or a hosts file, sudo and how many at a time, Ask and Stop, the same table and totals, Copy as JSON.
9. **Container hosts**: Kubernetes node image garbage collection advice, dangling containerd snapshots.
10. **Translations** of the string table.
11. **Network at a glance** (owner, 2026-12-21): what uses the network, which ports are in use, who is connected.
    Step 78: `housewerk network [--usage] [--ports] [--connections] [--who] [--seconds=N] [--top=N] [--all] [--json]`,
    the window's Network panel (refreshed every 2 seconds, a filter) and a TUI card (Network: usage, ports in use,
    connections, who is connected). Usage: each interface's state, rates and totals (/proc/net/dev, operstate), and
    each process's TCP traffic and number of connections (sock_diag's tcp_info, mapped to processes through the
    socket inodes of /proc/<pid>/fd), measured over `--seconds` (1 by default; 0: totals only). Ports: every TCP
    socket listening and UDP socket bound and unconnected, with its address ("every address" when the IPv4 and IPv6
    sockets of one program are both on any address; "this machine only" for loopback), the program (every process
    holding it, as nginx's workers share their master's), the user and the connections to it. Connections: both
    ends, state, in or out (in: to one of this machine's listening ports), the program, the bytes moved and the rate;
    other machines first; closing ones (time-wait) only with `--all`. Who: the other machines connected to this one,
    by address, with the ports and programs they use, and who is logged in (utmp, `/run/utmp`; ended sessions left
    out; a system without utmp says so). A program is named by its first argument's file name ("node", not the
    "MainThread" its main thread is renamed to). Without root, other users' programs cannot be seen: their sockets are
    counted and the note says to run it as root. Only this network namespace is seen. Only reads; not in
    housewerk-light. Step 80, live monitoring (owner, 2026-12-21): `housewerk network --watch [--seconds=N] [--count=N]
    [--top=N] [--json]` takes a sample every interval (1 s by default) until `--count` samples or Ctrl+C (exit code 4,
    as any command stopped that way). On a terminal it redraws one screen: what comes in and goes out over every
    interface but the loopback, each with a sparkline of the last two minutes and its peak, the connections to other
    machines (how many in) and the ports in use, each interface's rates, and the busiest programs; lines are cut to
    the terminal's width so a redraw never wraps. In a pipe or a log, one line per sample (time, in, out,
    connections, the busiest program), or one line of JSON with `--json`. The TUI's dashboard gets live tiles
    "Network in" and "Network out" (KiB/s, with bordwerk's sparklines, from /proc/net/dev each second) and "Connections",
    and the Network card a "Watch the network" form (a line per interval until Cancel or its count). The window's
    Network panel refreshes every second and draws the in and out traffic of the last two minutes on its Usage tab.
    Step 81, closing a connection (owner, 2026-12-21; ARCHITECTURE.md 8.3): `housewerk close-connection --local=A --remote=B
    [--yes]` closes the TCP connection with those two ends (as `--connections` prints them) through SOCK_DESTROY, as
    root only, after asking (or with `--yes`); refused: a listening port, a closing connection, and the one this
    program runs over (its own ssh session). The kernel resets it; the program may connect again, which the result
    says. The TUI has a "Close a connection" form (bordwerk asks first); the window offers the command to copy.
12. **Root when needed** (owner, 2026-12-21): a way to give the sudo password where a command needs root, in the
    command line and the TUI. Step 79 (ARCHITECTURE.md 8.2): a command that could not do all it was asked without root says
    why (`plan`/`clean` with items left out as "needs root", `free-memory` asked to drop caches, slab or compact,
    `network` with other users' sockets hidden, `check-restart` with other users' processes unread, `log-growth` with
    logs unread); then, only on a terminal (stdin and stdout), not with `--json`, not as root, and not after the person
    said no or cancelled, the command line asks "Run it again as root? sudo asks for your password. [y/N]" on stderr
    and on yes runs `sudo -- <housewerk> <the same words>` at the terminal and exits with its status. sudo asks for the
    password itself; Housewerk never reads it. The TUI's System > Run as root (sudo) (not shown as root) ends bordwerk, runs
    `sudo -- <housewerk> tui` in the terminal and opens the TUI again when that one is quit; a command run in the TUI
    that needed root ends with a line saying so. The window keeps pkexec (Engine > This computer as administrator).
    Also in housewerk-light (the command line part).
13. **Text editor** (owner, 2026-12-21; step 84; ARCHITECTURE.md 8.4): edit files while browsing, with an editor of Housewerk's
    own. `housewerk edit FILE [--read-only]` (also in housewerk-light), Enter (or "Edit (Housewerk)" in the actions, a) on a
    file of the TUI's file manager (the TUI hands the terminal to the editor and comes back to the file manager, in the
    file's folder), and "Edit..." on a file of the window's Explorer panel (a window of its own, files up
    to 4 MiB). Keys as nano's: arrows, Home, End, PgUp, PgDn, typing, Enter, Tab, Backspace, Delete, ^S save,
    ^Q quit (asks when something is not saved), ^F find, ^N find the next, ^G go to a line, ^Z undo. UTF-8,
    line ends (LF or CRLF) and the last line end kept; files up to 16 MiB; a binary file, a file the account may not
    write, or `--read-only`, opens read-only. Safe on disk: a link or
    anything but a regular file is refused (never followed), the save goes to a new file renamed over the old one with
    its mode (and owner, as root), a file with hard links is written in place, and a file that changed on disk since
    it was opened is not overwritten unless the person says so. Safe on screen: control characters are shown as ^X,
    C1 and broken UTF-8 as "?", so a file cannot drive the terminal. As root (owner's choice) it saves, but asks once
    more before the first save of a file root owns. On SIGTERM or SIGHUP with unsaved changes the text goes to
    "FILE.save".

## 10. housewerk-light

A static command line for old systems (Linux 3.10+, any libc). It has the core of Housewerk and nothing that needs
newer kernels, systemd, a network library or a display:

| In `housewerk-light` | Not in `housewerk-light` |
|---|---|
| `scan`, `plan`, `clean` with dry run, trash, exclusions, the policy file, history | `serve` (and so the window's remote and pkexec backends) |
| The whole catalog except items needing full-only interfaces (marked per provider) | `schedule` (systemd timers; a cron line is printed instead by `help schedule`) |
| `--user`, `--all-users`, the privilege drop worker | `memory`, `free-memory` (cgroup v2, PSI) |
| `list-all`, `explore` | `check-processes` (`sock_diag`, cgroup files), `network` (`sock_diag`) |
| `check-space` with `--notify log`, `--exec` and `--nagios` | Desktop notifications, `update-check` |
| `check-restart` with `--json` and `--nagios` | |
| `find-files` with `--json` | |
| | `tui` (bordwerk's terminal UI), `metrics` (the Prometheus exporter) |
| `custom-items`, `exclusions`, `history`, `interactive`, `edit`, `version`, `help` | |

Users of glibc's NSS sources other than files (LDAP, SSSD) are not seen by the static musl builds' `getpwent` (this
one and the static `housewerk`): their caches are not cleaned. On such systems use the packages or the tarball, which
use glibc. (An earlier text promised a `--home=PATH` option for them; it does not exist.)
