# The architecture

How Housewerk is put together and why. [FEATURES.md](FEATURES.md) says what it does, [GUIDE.md](GUIDE.md) how to use it.

## 1. Goals

1. **Everything DiskCleaner does, on Linux**: the graded cleaning catalog, plans the user confirms, dry runs,
   exclusions, custom items, the space explorer and list-all, scheduling, the low-space check, history, freeing
   memory, checking processes and the update check. FEATURES.md maps each one.
2. **Servers first**: the whole program works from a terminal over SSH, as root or as a user, with no display and no
   GUI libraries installed. Every result can be printed as JSON for scripts and monitoring.
3. **A window for desktops**: `housewerk-gui` (Dear ImGui) uses the same engine. It can also drive an engine running as
   root (through pkexec) or on another machine (through ssh), so a server can be cleaned from a desktop window.
4. **Safe by construction**: the delete path is small, central, and paranoid about links, mounts, races and
   privileges (section 6).
5. **Built for growth**: new places to clean, new ways of cleaning, new tools and new front ends are added by writing
   a provider, handler, feature or backend and registering it in one place. No switch statement grows (section 4).

Non-goals: being a package manager, a backup tool or an antivirus. Housewerk never modifies files it does not delete,
apart from the ones it owns and the few edits listed in the catalog (such as a VS Code setting).

## 2. Constraints from the base

- **C++17, no exceptions, no RTTI**: Housewerk links `takt::options`, so it compiles with taktwerk's warnings,
  `-fno-exceptions -fno-rtti` and `-Werror`. Errors are `takt::Status`/`takt::Result<T>`. Because RTTI is off,
  any type-dependent behaviour goes through virtual functions or string ids, never `dynamic_cast`.
- **Not real-time**: taktwerk's no-heap and no-blocking rules are for its real-time path. AGENTS.md lists Housewerk's
  deviations (heap allowed, blocking only off the UI thread, one wall-clock wrapper).
- **What Housewerk uses from taktwerk**:

