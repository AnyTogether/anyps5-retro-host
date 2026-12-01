<!-- SPDX-License-Identifier: MIT -->
<!-- SPDX-FileCopyrightText: 2026 AnyPS5 Desktop contributors -->

# anyps5-retro-host

The separate program that runs emulator cores for the AnyPS5 launchers, and
the contract between them. Version 1 runs single-player PS1 games with
SwanStation, and starts PS2 games on LRPS2 with the player's own BIOS; no PS2
program has been booted in CI, since no PS2 BIOS may be used there. A player
can save and load states of both (protocol.md "saveState and loadState"),
and the host reports how fast a game really runs and which GPU draws it
(protocol.md "status", `performance` and `gpu`), so a launcher can choose
settings the PC keeps up with. Each release has a host package with
SwanStation and a separate LRPS2 package, both under one signature, and no
BIOS.

- [docs/protocol.md](docs/protocol.md): the protocol, the contract both sides
  are written from.
- [docs/host.md](docs/host.md): how this host is put together.
- [docs/netplay.md](docs/netplay.md): the design for PS1 online play, built
  one capability at a time. The core build identity two players' launchers
  would compare (protocol.md "status", `core`), the game's frame rate
  (`timing`) and lockstep (protocol.md "Lockstep") are built.
- [docs/ps2.md](docs/ps2.md): PS2 games: why LRPS2, how it is built, the
  player's BIOS, drawing, the protocol's `ps2` capability, and what is left.
- [docs/ps3.md](docs/ps3.md): PS3 games, **experimental**: why parallel-ps3,
  the commit and patches it is built from, the player's firmware, drawing, the
  protocol's `ps3` capability, macOS 14, and what is left.
- [fixtures/v1](fixtures/v1): every message, and whole conversations
  (valid and invalid), for the host's and the launcher's conformance tests.
- [tools/check_fixtures.py](tools/check_fixtures.py): checks the fixtures
  against the document. Run `python3 tools/check_fixtures.py`.
- [tools/package_release.py](tools/package_release.py): packs and checks a
  release; [docs/host.md](docs/host.md) "Releases" says how releases are built
  and where the maintainers sign them.
- [tests/conformance.py](tests/conformance.py): the fake launcher. It plays
  every fixture session that tests the host against a built host.
- [tests/fake_host.py](tests/fake_host.py): the fake host. A launcher's test
  starts it as the host, and it plays one fixture session that tests the
  launcher. See [docs/host.md](docs/host.md#testing-a-launcher-with-the-fake-host).

## Building and testing

```bash
git submodule update --init
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
python3 tests/conformance.py --host build/anyps5-retro-host --core build/fake_core.so
python3 tests/host_test.py --host build/anyps5-retro-host --core build/fake_core.so
python3 tests/lockstep_test.py --host build/anyps5-retro-host --core build/fake_core.so
```

The real-core tests need SwanStation built with the host's patches:
`bash cores/apply-swanstation-patches.sh <swanstation checkout>` before
building it ([docs/host.md](docs/host.md) "SwanStation patches"). The PS2
test needs LRPS2 built the same way, with
`bash cores/apply-core-patches.sh lrps2 <lrps2 checkout>`
([docs/host.md](docs/host.md) "LRPS2 patches").

On Windows the programs are `build/Release/anyps5-retro-host.exe` and
`build/Release/fake_core.dll`; on macOS the core is `build/fake_core.so`.
`fake_core` is a small libretro core made for these tests; the sessions run
against it rather than SwanStation, which needs a BIOS and a game.

## Licences

| Part | Licence |
| --- | --- |
| `docs/`, `fixtures/`, `tools/`, CI files | MIT ([LICENSES/MIT.txt](LICENSES/MIT.txt)) |
| The host (`src/`, `tests/`, `CMakeLists.txt`) | GPL-2.0-or-later ([LICENSES/GPL-2.0-or-later.txt](LICENSES/GPL-2.0-or-later.txt)) |
| `3rdparty/libretro-common` | MIT, submodule of [libretro/libretro-common](https://github.com/libretro/libretro-common) (only `libretro.h` is used) |
| `3rdparty/miniaudio` | Public domain or MIT-0, submodule of [mackron/miniaudio](https://github.com/mackron/miniaudio) at 0.11.26 |
| `cores/patches` | GPL-3.0-only ([LICENSES/GPL-3.0-only.txt](LICENSES/GPL-3.0-only.txt)), patches to [libretro/swanstation](https://github.com/libretro/swanstation) and [libretro/parallel-ps2](https://github.com/libretro/parallel-ps2) that the host's SwanStation and LRPS2 are built with; the `ps3-*` patches to [libretro-fork/parallel-ps3](https://github.com/libretro-fork/parallel-ps3) are GPL-2.0-only ([LICENSES/GPL-2.0-only.txt](LICENSES/GPL-2.0-only.txt)), as parallel-ps3 is ([docs/host.md](docs/host.md) "SwanStation patches", "LRPS2 patches" and "parallel-ps3 patches") |
| `cores/apply-core-patches.sh`, `cores/apply-swanstation-patches.sh`, `cores/ps3-built-with.sh` | MIT |

The JSON fixtures cannot hold a comment, and the patches' headers hold only
DEP-3 fields, so [REUSE.toml](REUSE.toml) gives their licences. A launcher may copy anything that is MIT here.
