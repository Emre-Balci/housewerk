# housewerk

```text
██╗  ██╗ ██████╗ ██╗   ██╗███████╗███████╗██╗    ██╗███████╗██████╗ ██╗  ██╗
██║  ██║██╔═══██╗██║   ██║██╔════╝██╔════╝██║    ██║██╔════╝██╔══██╗██║ ██╔╝
███████║██║   ██║██║   ██║███████╗█████╗  ██║ █╗ ██║█████╗  ██████╔╝█████╔╝
██╔══██║██║   ██║██║   ██║╚════██║██╔══╝  ██║███╗██║██╔══╝  ██╔══██╗██╔═██╗
██║  ██║╚██████╔╝╚██████╔╝███████║███████╗╚███╔███╔╝███████╗██║  ██║██║  ██╗
╚═╝  ╚═╝ ╚═════╝  ╚═════╝ ╚══════╝╚══════╝ ╚══╝╚══╝ ╚══════╝╚═╝  ╚═╝╚═╝  ╚═╝

      scan ─────── plan ─────── confirm ─────── sweep ─────── relax
```

**The housework for your Linux machine.** Housewerk finds what fills the disks, shows you exactly what would go, and
sweeps out only what you tick. It works in a terminal, over SSH and in a window.

*(House + Werk: "Werk" is German for "works". Say it out loud and you know what it does.)*

<p align="center">
  <img src="docs/broom.svg" width="560" alt="A broom sweeps old blocks off a disk usage bar and leaves free space behind">
</p>

## In the cupboard

| Program | What |
|---|---|
| `housewerk` | The command line, and with `housewerk tui` a full-screen terminal UI. JSON for scripts |
| `housewerk-gui` | A window over the same engine: this machine, as administrator, or a server over SSH; Dear ImGui |
| `housewerk-light` | One static file with the core features, for old systems from Linux 3.10 on |

| Chore | Commands |
|---|---|
| Clean caches, leftovers, logs, old kernels, images | `scan`, `plan`, `clean`, `schedule`, `history` |
| See what fills a folder | `explore`, `list-all`, `find-files`, `log-growth` |
| Look after the machine | `processes`, `memory`, `network`, `check-restart`, `summary` |
| Watch many machines | `fleet`, `metrics` (Prometheus), `check-space --nagios` |

## Sweep

```bash
housewerk scan                          # what could go, by group; changes nothing
housewerk plan --group=safe             # exactly which folders and files
housewerk clean --group=safe --dry-run  # a rehearsal
housewerk clean --group=safe            # shows the plan, asks, then cleans
housewerk tui                           # all of it, full screen
```

## House rules

```text
    Nothing goes that was not in the plan you confirmed.
    No link is followed, no other file system entered.
    /, /usr, /etc, every home and your exclusions stay.
    Root cleans a user's files as that user, never as root.
```

The engine enforces these, not the front ends. They do not replace a backup: start with `--dry-run`.

## Move in

Linux only. You need GCC 9+ or Clang, CMake 3.21+ and Ninja; the window also needs `libglfw3-dev` and `libgl-dev`.

```bash
git clone https://github.com/Emre-Balci/housewerk.git
cd housewerk
git submodule update --init
git -C external/letterwerk submodule update --init external/stb
cmake --preset gcc-release && cmake --build --preset gcc-release && ctest --preset gcc-release
./build/gcc-release/housewerk scan
```

There is no release to download yet.

## Read on

- **[The full guide](docs/GUIDE.md)**: every command, installing, monitoring, servers, coming from Cleanux
- **[The architecture](docs/ARCHITECTURE.md)**: the engine, the guards, and how to add something to clean
- **[Every feature](docs/FEATURES.md)** and **[how to contribute](CONTRIBUTING.md)**
- **The siblings**: **[taktwerk](https://github.com/Emre-Balci/taktwerk)** is the foundation,
  **[bordwerk](https://github.com/Emre-Balci/bordwerk)** draws the terminal UI,
  **[letterwerk](https://github.com/Emre-Balci/letterwerk)** sets its banners, and
  **[hemmwerk](https://github.com/Emre-Balci/hemmwerk)** decides what gets merged

```text
          ||
          ||        Found under the sofa: 14 GB of node_modules,
          ||        three old kernels, and a thumbnail
         /||\       of a cat from 2019.
        /||||\
       //||||\\     The cat stays. It is in ~/Pictures.
```

[MIT](LICENSE). Please wipe your feet.