| taktwerk | Used for |
|---|---|
| `core/status`, `core/assert` | Error handling everywhere |
| `cli/command_line` | Registering and dispatching CLI commands (`CommandRegistry`), and the interactive console |
| `json/json_reader`, `json/json_writer` | Catalog data, custom items, settings, history, CLI `--json` output, the server protocol |
| `file/whole_file`, `file/line_reader`, `file/file` | Reading `/proc`, `/sys`, config files; `write_file_atomically` for settings and edits |
| `task/task_executor`, `task/active_object` | Scan lanes; the engine's own thread behind the GUI and the server |
| `concurrency/mpmc_queue`, `spsc_queue` | Events from workers to the GUI thread and the protocol writer |
| `time/clock`, `time/deadline` | Timeouts of child processes and samples, progress throttling |
| `app/unit`, `app/unit_manager` | Start-up and shut-down order of the long-lived parts (log, settings, engine, server) |
| `event/signal` | Settings changed, catalog reloaded, inside one process |
| `protocol/text`, `numeric/*` | Parsing numbers in `/proc` and program output without exceptions |
| `net/http_client` (optional) | The update check, when libcurl is present (`TAKT_BUILD_NET=AUTO`) |

  A part of taktwerk that does not fit (for example `InplaceFunction`'s capacity for a handler) is not worked around
  inside Housewerk: the need is raised as a taktwerk task, as AGENTS.md says.

## 3. Architecture

```
            ┌───────────────┐   ┌────────────────────────────────────────┐
            │  housewerk (CLI) │   │             housewerk-gui                 │
            │  commands,     │   │  ImGui panels ──► Backend interface     │
            │  table / JSON  │   │                   ├ InProcessBackend    │
            └───────┬───────┘   │                   ├ ProcessBackend ─────┼──► pkexec housewerk serve --stdio
                    │           │                   └ (same, over ssh) ───┼──► ssh host housewerk serve --stdio
                    │           └──────────┬─────────────────────────────┘
                    │      housewerk serve ──┤ (src/server: JSON Lines protocol)
                    ▼                      ▼
   ┌──────────────────────────────────────────────────────────────────────┐
   │ features/*   explorer, list-all, memory, processes, schedule, history │
   │ catalog/*    item providers (code) + data/catalog/*.json              │
   ├──────────────────────────────────────────────────────────────────────┤
   │ core         model · registries · engine (scan → plan → clean)        │
   │              guards · exclusions · settings · history · log · trash   │
   ├──────────────────────────────────────────────────────────────────────┤
   │ platform     fs walker · mounts · /proc · users & privileges ·        │
   │              child processes · environment & XDG paths                │
   ├──────────────────────────────────────────────────────────────────────┤
   │ external/taktwerk (taktwerk)                     external/imgui (GUI only)│
   └──────────────────────────────────────────────────────────────────────┘
```

### 3.1 Targets

| Target | Kind | Contains | Links |
|---|---|---|---|
| `house_platform` | static lib | `src/platform` | `takt::base` |
| `house_core` | static lib | `src/core`, `src/catalog`, embedded `data/` | platform, `takt::takt` |
| `house_feature_<name>` | static lib per feature | the logic of `src/features/<name>` | core (the update check also `takt::net`) |
| `house_server` | static lib | `src/server` | core |
| `housewerk` | executable (static, musl, with the `static` preset) | `src/cli`, the `*_cli.cpp` of every feature | core, server, every feature, `bord::bord` |
| `housewerk-light` | executable (static, musl in CI) | `src/cli`, the `*_cli.cpp` of the light features | core, the light features |
| `housewerk-gui` | executable | `src/gui`, the `*_panel.cpp` of each feature | core, `imgui` |
| `imgui` | static lib | ImGui core and the GLFW + OpenGL 3 backends | GLFW, OpenGL; built without `takt::options` |
| `bord` | static lib | bordwerk (`external/bordwerk`), the terminal UI's library; links letterwerk (`external/letterwerk`) | `takt::takt`, threads |
| `house_tests` | executable | `tests/unit` but `platform`, `tests/sandbox` | core |
| `house_platform_tests` | executable | `tests/unit/platform` (taktwerk's framework holds 512 cases a program) | platform |

`housewerk` has no GUI dependency: it runs on a minimal server and in a container. `housewerk-light` is the same CLI
built with only the features whose `feature.cmake` says `LIGHT` (FEATURES.md, section 10) and without the server and
`takt::net`; linked statically against musl, it runs on Linux 3.10 and newer whatever the libc (AGENTS.md,
"Supported systems"). `housewerk-gui` is built only when
GLFW and OpenGL are found (`HOUSE_BUILD_GUI=AUTO|ON|OFF`). Packages ship the two as separate packages, so a server
installs only `housewerk`.

The `static` preset (`HOUSE_STATIC`, owner 2026-12-15) links `housewerk` itself, every feature and `housewerk tui`
included, into one file that needs no shared library: built against musl in Alpine, it runs on any Linux 4.18+
whatever the libc, and is released as `housewerk-static-<version>-linux-<arch>`. The release's `.deb`, `.rpm` and CLI
tarball carry that same file as their `housewerk` (owner 2026-12-17): the build installs it in place of its own through
`HOUSE_PACKAGE_PROGRAM` (cmake/PackageProgram.cmake checks that it is static and says this version). It has no update check
(`HOUSE_UPDATE_CHECK=OFF`: libcurl and a TLS library would come with it). The configure step refuses glibc for
`HOUSE_STATIC` and `HOUSE_LIGHT_STATIC`: a static program linked against glibc still loads NSS modules at run time
(users, groups), which Housewerk needs, so it would not be self-contained. `housewerk-gui` stays dynamic: OpenGL comes from
the system's driver, which a static program cannot load; the AppImage is its self-contained form.

### 3.2 Source layout

```
external/taktwerk, letterwerk, imgui        submodules (never edited here)
external/bordwerk                            submodule: the terminal UI's library
cmake/                                   HouseOptions.cmake, Imgui.cmake, EmbedCatalog.cmake, Features.cmake
data/catalog/*.json                      built-in items, embedded into the binary at build time
data/packaging/                          .desktop file, icon, polkit policy, systemd units, man page, completions (generated into the build tree, not stored here)
src/platform/                            fs_walk, fs_delete, mounts, proc, users, privileges, spawn, environment
src/core/model/                          item, group, measurement, plan, result
src/core/registry/                       action, probe, provider, feature registries
src/core/engine/                         scanner, planner, cleaner, lanes, cancel, progress
src/core/guards/                         protected paths, too-broad, exclusions, identity checks
src/core/store/                          paths (XDG and system), settings, history, log, custom items, policy
src/core/trash/                          freedesktop.org trash
src/catalog/                             providers per area (user_caches.cpp, browsers.cpp, dev_tools.cpp, ...)
src/features/<name>/                     <name>.hpp/.cpp (logic), <name>_cli.cpp, <name>_panel.cpp, feature.cmake
src/server/                              protocol, serve loop, client used by the GUI's ProcessBackend
src/cli/                                 main, output (table, JSON), confirm, interactive mode; all_commands (the one
                                         list of commands), docgen + doc_render + usage_options (man page, completions);
                                         tui_command, tui_host, tui_run (`housewerk tui`, the only files that see bordwerk)
src/gui/                                 main, app shell, backends, widgets, theme
tests/unit, tests/sandbox, tests/containers
```

## 4. Extension points

Everything that will grow is a registry of small interfaces (`core/registry`: `Registries` holds the actions, probes
and providers by id, in the order added). Registration is **explicit**: each front end's `main` fills the registries
by calling the built-in registration functions (handlers in `core`, providers in `catalog`) and the function CMake
generates from the feature list (`register_feature_extensions`). There is no self-registration through static constructors (initialisation order,
and static libraries dropping unreferenced objects).

### 4.1 Items, groups and tags

An `Item` is one row: one thing that can be measured and cleaned. It carries:
- `id` (stable, e.g. `user.cache.thumbnails`, with a suffix for instances such as `@/home/ana` or `@distro`) — the
  key of the user's ticks, exclusions (`item:<id>`) and history, unlike the display name, which may be translated;
- `name`, `description` (what it is, what cleaning does, what comes back);
- `group`: one of a **fixed** set of safety tiers, because the safety and scheduling rules depend on it:
  `safe`, `developer`, `personal`, `system` (needs root), `packages`, `hidden` (needs root to see),
  `reference` (never cleaned);
- `tags`: free-form (`browser`, `container`, `ai`, `wsl`, ...) for filtering and for new groupings without changing
  the enum;
- `scope`: `user` (files of one account, done with that account's credentials) or `system` (needs root);
- `action`: a handler id plus its parameters; `probe`: a handler id plus its parameters;
- `paths` (with `$HOME`, `${XDG_CACHE_HOME}`, `~`, `*`/`?` and `**` limited to a depth) and the options that shape
  deletion: `min_age_days`, `keep_newest`, `guard_process`, `checked_by_default`, `recyclable`, `count_in_total`,
  `needs_restart_check`, `mount` (the file system it is on, filled in by the scan).

C++17 has no designated initialisers, so code providers build items with a small fluent builder; most static items
are data (4.4).

### 4.2 Actions and probes

```cpp
class ActionHandler {           // "delete", "delete-contents", "run", "trash-empty", "package-remove", ...
public:
    virtual ~ActionHandler() = default;                     // owned by the registry (std::unique_ptr)
    [[nodiscard]] virtual std::string_view id() const noexcept = 0;
    [[nodiscard]] virtual takt::Status validate(const Item&) const = 0;                    // at catalog load
    [[nodiscard]] virtual Expected<ItemPlan> plan(const Item&, const EngineContext&) const = 0;
    [[nodiscard]] virtual ItemResult execute(const Item&, const ItemPlan&, const EngineContext&) const;  // default:
};                                                          // nothing to do; roots and commands are the engine's

class ProbeHandler {            // "size", "trash", "command-json", "docker-df", "package-size", ...
public:
    virtual ~ProbeHandler() = default;
    [[nodiscard]] virtual std::string_view id() const noexcept = 0;
    [[nodiscard]] virtual takt::Status validate(const Item&) const = 0;
    [[nodiscard]] virtual Measurement measure(const Item&, const EngineContext&) const = 0;
};
```

The planner and cleaner know only these interfaces. **File deletion is not something a handler does itself**:
`plan()` returns the roots it wants deleted, and the engine passes **every root of every plan** through the guards and
then to the platform walker (section 6); `execute()` is only for steps that are neither a root nor a command (editing
a setting). A handler that runs a program (apt, journalctl, docker) returns a plan with
the exact command line, which the user confirms. So a new handler cannot bypass the safety rules.

Built-in handlers at first: `delete`, `delete-contents`, `run` (a fixed command), `trash-empty` (per mount),
`package-remove` (apt, dnf, pacman, zypper, snap, flatpak), `package-autoremove`, `kernel-remove`, `journal-vacuum`,
`container-prune` (docker, podman, crictl), `snap-revision-remove`, `config-edit` (the VS Code IntelliSense limit),
`desktop-leftovers` (dangling `.desktop` files and links). Probes: `size`, `trash`, `command-json` (conda),
`docker-df`, `journal-usage`, `package-size`, `kernel-list`, `snap-revisions`, `config-missing`.

### 4.3 Item providers

```cpp
class ItemProvider {            // one per area: "user-caches", "browsers", "dev-tools", "containers", ...
public:
    virtual ~ItemProvider() = default;
    [[nodiscard]] virtual std::string_view id() const noexcept = 0;
    virtual void provide(const CatalogContext&, ItemSink&) const = 0;   // the sink stamps provider id and order
};
```

`CatalogContext` holds what is looked up once: the target users and their homes and XDG folders, the mounts, the
package managers and container engines present, whether this is WSL, the settings (project folders, ages). Providers
handle what needs code (version comparisons, reading `extensions.json`, listing kernels). The display order is the
group, then the provider order, then the provider's own order.

### 4.4 Data-driven items

Most items are a name, a description and some paths. They live in `data/catalog/<area>.json`, embedded at build time,
in the same schema as the user's custom items but with every group, action and probe available. Each item must pass
its action's `validate()` when the catalog loads; an invalid built-in item fails a unit test, an invalid custom item
is dropped with a log line. Adding a common cache is a JSON edit.

The schema is in `core/catalog/item_json.hpp`. Items are templates: `instantiate_items()` makes a system-scoped item
once and a user-scoped one once per target user (`<id>@<user>`); reference items default to the system scope. Each
file of `data/catalog/` becomes a `TemplateProvider` named after the file (`cmake/EmbedCatalog.cmake` embeds the
files at build time). Custom item ids start with `custom.`, so they never take the place of a built-in item; their
paths are checked for each owner (wildcard depth, the guards) and the item is shown with "(custom)".

### 4.5 Features

A feature is a tool beyond the cleaner list (explorer, memory, processes, schedule, history, update, metrics, and
later ones).
It lives in `src/features/<name>/` with up to three parts:

```cpp
// <name>.hpp / .cpp: logic, no front-end code, linked into house_core.
// <name>_cli.cpp:    void register_<name>_commands(takt::CommandRegistry&, CliContext&) noexcept;
// <name>_panel.cpp:  std::unique_ptr<Panel> make_<name>_panel(GuiContext&) noexcept;
```

`src/features/<name>/feature.cmake` declares the feature's library, its CLI and panel files, and whether it is in
the light build (`house_feature(NAME explorer LIGHT ...)`). `cmake/Features.cmake` reads the list
`HOUSE_FEATURES` and generates one registration file per front end (`housewerk`, `housewerk-light`, `housewerk-gui`).
Catalog providers carry the same flag: a provider needing full-only platform code is left out of the light build. A feature may also add item providers, actions and probes
(the process check may add nothing; a future "duplicates" feature adds a provider): it is declared `EXTENDS_ENGINE`
and its logic defines `register_<name>_extensions(Registries&)`, which the generated
`register_feature_extensions(Registries&)` calls. A feature that needs root says so
through its server methods, so the GUI can route it to the elevated backend.

### 4.6 Front ends and backends

The GUI never calls the engine directly: it talks to a `Backend`:

```cpp
class Backend {                 // requests are asynchronous; events arrive through poll() on the UI thread
public:
    virtual RequestId send(const Request&) noexcept = 0;   // scan, plan, clean, cancel, feature calls
    virtual void poll(EventSink&) noexcept = 0;            // measured, progress, plan ready, result, log line
    [[nodiscard]] virtual BackendInfo info() const noexcept = 0;  // user, root?, host, version
protected:
    ~Backend() = default;
};
```

- `InProcessBackend`: the engine on an `ActiveObject` thread in the same process.
- `ProcessBackend`: a child process running `housewerk serve --stdio`, started as `pkexec housewerk serve --stdio` for
  root, or `ssh <host> housewerk serve --stdio` for another machine. Same protocol in both cases.

The CLI calls the engine directly. A new front end (an HTTP API, a fleet runner) is another user of the same requests
and events. The terminal UI (8.1) is not: it runs the command line's own commands.

### 4.7 The server protocol

JSON Lines over stdin/stdout, one object per line:
`{"type":"hello","protocol":1,"version":"0.1.0","uid":0,"host":"..."}` first, then requests
`{"id":7,"method":"scan","params":{...}}`, events (a scan sends `{"id":7,"event":"started","items":[...]}` with
what it will measure, then `{"id":7,"event":"measured","index":0,"item":{...}}` per item; a clean sends `cleaned`
per item) and a final
`{"id":7,"result":{...}}` or `{"id":7,"error":{"code":"...","message":"..."}}`. The method set equals the CLI's
commands, and the JSON shapes equal the CLI's `--json` output, so the two are tested together. The server refuses any
request it was not built to handle, and a clean request must carry the plan id the server itself produced (it does not
trust a plan sent from the client).

## 5. The engine

### 5.1 Scan

1. Build the context: users, mounts, tools present. Build the catalog through the providers, add custom items, drop
   excluded items.
2. Measure each item through its probe. Work is split into **lanes**: one per file system (by device), one per
   container engine, one for package managers, one per slow external command (each probe names its item's lane);
   a small pool of threads (4 by default) runs the lanes, each lane by one thread. taktwerk's `TaskExecutor` was not
   used: it is built for real-time work (static storage, a fixed worker count, polling workers).
   Each item reports `measured` as soon as it is done, so the list fills in.
3. Sizes are **space on disk**: `st_blocks * 512`, files with several hard links counted once per scan
   (`st_dev`, `st_ino`). On btrfs and other copy-on-write file systems, shared extents and snapshots can make the
   freed space smaller than the size; the item status says "up to" there.
4. A `cancel` token and a `Deadline` per external command bound the scan. An unreadable part sets `partial`.

### 5.2 Plan

For the ticked items: resolve wildcards, apply the age filter, run the guards, measure what survives, and record
for each root its path, device, inode and type. External commands are written out in full. The user (or `--yes`)
confirms exactly this plan. A plan has an id and an expiry; cleaning with a stale plan is refused.

### 5.3 Clean

Items run one after another (a running program guard is checked again first). Deleting items go through the
walker, which checks each root's identity against the plan. External commands run in their own process group,
with the C locale, a sanitised environment, a timeout and the cancel token; uninterruptible ones (package removal,
kernel removal) are marked so that a window refuses to close and `Ctrl+C` waits for them. Freed space is the change of
`statvfs` free blocks per file system, so it is honest when files were still open.

### 5.4 Dry run, trash and snapshots

- Dry run: plan and report, change nothing; also the default answer of the CLI without a terminal and `--yes`.
- Trash: items marked `recyclable` (the user's own files) can go to the freedesktop.org trash (`$XDG_DATA_HOME/Trash`
  on the home's file system, `$topdir/.Trash-$uid` elsewhere) instead of being deleted. An item marked `trash_first`
  (the file finder's: files the user picked out of their own folders) goes there unless the clean says `--no-trash`.
- Snapshot (the counterpart of DiskCleaner's restore point): before a `system` clean, optionally create a snapshot
  with snapper or timeshift (or `btrfs subvolume snapshot`) when one is configured. It is offered, never assumed.

## 6. Safety model

Housewerk runs as root on servers, where a mistake is costly. The rules in AGENTS.md are implemented like this:

1. **One deleting path**: only `platform/fs_delete` removes files. It opens each root with
   `openat(..., O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)` (or `O_PATH` for a file), compares `fstat` with the plan's
   device and inode, then walks with `fstatat(AT_SYMLINK_NOFOLLOW)` and `unlinkat`, relative to directory descriptors.
   A symbolic link is deleted as a link, never followed. A directory on another device (a mount point) is skipped.
   Depth and the number of open descriptors are bounded.
2. **Guards in core**, applied to every plan of every deleting handler:
   - protected paths: `/`, the top-level system folders (`/bin`, `/boot`, `/dev`, `/etc`, `/home`, `/lib*`, `/opt`,
     `/proc`, `/root`, `/run`, `/sbin`, `/snap`, `/srv`, `/sys`, `/usr`, `/var`, `/var/lib`, `/var/log`...), every
     user's home and its XDG roots, every mount point, and everything above them;
   - too broad to empty: the same plus `~/.cache`, `~/.local/share`, `~/.config` as a whole (a provider may still
     delete named entries inside them);
   - pseudo and foreign file systems: `proc`, `sysfs`, `devtmpfs`, `cgroup*`, `debugfs`, `fuse.*` network mounts,
     `nfs*`, `cifs`, `9p`/`drvfs` (Windows drives in WSL), `squashfs` (snaps);
   - the system policy (`/etc/housewerk/policy.json`, a regular file owned by root and writable by no one else, or
     the engine stops) can add protected paths (at, below and above), limit the groups cleaned at all, and set what
     a non-interactive clean may touch (never packages);
   - the user's exclusions (`exclusions.txt`, as in DiskCleaner, with `item:<id>`; a folder above an excluded path
     is refused as a whole);
   - every check runs on the path as spelled **and on its real path** (its folders resolved), so a folder on the
     way that is a link (`~/.cache -> /etc`) cannot carry a delete into a protected place. The rules are in
     `core/guards/guards.hpp`.
3. **Privileges**: as root, a `user` item is cleaned by a worker running as that user: Housewerk executes itself again
   (`self_executable()`) with `SpawnOptions::run_as`, whose child takes the user's groups, gid and uid before exec,
   proves root cannot be regained and sets `PR_SET_NO_NEW_PRIVS`. The worker receives the plan on stdin and answers
   on stdout. A fresh exec, not a plain fork, because a fork of a multi-threaded program may only make
   async-signal-safe calls, and the walker allocates. Root's own credentials never delete inside a user's home. Without `--user`/`--all-users`, a root process
   started by sudo or pkexec targets `SUDO_UID`/`PKEXEC_UID`'s account; with neither, only `system` items.
4. **Elevation for the window**: `housewerk-gui` runs as the user. `system` items go through
   `pkexec housewerk serve --stdio`, authorised by the polkit action `org.housewerk.serve` shipped with the package.
5. **Non-interactive limits**: `--yes` without a terminal is allowed for `safe` and `developer` (and the `system`
   items the policy lists); packages and kernels are removed only when each is named with `--item`.
6. **Tests**: deleting code is tested in a sandbox folder (including link swaps and mount points via a loop device
   in the container job) and in disposable containers, never against the developer's system.

## 7. Where Housewerk keeps its files

| What | As a user | As root (system-wide) |
|---|---|---|
| Settings (ticks, filters, project folders, window, `finder_items`) | `$XDG_CONFIG_HOME/housewerk/settings.json` | `/etc/housewerk/settings.json` |
| Exclusions, custom items | `$XDG_CONFIG_HOME/housewerk/{exclusions.txt,custom-items.json}` | `/etc/housewerk/...` |
| Policy (protected additions, allowed groups) | — | `/etc/housewerk/policy.json` |
| History, logs | `$XDG_STATE_HOME/housewerk/{history.jsonl,logs/}` | `/var/lib/housewerk/history.jsonl`, `/var/log/housewerk/` |
| Log sizes (`log-growth`'s samples) | `$XDG_STATE_HOME/housewerk/log-sizes.txt` | `/var/lib/housewerk/log-sizes.txt` |
| GUI layout (ImGui ini) | `$XDG_CONFIG_HOME/housewerk/imgui.ini` | — |
| Schedule | systemd user units in `$XDG_CONFIG_HOME/systemd/user/` | `/etc/systemd/system/housewerk-*.{service,timer}` |

All writes are atomic (`write_file_atomically`). History keeps the newest 1000 lines, logs rotate. A folder Housewerk
makes is private (0700), except one root makes in a root-owned folder everyone may read (so `/etc/housewerk`,
`/var/lib/housewerk`, `/var/log/housewerk`, and the TUI's `tui` folders below them, which Housewerk makes before bordwerk
writes there): 0755, set on the opened folder so sudo's umask cannot take it back. Every account must be able to read
`/etc/housewerk/policy.json`; when the folder cannot be entered, a session refuses with the fix in its message, and
never takes the policy as absent.

## 8. Command line

Subcommands, dispatched by taktwerk's `CommandLine`, so options are flags (`--json`) or named values written with an
equals sign (`--group=safe,developer`); `--item=ID` may be repeated. `housewerk` with no argument prints the help; on a terminal,
`housewerk interactive` is a numbered text version of the window (scan, tick by number, plan, confirm), for servers.

```
housewerk scan          [--json] [--group=G,..] [--tag=T,..] [--mount=/] [--user=U | --all-users]
housewerk clean         (--group=G,.. | --item=ID ... | --ticked) [--mount=/] [--dry-run] [--yes] [--trash | --no-trash] [--json]
housewerk plan          ... (as clean, prints the plan only)
housewerk list-all      [PATH] [--json] [--totals-only]
housewerk explore       [PATH] [--depth=N] [--top=N] [--items] [--json]
housewerk check-space   [--threshold-percent=N | --threshold-gb=N] [--mount=/] [--notify=auto|desktop|log|none] [--exec=PROGRAM] [--json]
housewerk check-space   --nagios [--warning=N | --warning-gb=N] [--critical=N | --critical-gb=N] [--mount=/]
housewerk metrics       [--output=FILE] [--group=G,..] [--tag=T,..] [--mount=PATH] [--user=U,.. | --all-users] [--custom-items=FILE]
housewerk memory        [--top=N] [--json]
housewerk free-memory   [--reclaim] [--drop-caches] [--slab] [--compact] [--json]
housewerk check-processes [--seconds=N] [--json]
housewerk send-signal   PID [--signal=term|int|hup|quit|kill|stop|cont|usr1|usr2] [--yes]
housewerk processes     [--watch] [--sort=cpu|memory|io] [--seconds=N] [--count=N] [--top=N] [--json]
housewerk edit          FILE [--read-only]
housewerk check-restart [--json | --nagios]
housewerk network       [--usage] [--ports] [--connections] [--who] [--seconds=N] [--top=N] [--all] [--json]
housewerk network       --watch [--seconds=N] [--count=N] [--top=N] [--json]
housewerk close-connection --local=ADDRESS:PORT --remote=ADDRESS:PORT [--yes]
housewerk log-growth    [--top=N]
housewerk summary       [--json] [scan's options]
housewerk fleet         [SERVER...] [--servers=A,B] [--hosts=FILE] [--sudo] [--parallel=N] [--timeout=SECONDS] [--json]
housewerk find-files    [PATH...] [--large] [--old] [--duplicates] [--large-mb=N] [--old-days=N] [--min-mb=N] [--top=N] [--hidden] [--json]
housewerk schedule      show | set ... | remove
housewerk history       [--json] [--last=N]
housewerk exclusions    edit | add PATH | list
housewerk custom-items  edit | check
housewerk update-check  [--json]
housewerk serve         --stdio
housewerk tui
housewerk version | help [command]
```

Exit codes as DiskCleaner: 0 ok, 1 some items failed or were skipped (or something above a note was found), 2 bad
arguments, 3 aborted, 4 cancelled. JSON outputs carry `"schema": 1`. Shell completions (bash, zsh, fish) and a man
page are generated from the command registry at build time by `housewerk-docgen` (`src/cli/docgen.cpp`, built but not
installed), which records the names, summaries and usage strings that `register_all_commands` registers and writes
`housewerk.1`, `housewerk.bash`, `_housewerk` and `housewerk.fish` into the build tree; the install rules take them from there.
The options of each command are read from its usage string, so a usage string must name every option as `--flag` or
`--opt=VALUE` (`--opt=a|b|c` for a choice; a value `PATH`, `FILE` or starting with `/` completes files).

### 8.1 Terminal UI (`housewerk tui`)

`housewerk tui` is a full-screen front end for terminals and SSH sessions, built on bordwerk (`external/bordwerk`, the owner's
game-like terminal UI library; Housewerk is its first embedded host). bordwerk draws a title, a hub of cards, a form and an
output pane for each command, a dashboard of metrics, a file manager, a log and settings; Housewerk only registers what
it has (`src/cli/tui_host.cpp`):

- **Commands**, each one of the command line's, grouped into cards: Clean (`scan`, `plan`, `clean`), Explore
  (`explore`, `list-all`, `find-files`), System (`memory`, `free-memory`, `check-processes`, `processes` ("Top
  processes", and "Watch processes" with `--watch`), `send-signal`, `check-restart`, `log-growth`, `check-space`, `fleet` ("Servers at a glance"), and "Connect to a server",
  which opens a server's TUI over `ssh -t`: section 9, "Remote engine"; and, when not root, "Run as root (sudo)",
  section 8.2), Network (`network` once per section:
  "Network usage", "Ports in use", "Connections", "Who is connected", and "Watch the network", `network --watch`,
  whose lines stream until Cancel) and Records (`history`).
  Each form field is one option; `cli_tokens()` turns the form into the words of the command line.
- **Metrics**: the used share of each local disk file system (at most 6), memory available, memory pressure (PSI,
  10 s), the CPU in use and the load (each second), the network in and out (every interface but the loopback, KiB/s,
  sampled each second) and the connections
  to other machines, the total of the last scan in this session, and what the history says Housewerk has freed.
- **File actions**: "Empty this folder into the trash" and "Empty this folder for good", on folders; "Edit (Housewerk)"
  on a file, which opens Housewerk's editor in this terminal and comes back to the file manager (section 8.4); Enter on a
  file runs it too (bordwerk's `FileActionSpec::opens`, its D-17).
- **Milestones** (badges), which the user can turn off in bordwerk's settings.

How a command runs (`src/cli/tui_run.cpp`): on one of bordwerk's worker threads, through the same handler as on the command
line, with a command registry and a `CliContext` of its own for every run, so that nothing one run sets reaches
another. That context says no person answers on stdin and stdout is not a terminal, so no command prompts or draws
over bordwerk's screen; errors and results go to bordwerk's output pane, and a scan's progress to bordwerk's progress bar
(`CliContext::scan_progress`). bordwerk's Cancel reaches the engine through the run's own cancel flag (a watcher thread
copies bordwerk's token into it every 50 ms). Only one command runs at a time; a second is refused with a sentence.

Signals (owner, 2026-12-15): SIGTERM, SIGHUP and SIGINT end `housewerk tui` cleanly. bordwerk takes them while it runs
(its D-14): it quits as if the user had (its settings saved, the terminal restored) and passes the first one on to
Housewerk's own cancel handler (`cli/cancel`), which sets the cancel flag; the watcher of a running command copies that
flag into the run's flag too, so the command stops at its next step instead of finishing. The exit code is 4
(cancelled), as for any command stopped by a signal. A second signal ends the process at once. Before, bordwerk re-raised
the signal into Housewerk's handler, which only set the flag: the TUI went on running on a restored terminal.

The log panel (bordwerk's lower half, and its Log scene) shows each command's output, which bordwerk takes from the output
pane, and Housewerk's own lines (`TuiLog`, a `bord::log::LineInbox` that bordwerk drains each frame through
`AppOptions::log_sources`): how the run is set up (`log_tui_setup()`: as root and a read-only file manager, the account
the folder actions clean for, the file systems on the dashboard, a missing history), each command line when it starts,
and how it ended and after how long (finished, needs attention, stopped, refused because another runs, failed), and
which folders a folder action empties. Levels (owner, 2026-12-15): these lines are INFO and above (WARN, ERROR for
what went wrong), because no pane shows them; the commands' output, which its pane shows, is DEBUG in the log (bordwerk's
D-13), and bordwerk's panel shows INFO and above by default. Lines are stamped with `core::wall_now_ms()`; the inbox
holds 256 lines between frames and counts what it drops. These lines are the session's only; Housewerk's log file (`housewerk.log`, one line per
clean, `core/store/log`) is unchanged.

What keeps the safety rules (section 6):
- Every command is the command line's, so the engine decides what is safe exactly as it does there.
- `clean`, `free-memory`, "Send a signal" (`send-signal`) and "Close a connection" (`close-connection`, section 8.3)
  are registered with `confirm =
  true`: bordwerk asks "Run Clean?" first, and only then does the
  TUI add `--yes`. That answer is a person's choice, as `--yes` typed on a terminal is: the context's
  `person_confirmed` makes the plan one for a person (`plan_is_interactive`), not an unattended clean. No other
  command gets `--yes` or `person_confirmed`.
- The group choices of `plan` and `clean` leave `packages` out: packages are removed only when named one by one, which
  stays a command-line action (`--item=ID`). "ticked" is what the user ticked in the window or `interactive`.
- "Empty this folder" writes a custom items file (one `personal` item with the action `delete-contents` per folder,
  in a private folder made with `mkdtemp`, mode 0600) and runs `clean --custom-items=FILE --user=<account>
  --item=custom.tui.folder-<n>@<account> --yes`. So the folder is checked like any custom item: protected paths,
  every home, folders too broad to empty, mount points and the user's exclusions are refused, and the walker never
  follows a link or crosses a file system. Folder names with a character the catalog would read as a pattern
  (`* ? [ ] { } $ ~ \`) are refused before that.
- `check-space` runs with `--notify=none`: the answer is on the screen, not a desktop notification or a hook.

- **As root, a read-only file manager** (owner, 2026-12-13). bordwerk's own file manager copies, moves and deletes (to
  the trash) with bordwerk's code (`bord::fs`), which never follows a link or crosses a file system but knows nothing of
  Housewerk's protected paths. Run by a user that is a file manager like any other, acting with the user's own rights.
  As root, `housewerk tui` starts bordwerk with `AppOptions::files_read_only` (`tui_app_options()`): browsing, preview and
  "Empty this folder" stay, bordwerk's copy, move, rename, new folder and delete are refused. So nothing is deleted as
  root that did not go through the engine. The commands run as root as `sudo housewerk ...` would: system items and the
  invoking account's (SUDO_UID, PKEXEC_UID), whose files are deleted with that account's credentials; "Empty this
  folder" works for that account, and root logged in directly (no invoking account) has no folder action.

bordwerk keeps its own settings and badges under `$XDG_CONFIG_HOME/bordwerk/housewerk/` and `$XDG_STATE_HOME/bordwerk/housewerk/`;
as root under `/etc/housewerk/tui/` and `/var/lib/housewerk/tui/`, next to Housewerk's own files for root, never in a home
that sudo kept.
Without a terminal on stdin and stdout, `housewerk tui` prints the list of commands and exits with 2. The TUI is in `housewerk` only (not `housewerk-light`, and
`-DHOUSE_BUILD_TUI=OFF` leaves it out); the layering check allows bordwerk's headers only in `src/cli/tui_*`.

### 8.2 Root when needed (sudo)

Owner, 2026-12-21: a way to give the sudo password where a command needs root. Housewerk never reads, holds or passes
the password: sudo asks for it on the terminal, as when `sudo housewerk ...` is typed by hand (`src/cli/elevate.*`).

- A command that could not do all it was asked without root calls `CliContext::want_root(reason)`: `plan` and `clean`
  when the plan left items out as `needs-root` (not with `--json` or `--scheduled`), `free-memory` when a root-only
  action was named, `network` when other users' sockets stayed hidden, `check-restart` when other users' processes
  could not be read (not with `--json` or `--nagios`), `log-growth` when logs could not be read. Only when not root.
- `main.cpp`, after the command: `offer_sudo()` asks on stderr "<reason> Run it again as root? sudo asks for your
  password. [y/N]" when `should_offer_sudo()`: the command wanted root, stdin and stdout are a terminal, this process
  is not root, and it was neither cancelled nor declined (exit code 3: the person said no to the clean). On yes it
  runs `sudo -- <self_executable()> <argv[1..]>` with `run_interactive()` (Housewerk ignores SIGINT and SIGQUIT
  meanwhile, so Ctrl+C belongs to sudo and the command) and exits with its status. sudo is looked up in the system
  folders only (`find_program`, `kSafePath`), never the caller's PATH; `--` keeps every word the command's.
- The command run as root is the same words: it makes its own plan, prints it and asks its own questions; a `--yes`
  the person typed stays theirs, as with `sudo housewerk ... --yes`. Its environment is what sudo keeps (SUDO_UID tells
  whose files are the user's, as in section 6).
- The TUI cannot prompt over bordwerk, and bordwerk has no password field (a text field would show the password). So System >
  "Run as root (sudo)" (registered only when not root) records the wish and ends the App, like "Connect to a server";
  `tui_command.cpp` then runs `sudo -- <self> tui` at the terminal, and opens the TUI again when that one is quit (a
  failed sudo leaves its message on the screen until Enter). A command run in the TUI that wanted root ends with
  "<reason> System > Run as root (sudo) opens the terminal UI as root; sudo asks for your password.", in its output
  and in the log panel.
- The window is unchanged: it never runs as root, and elevates through pkexec (section 9).

### 8.3 Closing a connection

Owner, 2026-12-21: close any connection the person chooses. `housewerk close-connection --local=A --remote=B [--yes]`
(`features/network/close_connection.*`, the request in `platform/sock_diag`):

- The connection is named by both ends, as `network --connections` prints them, and looked up in a fresh snapshot.
  Only TCP. An end is an IP address and a port; "*" is refused, so a listening socket cannot be named.
- `close_refusal()` refuses a listening socket (a server's port), a connection that is already closing (time-wait),
  and a connection held by this program or one of its ancestors (`ancestor_pids()`, from /proc): the ssh session or
  the terminal it runs over, which closing would cut off.
- Root only (CAP_NET_ADMIN), checked before the question: without root the command says so and asks for root
  (section 8.2), so on a terminal it offers to run the same words through sudo.
- It asks "Close the connection ... of <program>? The program sees it reset. [y/N]"; without a terminal it needs
  `--yes` and otherwise does nothing (exit code 3). The TUI's "Close a connection" form has `confirm = true`.
- `platform::destroy_socket()` sends SOCK_DESTROY (Linux 4.5, CONFIG_INET_DIAG_DESTROY; what `ss -K` uses) with the
  socket's addresses, interface and cookie: if another socket took the addresses since the lookup, the kernel
  refuses (ESTALE) and nothing is closed. The kernel resets the connection; the program gets an error on its next
  use and may connect again, which the result says, with what keeps it away (stopping the program, a firewall).
- The window never runs as root: its Connections tab offers, per TCP connection, the exact command
  (`sudo housewerk close-connection '--local=...' '--remote=...'`) to copy into a terminal.

### 8.4 Text editor

Owner, 2026-12-21: edit files while browsing, with Housewerk's own editor. Three parts:

- `features/editor/editor.*`, the model: `decode_keys()` turns the terminal's bytes into keys (an unfinished escape
  sequence or UTF-8 character waits for the next read; a lone ESC is Escape once no more bytes came); `Editor`
  handles keys and asks its host for `kSave`, `kSaveOverwrite` or `kQuit`; `render()` gives the screen as terminal
  output. Nothing in it touches a file or the terminal, so it is tested with made-up keys. Text is kept byte for byte
  in lines; the cursor moves by UTF-8 characters; tabs show to the next multiple of 8. `visible_text()` is the only way
  file text reaches the screen: control characters become ^X, C1 characters and broken UTF-8 "?", so a file cannot
  send escape sequences to the terminal. Undo keeps whole-text snapshots per run of typing or deleting, at most 200
  and 32 MiB.
- `platform/text_file.*`: `read_text_file()` (absolute path, `O_NOFOLLOW | O_NONBLOCK`, regular files only, a size
  limit; a missing file whose folder exists is a new file) and `save_text_file()`: refused when the file changed since
  it was read (inode, size, mtime) unless the person said to overwrite; otherwise a new file beside it (`O_EXCL`, a
  random name) gets the text, its mode and, as root, its owner, is synced and renamed over it; a file with hard links,
  or in a folder the account may not write, is written in place. `platform/raw_terminal.*`: raw mode (as cfmakeraw,
  so ^S, ^Q and ^C arrive as keys) and the alternate screen, restored by its destructor; `read_input()` with a time
  limit.
- The hosts: `housewerk edit FILE [--read-only]` (`editor_cli.cpp`; the path made absolute without resolving links,
  since a link is refused) runs `run_editor()`, which the TUI also calls: its file action "Edit (Housewerk)" records the
  file and ends bordwerk, like "Connect to a server", and `tui_command.cpp` runs the editor, then the TUI again. The
  window's Explorer panel opens `gui/text_editor_window` ("Edit..." on a file), an ImGui text box whose reading and
  saving run on a thread of its own, with the same refusals and the same question when the file changed on disk.

What keeps it safe: a file opens read-only when it is binary (a NUL byte), when the account may not write it, or with
`--read-only`. As root it saves (owner's choice) but asks once more before the first save of a file root owns ("This
file belongs to root: a mistake in it can stop the system or a service"). Quitting with unsaved changes asks; SIGTERM
and SIGHUP save the unsaved text to `FILE.save` (never over an existing file) before the editor ends.

## 9. Window

Dear ImGui with the GLFW and OpenGL 3 backends, docking enabled. One main window with dockable panels:

- **Cleaner**: the grouped list (tick boxes, name, file system, size, status), group and tag filters, search, size
  filter, sortable columns, a details pane (what it is, where, what cleaning does, what was found), context menu
  (tick, untick, copy path, exclude, clean only this), totals of the visible rows, Refresh, Clean selected.
- **Plan** (modal): every path and command, bytes per item, skipped paths and why, trash and snapshot options.
- **Progress and summary**: current item and path, bytes, cancel; then results ordered as DiskCleaner's summary.
- **Explorer**, **Memory**, **Processes**, **Restarts** (check-restart, with Copy command), **Fleet** (`fleet`: Ask, Stop, Copy as JSON), **Schedule**, **History**, **Settings** (exclusions and custom items edited
  in place, with validation), **Log**.
- A status bar with free space per file system, and the backend in use ("this computer", "root via pkexec",
  "server1 via ssh"), switched from the Engine menu: This computer, This computer as administrator (pkexec), the
  servers that worked lately, Connect to a server... (`gui/engine_menu`, `gui/remote_hosts`).

### Remote engine (ssh)

`ssh -T -o BatchMode=yes -o ConnectTimeout=20 -o ServerAliveInterval=15 -o ServerAliveCountMax=4
-o ClearAllForwardings=yes -- <destination> [sudo -n] housewerk serve --stdio`, driven by `ProcessBackend` as the
pkexec engine is. The window has no terminal, so ssh never prompts: it signs in with a key or ssh-agent, to a host
already in known_hosts (the person connects once with ssh in a terminal), and `sudo -n` works only where sudo allows
housewerk without a password; a failure says exactly that. The destination is checked before ssh sees it (no leading
dash, only letters, digits and `.-_@:/[]%`) and follows `--`; the remote command is fixed words, so nothing typed
reaches the remote shell. ssh gets only HOME, USER, LOGNAME, PATH, LANG, SSH_AUTH_SOCK, XDG_RUNTIME_DIR and
KRB5CCNAME. The servers whose engine said hello are listed, newest first (at most 8), in the window user's
`servers.txt` in Housewerk's config folder (`ssh <destination>` or `sudo <destination>` per line), read and written on
a thread of its own. Only the cleaner goes through the engine: while a server's engine is in use, every other panel
starts with a line saying it shows this computer, and the Settings panel's "Apply now" does not reconnect (the
server reads its own files). Bringing those panels to the server needs protocol methods for them (later steps).

The terminal UI's "Connect to a server" (System) does not drive an engine: it opens the server's own TUI in the same
terminal. Its job records the destination (checked as above) and calls bordwerk's `App::request_quit()` (D-15 in bordwerk),
so the App ends as if the user had quit; `housewerk tui` (`tui_command.cpp`) then runs `ssh -t -o ConnectTimeout=20
-o ServerAliveInterval=15 -o ServerAliveCountMax=4 -o ClearAllForwardings=yes -- <destination> [sudo] housewerk tui`
with the terminal (`platform::run_interactive`, SIGINT and SIGQUIT ignored by Housewerk meanwhile, so a Ctrl+C is the
remote side's), and opens a new App when ssh ends (after Enter, when ssh failed, so its message can be read). There
is a terminal, so no BatchMode: ssh may ask for a password or to trust a host key, sudo for its password. The list of
recent servers (`core/store/servers.hpp`) is the window's `servers.txt`; as root the TUI neither reads nor writes one.

DPI follows the window's content scale; light and dark themes follow the desktop's `color-scheme` when it can be read.
Strings go through one table (`core/text`) so they can be translated later.

### Texts and translation

Every text a person reads goes through `core/text`: `tr("English text")` marks it and returns its translation (today the
text itself: the table is empty, and loading translations is phase 12), and `fill(pattern, {values})` puts values into
`{0}`, `{1}`... of a whole sentence, so a translator never gets fragments (`fill(tr("Freed {0} from {1} items."),
{size, count})`; a missing placeholder stays visible as `{N}`). The argument of `tr` must be a string literal: the
extractor `cmake/ExtractTexts.cmake` (no Python) collects them into the gettext template `data/text/housewerk.pot`
(`cmake --build <build> --target update-texts` rewrites it; the test `rules.texts` fails when it is out of date).
Plurals are two patterns chosen by the count (`tr("{0} item")` / `tr("{0} items")`), which a later catalog format can
replace. In the window, a label that is also an ImGui identity (windows, popups, tree nodes, headers) is built with
`with_id(tr("Plan"), "plan_popup")` (`label###id`), and a panel's `title()` stays the English key of its saved layout
while `label()` is the translated tab name.

What is deliberately not marked: machine-readable output (JSON keys and values, enum names such as severities, outcomes,
skip reasons, groups and kinds, item ids, the stored schedule words), log lines for developers, the JSON Lines protocol
of `src/server`, files written for programs (systemd units, crontab lines, desktop files, the snapshot description),
command and option names, the answers `y`/`yes` of a prompt, the man page and completions generated by
`housewerk-docgen`, the texts of taktwerk (its own `help`), and the names and descriptions of catalog items, which are
translated by item id later (a catalog of `item id -> name, description`, not a `tr` call in a provider).

## 10. Linux specifics that shape the catalog

- **Users**: a desktop has one user; a server has many. `--all-users` (root) builds the user-scoped items once per
  account with a real home and shell, each cleaned with that account's credentials.
- **Distributions**: package managers are detected, not assumed (apt/dpkg, dnf/rpm, pacman, zypper, apk, plus snap and
  flatpak). Commands run with `LC_ALL=C` so their output parses the same everywhere.
- **Containers**: Docker and Podman (rootful and rootless), and `crictl` on Kubernetes nodes. Volumes are never pruned.
- **WSL**: detected from the kernel and `/proc/sys/fs/binfmt_misc/WSLInterop`; Windows drives (`drvfs`, `9p`) are
  never walked, and the descriptions say that Windows gets the space back only after DiskCleaner compacts the
  virtual disk.
- **systemd** is used where present (journal, timers, coredumps, user cgroups) and has a fallback where it is not
  (cron, logrotate's files, `/var/crash`).

## 11. Testing

- **Unit** (pure functions and fixtures): guards, glob expansion, exclusions, JSON shapes, command parsing, `/proc`
  parsing against captured files, every built-in catalog item's validation, process-check rules on made-up samples,
  memory option logic. The platform layer takes a `SystemRoots` (where `/proc`, `/sys`, `/etc/passwd` and mountinfo
  are), so tests feed it fixture trees.
- **Sandbox**: real deletes in a temporary folder: age filter, hard links, link swaps between plan and clean, a
  nested mount (where permitted), trash, custom items.
- **Containers** (CI): images of Ubuntu 20.04 and 24.04, Debian, Fedora, Arch and openSUSE, seeded with caches,
  packages, journals and docker-in-docker; `housewerk scan --json`, `plan`, and real `clean` as root, checked
  against expected results. Runs in CI only.
- **GUI**: ImGui's test engine is not used at first; panels are thin over tested view models, and a headless smoke
  test renders a few frames with an offscreen context when one is available.

Presets mirror taktwerk's (`gcc-debug`, `gcc-release`, `clang-release`, `asan`, `tsan`, `tidy`) plus `headless`
(no GUI, as packaged for servers).

## 12. Distribution

- `.deb` and `.rpm` through CPack, split into `housewerk` and `housewerk-gui`; an AUR `PKGBUILD`; an AppImage of the window;
  the static `housewerk` (musl) alone and as the CLI tarball; `housewerk-light` as a single static binary per architecture
  (x86_64, aarch64). The packages' `housewerk` is the static one (section 3.1), so the `housewerk` package depends on no
  library; `housewerk-gui` is built on Ubuntu 20.04 and depends on that generation's libraries.
- The polkit policy, the `.desktop` file, systemd units, the man page and completions are in `data/packaging/`.
- The update check is opt-in, as in DiskCleaner, and compiled out in distribution packages
  (`HOUSE_UPDATE_CHECK=OFF`), where the package manager updates. It is the feature `update`
  (`src/features/update`): one GET of GitHub's `releases/latest` through `takt::net` (TLS, 10 s, 512 KiB answer
  limit, User-Agent `housewerk/<version>`, no cookies), `tag_name` and `html_url` read, versions compared; it never
  downloads or installs. The setting `update_check` (default off) and `last_update_check` are in `settings.json`; the
  weekly check lives only in the window (the Updates panel, on a worker thread, at most once a week, never as root).
  The command line never checks by itself: `housewerk update-check` is the user's own request, so it runs even with
  the setting off. Exit code 0 up to date, 1 newer version (or no answer: the message and `--json` `error` say
  which), 2 bad option. Without the code (option OFF, or no libcurl) the feature is built from `update_offline.cpp`:
  no network code, no panel, and `update-check` prints that the package manager updates Housewerk (exit 0; JSON
  `error` holds the sentence).

## 13. Decisions taken with the owner (2026-12-07)

1. License: MIT.
2. Supported systems: the Ubuntu 20.04 / RHEL 8 generation for every feature and for the tool versions
   (AGENTS.md, "Supported systems"), plus `housewerk-light`, a static CLI with the core features for older systems.
3. GLFW from the system packages (3.3 on Ubuntu 20.04 and RHEL 8 EPEL).
