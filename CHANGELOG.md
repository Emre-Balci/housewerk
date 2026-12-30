# Changelog

All notable changes to this project are documented here. The format is based on
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project follows
[Semantic Versioning](https://semver.org/).

## [Unreleased]

### Changed

- Cleanux is now Housewerk, with new names for the programs, the settings, state and log folders, the systemd timer and
  the metrics. Nothing of Cleanux is read: docs/GUIDE.md, "Coming from Cleanux", says what to copy.
- `version --json` has `"taktwerk"` in place of `"common"`.
- The terminal UI is bordwerk, the successor of Deck, with its later fixes: pastes, copies and moves in the file manager,
  long output, stopping programs. It writes its settings only when one has changed.

### Fixed

- The window could mix up user accounts, such as one account's name with another's home folder, when two of its jobs
  listed them at the same time. The listings now wait for one another.
- Changing a setting in a JSON file with comments (such as VS Code's) wrote the new line into a comment, when the last
  setting had a comment with a comma in front of its trailing comma. Found by the fuzzer of the merge gate.

### Added

- A text editor of Housewerk's own, to edit files while browsing: `housewerk edit FILE` (also in `housewerk-light`),
  Enter on a file of the TUI's file manager (also "Edit (Housewerk)" in its actions), and "Edit..." on a file of the
  window's Explorer panel.
  nano-like keys (^S save, ^Q quit, ^F find, ^G go to a line, ^Z undo); line ends kept; links refused; a save
  never overwrites a file that changed on disk without asking; binary files open read-only; as root it asks once more
  before saving a file root owns.
- Live process monitoring: `housewerk processes` shows the busiest processes by CPU, memory or disk (`--sort`) and the
  machine's CPU, memory, load and process counts; with `--watch` it redraws every second with sparklines of the CPU
  and memory until Ctrl+C (one line per sample in a pipe, JSON Lines with `--json`). `housewerk tui` gets live CPU and
  load tiles and "Top processes" and "Watch processes" forms; the window's Processes panel gets a Live tab whose
  processes can be ended or sent a signal.
- `housewerk send-signal PID`: sends a process the signal you choose (SIGTERM, SIGINT, SIGHUP, SIGQUIT, SIGKILL,
  SIGSTOP, SIGCONT, SIGUSR1, SIGUSR2): a numbered menu on a terminal, or `--signal=NAME`; it asks first (`--yes` in
  scripts) and tells whether the process ended, paused or runs again. The same refusals as End process (process 1,
  kernel threads, system and desktop services, what Housewerk runs in; other users' processes only as root), and a
  reused process number never gets the signal. Also a "Send a signal" form in `housewerk tui` and a choice of signal in
  the window's End process dialog.
- `housewerk close-connection --local=A --remote=B`: closes the TCP connection you choose by its two ends, as
  `housewerk network --connections` shows them. Root only (on a terminal it offers sudo), it asks first (`--yes` in
  scripts), and it refuses listening ports, connections already closing and the connection you work over (your own
  ssh session). The program sees the connection reset and may connect again. Also a "Close a connection" form in
  `housewerk tui`; the window's Network panel offers the command to copy, as it never runs as root.
- Live network monitoring: `housewerk network --watch` redraws a screen every second (`--seconds=N`) with what comes
  in and goes out, a sparkline of the last two minutes and the peak of each, the connections, each interface and the
  busiest programs, until Ctrl+C or `--count=N`; in a pipe it prints one line per sample, or JSON Lines with `--json`.
  `housewerk tui` gets live Network in, Network out and Connections tiles on its dashboard and a "Watch the network"
  form; the window's Network panel refreshes every second and graphs in and out traffic.
- Root when needed: when a command could not do all you asked without root (`plan`/`clean` of items that need
  root, `free-memory --drop-caches`, `--slab` or `--compact`, or `network`, `check-restart` and `log-growth` that
  could not see other users' programs, processes or logs), it asks on a terminal whether to run it again as root;
  `sudo` then runs the same command and asks for your password itself, so Housewerk never sees it. Nothing is asked in
  scripts or with `--json`. In `housewerk tui`, System > Run as root (sudo) reopens the terminal UI as root after sudo
  asks for your password, and a command that needed root says so.
- `housewerk network`: the network at a glance. `--usage`: each interface's state, rates and totals, and the programs
  using the network with their TCP traffic and connections; `--ports`: which TCP and UDP ports are in use, by which
  program and user, and how many connections each has; `--connections`: every connection with both ends, its state,
  in or out, its program and its rate (closing ones with `--all`); `--who`: the other machines connected to this one
  and who is logged in. All of them without a choice; rates over `--seconds` (1 by default). `--json`, the window's
  Network panel and a Network card in `housewerk tui`. It only reads; other users' programs need root. Not in
  `housewerk-light`.
- `housewerk tui`: a full-screen terminal UI built on bordwerk (`external/bordwerk`), for terminals and SSH sessions. Its hub
  holds the cleaner (scan, plan, clean), the explorer and list-all, memory, freeing memory, the process and space
  checks and the history, each as a form made from the command's options; a dashboard of the used share of every
  local file system, memory available and pressure, what the last scan found and what Housewerk freed so far; a file
  manager whose action "Empty this folder" goes through the cleaner, so protected paths, folders too broad to empty
  and exclusions are refused as everywhere; and optional badges. Each command is the command line's own, run with the
  same rules: `clean` and `free-memory` ask first, and packages stay a command-line choice (`--item`). As root
  (`sudo housewerk tui`) its file manager is read-only, so only the cleaner deletes. Not in
  `housewerk-light`; builds can leave it out with `-DHOUSE_BUILD_TUI=OFF`.
- `check-space --nagios`: the free-space check as a Nagios/Icinga plugin, with `--warning` and `--critical` limits
  (percent free, or `--warning-gb`/`--critical-gb`), one status line with performance data, and exit codes 0 OK,
  1 WARNING, 2 CRITICAL, 3 UNKNOWN (also for a bad option). Without `--nagios`, `check-space` is unchanged.
- `housewerk find-files`: large, old and duplicate files in your user folders (Downloads, Documents, Pictures, Videos,
  Music, Desktop) or the folders you name. Duplicates have the same size and sample, then are compared byte by byte,
  so a reported set is never a guess; in each, the oldest copy is the one to keep. Hidden files only with
  `--hidden`; links are not followed and other file systems are not entered. It only reads. `--json`, a form in
  `housewerk tui`, and in `housewerk-light`.
- `housewerk tui` connects to servers: System > Connect to a server opens the server's terminal UI in the same terminal
  (`ssh -t server [sudo] housewerk tui`), with every form, the dashboard and the file manager running there, and
  quitting it brings you back. ssh and sudo may ask for passwords. The recent servers are shared with the window.
- The file finder's finds as cleaner items, off until you turn them on (the window's settings, or
  `"finder_items": true` in `settings.json`): one row per large file, old file and set of duplicates, in the
  personal group, never ticked and not counted in the total. They go to the trash (`clean --no-trash` deletes them
  for good). A duplicate set removes only the other copies, each compared with the kept one again before planning;
  the kept copy is never offered.
- `housewerk check-restart`: after upgrades, which services, user services, login sessions, containers and programs
  still run code an upgrade removed or replaced, each with the command that restarts it, and whether the machine
  needs a reboot (a newer kernel installed, the running kernel's modules removed, `/run/reboot-required`). It only
  reads: the commands are for you to run. `--json`, and `--nagios` for Nagios/Icinga (WARNING when something needs a
  restart). Run it with `sudo` to see every service. Also a Restarts panel in the window (your own processes, with
  Copy command), a form in `housewerk tui`, and in `housewerk-light`.
- The window cleans other machines: Engine > Connect to a server... runs `housewerk serve --stdio` there through ssh
  (`sudo -n` optionally, for root's engine) and drives it as it drives pkexec's engine. It signs in only with an ssh
  key or ssh-agent, to a server already in known_hosts, since the window has no terminal to ask; the servers that
  worked are listed in the menu (`~/.config/housewerk/servers.txt`). Only the cleaner works on the server: the other
  panels say they show this computer. The Engine menu's items are now "This computer" and "This computer as
  administrator".
- `housewerk metrics`: a scan written in the Prometheus text format, for node_exporter's textfile collector: what each
  group could free on each file system (`housewerk_reclaimable_bytes`, `housewerk_reclaimable_items`), how the scan went,
  and what the cleans in the history freed. It takes `scan`'s options and `--output=FILE`, which replaces the file
  atomically; run it from your own timer. Not in `housewerk-light`.
- A static `housewerk` (`housewerk-static-<version>-linux-<arch>`): the whole command line and `housewerk tui` in one file
  linked against musl, which needs no shared library and runs on any Linux 4.18 or newer whatever its libc. Built with
  the `static` preset in Alpine; it has no update check.
- `housewerk log-growth`: which logs and journals grow fastest, each with its rotated copies, how much it grows a day
  and how that was found (since its last rotation, since it was made, the journal's span of entries, or measured
  between runs once they cover a day); the journald and logrotate limits in force; and advice on the limits to set,
  with the file and its lines (a journald drop-in, a logrotate rule, a `maxsize`). Housewerk writes none of them; it
  keeps only its own samples (`log-sizes.txt` in its state folder). A form in `housewerk tui`; not in
  `housewerk-light`.
- `housewerk summary`: this machine at a glance (what the cleaner could free by group, free space, restarts, reboot),
  as text or with `--json` a versioned document. Also in `housewerk-light`.
- `housewerk fleet`: several servers at a glance. It runs `housewerk summary --json` on each over ssh, with keys or the
  agent only (`--sudo` runs it through `sudo -n`), several at once, and shows a row per server, why a server did
  not answer, and the totals by group; `--json` too. Servers come from the command line or `--hosts=FILE`. It only
  reads. A form in `housewerk tui` with the recent servers filled in, and the window's Fleet panel (Ask, Stop, Copy
  as JSON).

### Changed

- The `housewerk` of the `.deb` and `.rpm` packages and of the CLI tarball is now the static one (musl), so it needs no
  library and the package installs on any distribution of the supported generation; `housewerk-gui` is unchanged. The
  tarball is now named `housewerk-<version>-linux-<arch>.tar.gz`. It reads users and groups from `/etc/passwd` and
  `/etc/group` only (and nscd): on a machine whose users come from LDAP or SSSD, build from source.

### Fixed

- A root run that wrote the first file under `/etc/housewerk` (`sudo housewerk tui`, `sudo housewerk exclusions add`...)
  made the folder readable by root only, after which every other account's `housewerk` stopped with "policy.json must
  be a regular file only root can change". Root now makes `/etc/housewerk`, `/var/lib/housewerk` and `/var/log/housewerk`
  with mode 0755 (whatever sudo's umask), and on a machine where an older Housewerk already made one 0700 the error
  says so and gives the fix: `sudo chmod 755 /etc/housewerk`.

## [0.1.0] - unreleased

The first release: the cleaner with its catalog, the command line, the window and the side tools.

### Added

- Three programs over one engine: `housewerk` (command line, runs over SSH on a server), `housewerk-gui` (a Dear ImGui
  window, built where GLFW and OpenGL exist) and `housewerk-light` (a static musl command line with the core features,
  for Linux 3.10 and newer).
- The cleaner: every local file system found in `/proc/self/mountinfo` is measured with true on-disk sizes (hard links
  once). Items are sorted into seven groups: `safe`, `developer`, `personal`, `system`, `packages`, `hidden` and
  `reference` (shown, never cleaned). Plans list the exact folders, files and commands before anything is deleted;
  `--dry-run`, an optional freedesktop.org trash for your own files, and an optional snapshot (snapper, timeshift,
  btrfs) before system cleans.
- The catalog, built in as data (`data/catalog/*.json`) and providers: user caches, browsers and Electron apps,
  package-manager and developer caches, editors and IDEs, containers (Docker and Podman), system items (package
  caches, orphans, old kernels, journal, logs, crash dumps), packages (snaps, flatpaks, AppImages, the biggest
  installed packages), personal items (trash, Downloads, AI models), stale project build folders and conda installs,
  hidden and reference locations, all users' caches as root (`--all-users`) and snapshots.
- Your own items (`custom-items.json`) and exclusions (paths, wildcards, `item:<id>`), enforced by the engine.
- The command line: `scan`, `plan`, `clean`, `exclusions`, `custom-items`, `history`, `interactive`, `explore`,
  `list-all`, `check-space`, `schedule`, `memory`, `free-memory`, `check-processes`, `update-check`, `version`
  and `help <command>`, with `--json` where it makes sense and exit codes 0 ok, 1 some items failed or were skipped,
  2 bad arguments, 3 aborted, 4 cancelled. A man page and bash, zsh and fish completions are generated from the
  command list, so they match the program.
- The window: the cleaner panel (groups, search, sort, details), the plan and progress window, the space explorer, the
  history, memory, processes, schedule and updates panels, the settings panel (exclusions, custom items and
  settings, each checked before it is saved), and Engine > Run as administrator, which starts
  `pkexec housewerk serve --stdio` (the window never runs as root).
- `housewerk serve --stdio`: the JSON Lines protocol that lets a window drive an engine in another process.
- Space explorer and list-all: what fills a folder, biggest first, and every file with its category and kind.
- Scheduling with a systemd timer limited to the groups a policy allows, and `check-space` with desktop, log or
  program notification and an exit code for monitoring.
- Memory: how memory is used (available, cache, swap, pressure, biggest processes) and giving it back; as root also
  dropping caches and compacting.
- Process check: findings for heavy use, stuck, leftover, zombie and disguised processes, and processes running from
  unusual places. It changes nothing, and a finding is a hint, not proof.
- History of past cleans, with a persistent log that rotates.
- Update check, opt-in and off by default: `housewerk update-check` on request, and a weekly check in the window only
  when switched on, never as root. It only tells that a newer version exists. Distribution packages are built without
  it (`-DHOUSE_UPDATE_CHECK=OFF`).
- Packaging: `.deb` and `.rpm` (CLI and window as two packages, no maintainer scripts, nothing enabled or started),
  a CLI tarball built for glibc 2.31, a script for an AppImage, an AUR `PKGBUILD`, and a release workflow that
  creates a draft release with `SHA256SUMS` and a signature.
- Container tests that clean planted files as root in disposable images, and the baseline builds on Ubuntu 20.04
  and RHEL 8.

### Security

- Nothing is deleted that was not in the confirmed plan; the plan records device and inode of each root and a root
  that changed is skipped.
- The delete walker never follows symbolic links, never crosses file systems and deletes relative to an open
  directory descriptor.
- Protected paths, paths too broad to empty, pseudo file systems and exclusions are refused for every item.
- As root, a user's files are deleted with that user's credentials. A scheduled or non-interactive clean only touches
  the groups its policy allows, and packages are removed only when named one by one.

### Not yet

- Translations are not loaded yet: every text is marked for translation (`data/text/housewerk.pot`) but shown in English.
- Remote cleaning from the window over ssh, a terminal UI and the other ideas of FEATURES.md section 9 are planned
  after this release.
