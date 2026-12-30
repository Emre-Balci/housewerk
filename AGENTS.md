# Housewerk — notes for coding agents

These notes are for every agent working on this repository.
`CLAUDE.md` only imports this file, so put shared instructions here, not there.

Housewerk finds what fills the local file systems of a Linux machine and cleans what the user ticks: caches, leftovers,
logs, packages, container images, stale build output. It also explores disk space, frees memory, checks processes,
schedules cleans and keeps a history. It has front ends over one engine: the command line `housewerk`, which needs only a terminal (servers
over SSH), the window `housewerk-gui` (Dear ImGui), and `housewerk-light`, a static command line with the core features for
old Linux systems. It is built on taktwerk, a C++17 foundation library.

## Supported systems
- `housewerk` and `housewerk-gui`: the Ubuntu 20.04 / RHEL 8 generation and newer — glibc 2.28, Linux 4.18, GCC 9 (or
  RHEL 8's gcc-toolset), CMake 3.21 to build (newer than those distributions ship: install it from pip or Kitware).
  Code may use any kernel interface of Linux 4.18 (cgroup v2 where mounted, `statx`, `sock_diag`), with a fallback
  where the interface may be switched off (cgroup v1 systems).
- `housewerk-light`: any Linux 3.10 or newer (RHEL/CentOS 7, Ubuntu 14.04, Debian 8) with any libc: one static binary
  linked against musl, built in an Alpine container. It has only the features marked "light" in docs/FEATURES.md.
  Code compiled into it uses only system calls of Linux 3.10, and must treat `ENOSYS`/`EINVAL` from anything newer as
  "not available". `platform` code shared by both builds follows that rule; full-only code lives in files the light
  build does not compile.
- The static `housewerk` (the `static` preset, released as `housewerk-static-*`): the same code and kernel baseline as
  `housewerk` (Linux 4.18), linked statically against musl in Alpine, without the window and the update check. So code
  compiled into `housewerk` must also build and work with musl: no glibc-only function without a fallback.

Read before working: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) (how it is put together),
[docs/FEATURES.md](docs/FEATURES.md) (what must exist) and [CONTRIBUTING.md](CONTRIBUTING.md) (catalog items, features).

## Layout
- `external/taktwerk`: taktwerk (submodule). `external/imgui`: Dear ImGui (submodule, a `-docking` release tag).
  `external/bordwerk`: the terminal UI library (submodule), used only by `housewerk tui` (`src/cli/tui_*`, the only files
  that may include `bord/` headers). `external/letterwerk`: its banners (submodule; needs its own `external/stb`).
  All three share one taktwerk, and a parent project that added one of them already shares it (`TARGET` checks in
  `CMakeLists.txt`), so the submodules inside them stay empty.
  **Never edit files under `external/`.** A change taktwerk needs is made in taktwerk's own repository, with taktwerk's
  rules and workflow; Housewerk then moves the submodule to that commit in a commit of its own. ImGui moves only to a
  release tag. bordwerk and letterwerk follow the same rule as taktwerk.
- `hemmwerk`: the merge gate (submodule), never edited here. `gate/` has its settings for this project, `fuzz/` the fuzz
  targets: a new parser in the core or the platform layer gets one, and an entry in `gate/gate.toml`. `HOUSE_HEMMWERK`,
  off by default, builds with the frozen flags of the gate; only the gate turns it on.
- `src/platform/`: Linux facts and system calls (file trees, mounts, /proc, users, child processes). Knows nothing
  of items or front ends.
- `src/core/`: the model (items, groups, plans), the registries that make it extensible, the engine (scan, plan,
  clean), the delete guards, exclusions, settings, history, log, trash, custom items.
- `src/catalog/`: item providers, one file per area, plus built-in items as data in `data/catalog/*.json`.
- `src/features/<name>/`: one folder per feature beyond the cleaner (explorer, memory, processes, schedule...): its
  logic, its CLI command and its GUI panel, each in its own file.
- `src/server/`: the JSON Lines protocol (`housewerk serve --stdio`) that lets a window drive an engine in another
  process (as root through pkexec, or on another machine through ssh).
- `src/cli/`, `src/gui/`: the front ends (`housewerk` and `housewerk-light` are the same `src/cli` built with different
  feature lists). `tests/`: unit, sandbox and container tests.

Layering, checked by a test: `platform` includes nothing of Housewerk; `core` only `platform`; `catalog` and
`features/*/<name>.*` only `core` and `platform`; only `cli/`, `gui/` and the `*_cli.cpp`/`*_panel.cpp` files of a
feature include front-end code; only `gui/` and `*_panel.cpp` include ImGui. Nothing but the GUI target links GLFW,
OpenGL or ImGui: the `housewerk` binary must run on a server without a display or GUI libraries.

## Rules inherited from taktwerk
Housewerk follows taktwerk's AGENTS.md (`external/taktwerk/AGENTS.md`) for code style, with the deviations listed in the next
section. In short:
- C++17. No exceptions and no RTTI (`takt::options` compiles with `-fno-exceptions -fno-rtti`): no `throw`, `try`,
  `dynamic_cast` or `typeid`; never call a throwing std member (`vector::at`, `optional::value`, `stoi`, the
  `std::filesystem` overloads without `std::error_code`). Errors are `takt::Status`/`takt::Result<T>`; contract
  violations `TAKT_ASSERT`. Functions are `noexcept`.
- Every loop has an explicit bound, including retries, directory walks (a depth limit and the cancel token) and
  reading a child's output (a size limit and a `Deadline`).
