# Contributing to Housewerk

Thanks for helping. This is a tool that deletes files, often as root, so the bar for a change is "can it ever delete
something the user wanted to keep?". When in doubt, leave the item out or leave it unticked.

## Requirements

- Linux with glibc 2.28 or newer (Ubuntu 20.04 or RHEL 8 and newer).
- CMake 3.21 or newer (older distributions ship an older one: install it from pip or Kitware) and Ninja.
- GCC 9 or newer, or Clang. Both are used by the presets.
- `libglfw3-dev` and `libgl-dev` to build the window. The `headless`, `light`, `light-static` and `static` presets do
  not need them.

## Getting the source

The libraries are submodules, and of those inside them only the stb of letterwerk is needed:

```
git clone https://github.com/Emre-Balci/housewerk.git && cd housewerk
git submodule update --init
git -C external/letterwerk submodule update --init external/stb
```

Never edit files under `external/`. A change that taktwerk needs is made in taktwerk's own repository, with its rules; Housewerk
then moves the submodule to that commit in a commit of its own. ImGui moves only to a release tag.

## Build and test

```
cmake --preset gcc-debug && cmake --build --preset gcc-debug && ctest --preset gcc-debug
```

Before a pull request, these presets must also build with zero warnings (`-Werror`) and pass their tests:

| Preset | What it checks |
|---|---|
| `gcc-debug`, `gcc-release` | The main compiler. Release enables `_FORTIFY_SOURCE`, which shows errors debug builds do not |
| `clang-release` | A second compiler |
| `asan`, `tsan` | Address/undefined-behaviour and thread sanitizers |
| `tidy` | clang-tidy over the sources (taktwerk's `.clang-tidy`) |
| `headless` | No window, no GLFW or OpenGL, as on a server |
| `light` | The `housewerk-light` feature set, built against this system's glibc |

Run each as `cmake --preset <name> && cmake --build --preset <name> && ctest --preset <name>`. The static musl builds
`light-static` (`housewerk-light`) and `static` (`housewerk` and `housewerk-light`, without the window and the update
check) need a musl toolchain, which the configure step checks: build them in an Alpine container. They and the
tests that need root or several distributions run in containers (`tests/containers/`, and the CI container job); they
need Docker (on a machine where Docker needs the `docker` group, `sg docker -c "..."` runs a command with it).

- Tests that delete work only in their own temporary folders or in disposable containers. Never test a delete on your
  own system. Tests that need root or several distributions run in the container job (`tests/containers/`), never as
  root on your machine.
- Use a dry run to check what an item would delete, not a real clean.

## Code style

The code style is taktwerk's, with a few deviations because Housewerk is an application. [AGENTS.md](AGENTS.md) lists both,
so they are not repeated here. In short:

- C++17, no exceptions and no RTTI. Errors are `takt::Status`, `takt::Result<T>` for plain values, and
  Housewerk's `Expected<T>` for results that own heap data (strings, vectors).
- 4 spaces, 120 columns, `lower_case` functions, `CamelCase` types, `kConstant`, `member_`. `.clang-format` and
  `.clang-tidy` are taktwerk's: run them.
- Match the surrounding code. Comments say why, not what.

## Layering

Checked by a test: `platform` includes nothing of Housewerk; `core` only `platform`; `catalog` and
`features/*/<name>.*` only `core` and `platform`; only `cli/`, `gui/` and the `*_cli.cpp`/`*_panel.cpp` files of a
feature include front-end code; only `gui/` and `*_panel.cpp` include ImGui. Nothing but the window links GLFW, OpenGL
or ImGui, so `housewerk` runs on a server without a display. The GUI thread never blocks: no file, program or lock held
by a worker. Details in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Safety rules

Never weaken a delete guard: the walker that refuses symbolic links and other file systems, the protected and too-broad
paths, the user's exclusions, the plan identity check, the rule that a user's files are deleted with that user's
credentials. A change that touches them needs the owner's approval and a test that shows what is still refused. The full
list is in the "Safety rules" section of [AGENTS.md](AGENTS.md).

## Adding a catalog item

Built-in items are data in `data/catalog/*.json`, which is embedded in the binary; items that need logic (a probe, a
version rule, a package manager) are providers in `src/catalog/`. Copy a neighbouring item in the file of the right
area and keep its fields. These rules decide the
group, the default tick, the paths and the wording of the description:

- Never a user-content folder: documents, a project's source, a database, a profile, a password store, mail. List the
  narrowest path that works.
- Ticked by default only for pure leftovers or a cache that is rebuilt without the user noticing. Anything that costs a
  long rebuild or a download, anything that holds the user's data, and anything that needs root is never ticked.
- Say what the data is, what happens afterwards and what is not touched. No marketing words.
- Set the guard (a running program, a minimum age) for locations that other programs write to while they run.
- Show that it works with a dry run (`housewerk scan`, then `housewerk clean --item=<id> --dry-run`), and paste its output
  in the pull request.

## Adding a feature

A feature is a tool beyond the cleaner list. Create `src/features/<name>/` with its logic, and optionally
`<name>_cli.cpp` and `<name>_panel.cpp`, each in its own file. Add `src/features/<name>/feature.cmake` and list the feature in
`src/features/features.cmake`. Say in `feature.cmake` whether it is part of the light build. See section 4.5 of
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the file layout and the layering rules: only `*_cli.cpp` may include front-end code,
and only `*_panel.cpp` may include ImGui.

## Commits and pull requests

One change per pull request; the message says what changed and why. CI and the merge gate (docs/GUIDE.md, "The merge
gate") must pass, and the owner merges. Coding agents follow [AGENTS.md](AGENTS.md) and add their `Co-Authored-By:` line.

## Making a release

Only the owner releases. Before either path: update `VERSION`, move the `[Unreleased]` entries of `CHANGELOG.md` under
a `## [X.Y.Z] - date` heading (the workflow takes the text from the line starting `## [X.Y.Z]` up to the next `## [` line
as the release notes), commit, and make sure every preset passes.

- **With GitHub Actions** (`.github/workflows/release.yml`): push the tag `vX.Y.Z` (or run the workflow by hand with
  the tag as input). The workflow fails unless the tag equals `v` + `VERSION`. It builds the static `housewerk` and
  `housewerk-light`, then the `.deb`/`.rpm` and the CLI tarball, which carry that static `housewerk`, and the AppImage if it
  can (that job may fail without stopping the release),
  writes `SHA256SUMS`, signs it (a GPG signature when the secret `RELEASE_GPG_KEY` is set, otherwise cosign keyless;
  a warning says so if neither worked) and creates a **draft** release. Read the draft, then publish it yourself.
- **Without Actions**: `sg docker -c "scripts/release-local.sh --tag vX.Y.Z --sign"` makes the same files in
  `build/release/dist/` (the container steps need docker; `--no-docker --housewerk FILE` skips them and packages a
  static `housewerk` of the same commit, for example CI's `housewerk-static-x86_64` artifact). It refuses a dirty tree or a tag
  that differs from `VERSION`, and never pushes, tags or uploads: create the tag and the release (`gh release create
  --draft ...`) yourself.

Check by hand before publishing: `sha256sum -c SHA256SUMS`, `gpg --verify SHA256SUMS.asc SHA256SUMS`, and install the
packages in a disposable container or VM, never on a development machine.

## Review checklist

- [ ] Builds with zero warnings and the tests pass on all the presets listed above.
- [ ] No delete guard weakened; if one changed, a test shows what it still refuses.
- [ ] New item: right group, default tick follows the rules, description follows the wording rules, dry run pasted.
- [ ] New feature: `feature.cmake` and `features.cmake` updated, layering respected, light flag decided.
- [ ] Nothing under `external/` edited.
- [ ] `CHANGELOG.md` has a line under `[Unreleased]` (or the release section being prepared); `docs/GUIDE.md` is updated
  when users see the change.