- Durations and timeouts come from `takt::MonotonicClock`. See the deviations for file ages.
- MISRA C++:2023 style: fixed-width types, brace-init, explicit casts, `final` classes, `[[nodiscard]]`, braces on
  every branch. 4-space indent, 120 columns, `lower_case` functions, `CamelCase` types, `kConstant`, `member_`.
  `.clang-format` and `.clang-tidy` are taktwerk's.
- Warning-free with `-Werror` under every preset, and clean under `tidy`.
- taktwerk's "Rules learned" section applies as written (final classes, no Qt macro names, `X() noexcept = default;`).

## Deviations from taktwerk, because Housewerk is an application and not real-time
Each of these is the rule for all of Housewerk; anything else from taktwerk holds.
- **The heap is allowed** (`std::string`, `std::vector`, `std::map`, `std::unique_ptr`, `std::function`): paths and
  item lists have no useful fixed bound. Allocation failure aborts, which is acceptable for a tool. taktwerk's
  fixed-capacity types are still preferred where a bound is natural.
- **Blocking is allowed** off the UI thread. The GUI thread never blocks: it never touches a file, runs a program or
  waits on a lock held by a worker; it polls queues each frame.
- **Wall-clock time** is needed for file ages and history timestamps. It is read only through `core/clock`
  (`wall_now()`), never `std::chrono::system_clock` or `time()` elsewhere, so tests can fix it.
- **No `std::filesystem` for walking or deleting**: the platform layer's `openat`/`fstatat`/`unlinkat` walker is the
  only code that deletes, because it can refuse symbolic links and mount crossings without races.
- Third-party code (ImGui and its backends) is built without `takt::options` and included as a system header.

## Rules learned building Housewerk
- `TAKT_ASSERT(expr)` compiles to `sizeof(expr)` in some builds: never put a call that must run inside it.
- taktwerk's `CHECK`/`REQUIRE` are one-argument macros: a braced initialiser with a comma inside them must be wrapped
  in parentheses (`CHECK(v == (std::vector<int>{1, 2}))`).
- `readdir()` is flagged by tidy's `concurrency-mt-unsafe`; it is safe on a stream no other thread uses (glibc and
  musl), which is how Housewerk uses it: say so in a `NOLINT` on that line.
- Reading a file that a user controls (as root): check it is a regular file first, because opening a FIFO blocks.
- Release builds (`-O2`) enable `_FORTIFY_SOURCE`, which makes ignoring `write()`'s result an error that debug builds
  do not show: keep the result in a variable. Always build `gcc-release` too.
- No recursion (tidy's `misc-no-recursion`, MISRA): tree walks keep an explicit stack, which also makes their depth
  and open descriptors visibly bounded.
- `.clang-tidy` is taktwerk's file plus one Housewerk line at its end (ImGui may receive `tr(...).data()`, which is
  NUL-terminated): when copying taktwerk's file again, keep that line. Tidy must pass with clang-tidy 18 and 21.
- A GUI panel's `register_<name>_panels` is declared in its own `<name>_panel.hpp`, as the CLI's are in `*_cli.hpp`
  (the generated registration calls it; clang-tidy 21 asks for internal linkage otherwise).

## Safety rules (never weaken them)
Housewerk deletes files, often as root. These rules are enforced in `core` and `platform`, not in the front ends, and a
change that loosens one needs the owner's explicit approval:
- Nothing is deleted that was not in the plan the user confirmed (or the scheduled policy allowed). The plan records
  device and inode of each root it will delete; a root whose identity changed since planning is skipped.
- The walker never follows a symbolic link, never crosses into another file system, and deletes relative to an open
  directory descriptor (`unlinkat`), so a path swapped for a link while it runs cannot redirect it.
- Protected paths (`/`, `/usr`, `/etc`, `/home`, every home, `/var/lib`, mount points, ...), paths too broad to empty,
  pseudo file systems, and the user's exclusions are refused by the engine for every item, built-in or custom.
- As root, files of a user are deleted with that user's credentials (a worker that dropped its privileges), never
  root's. The window never runs as root; elevation goes through `pkexec housewerk serve --stdio`.
- A scheduled or non-interactive clean only touches groups the policy allows; programs and packages are removed only
  when named one by one.
- Tests that delete work only in their own temporary folders or in disposable containers, never on the real system.
- Texts are honest: what comes back (caches refill, memory is used again), what needs a restart, what is an estimate.

## Build & test
```bash
git submodule update --init && git -C external/letterwerk submodule update --init external/stb
cmake --preset gcc-debug && cmake --build --preset gcc-debug && ctest --preset gcc-debug
```
Before finishing a change, run `gcc-release`, `clang-release`, `asan`, `tsan`, `tidy` (with clang-tidy 18 and 21),
`headless` (no GUI, as on a server) and `light` (the `housewerk-light` feature set, built against glibc here; the static
musl build runs in CI) too. All must build warning-free and pass. Tests that need root or several distributions run in
the container job (`tests/containers/`), never as root on the development machine.

- From Windows, the presets run in WSL from a copy of the tree (building on `/mnt/c` is slow):
  `MSYS_NO_PATHCONV=1 wsl bash scripts/build-wsl.sh gcc-debug asan` (copies to `~/housewerk-work/<directory name>`). It
  builds with two jobs unless `CMAKE_BUILD_PARALLEL_LEVEL` says otherwise: GCC can crash when memory runs out.
- The merge gate must pass too: `python3 hemmwerk/checks/run.py` on Ubuntu 26.04 (docs/GUIDE.md, "The merge gate"). To
  update hemmwerk, change the submodule and the commit in the three workflows that call it together.
- Changes go through a pull request that the owner merges. Never push to `main`.
