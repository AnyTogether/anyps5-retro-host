<!-- SPDX-License-Identifier: MIT -->
<!-- SPDX-FileCopyrightText: 2026 AnyPS5 Desktop contributors -->

# PS3 games through the host

PS3 comes after PS2. This document says which libretro core the host runs
PS3 games with, how that core is built and shipped, how the player's firmware
reaches it, how it draws, what the protocol gains, and what is left.
[protocol.md](protocol.md) stays the contract; this is the design behind its
`ps3` capability. It follows the maintainers' answer on
[AnyPS5-Desktop#170](https://github.com/AnyTogether/AnyPS5-Desktop/issues/170).

**What is built.** The host lists `ps3`, takes `start.console: "ps3"` with a
PS3 game file, loads parallel-ps3, reports its name in `status.core` and the
console in `status.console`, gives it a DualShock 3 per connected port, fixes
four of its options (the renderer, and the network, PSN and UPnP, so it opens
no network connection), refuses a core built for another console, ends a game
with `errorCode` `bios` when no firmware is installed, and gives a PS3 game
ten minutes for its first frame. The `ps3-core` workflow builds parallel-ps3
at `PS3_COMMIT` on Windows x64, Linux x64 and macOS arm64 and checks, with the
real core, that it loads, reports `ps3` and its name, and refuses a game for
the missing firmware; the option and controller handling is checked with the
host's fake core (`host_test.py ps3_game`). **CI boots no PS3 program**:
parallel-ps3 boots nothing without Sony's firmware, which may not be used
here. **Not seen yet**: a PS3 game reaching gameplay through the host on any
system. "Not done yet" lists what the package still needs before it ships.

## Which core

[libretro-fork/parallel-ps3](https://github.com/libretro-fork/parallel-ps3),
branch `libretro`, is the libretro team's port of RPCS3. It is the line the
maintainers chose on #170: it has no FFmpeg and no protobuf, loads its Vulkan
library at run time, and builds with CMake through its own CI scripts. The
older `libretro/rpcs3-libretro` line on git.libretro.com still carries the
FFmpeg prebuilt and protobuf, and its GitHub mirror stopped on November 8,
2026, so it was turned down.

## The core

The host builds the core from
[B-Howell/parallel-ps3](https://github.com/B-Howell/parallel-ps3), branch
`fix/windows-clang64`, at `PS3_COMMIT`,
`0e8b620ac31f759d0c6f6e7e89bf53e557033785`. That is upstream `b5be01e`
(`PS3_BASE`) plus five commits, all in one mailbox,
[`b5be01e...0e8b620.patch`](https://github.com/B-Howell/parallel-ps3/compare/b5be01e58dc7c18a1e499a71653c848a1a39c375...0e8b620ac31f759d0c6f6e7e89bf53e557033785.patch):

- [`894dadd`](https://github.com/B-Howell/parallel-ps3/commit/894dadd6053de3d49a7772639b317e9d04580a92)
  makes it build on macOS: the LLVM tree's TableGen got no SDK, Apple's `ar`
  was handed a response file, MoltenVK's headers were not found, clang refused
  C casts in C headers, and CMake's file lists had drifted from the Makefile.
- [`53b2ac9`](https://github.com/B-Howell/parallel-ps3/commit/53b2ac9) and
  [`8d291d8`](https://github.com/B-Howell/parallel-ps3/commit/8d291d8bd4cc1fc8dcc189023c05e2df68b99398)
  make it build on Windows again: MSYS2 clang64's current libc++ no longer
  brings `<vector>`, `<system_error>`, `<exception>` and `<iterator>` in
  through other headers, so five files that used them without including them
  stopped compiling.
- [`d64b98c`](https://github.com/B-Howell/parallel-ps3/commit/d64b98c7cd1ecdf2b4bf1f8dc71e77875eec9535) lets
  the core make its own Vulkan device on macOS. It asked MoltenVK for
  `VK_KHR_portability_enumeration`, which only the Vulkan loader offers, so
  with MoltenVK opened on its own, as here, every instance failed and the core
  reported "no Vulkan driver" on a Mac with a Metal GPU (seen on the macOS CI
  runner).
- [`0e8b620`](https://github.com/B-Howell/parallel-ps3/commit/0e8b620ac31f759d0c6f6e7e89bf53e557033785) gives
  each of the core's threads an 8 MiB stack on Windows, as macOS already asks
  for and Linux gives by default. With a stack size of 0, `_beginthreadex`
  takes the executable's reserve: RPCS3's own large one in RPCS3, but Windows'
  1 MiB in the host. `rsx::shaders_cache<vk::pipeline_props,
  vk::program_cache>::load`, called from `VKGSRender::on_init_thread`, needs
  more than that, so the RSX thread overflowed its stack (`0xC00000FD`) as the
  renderer started. Found on the Windows CI runner with a symbol build of the
  core under `cdb`.

Upstream takes no pull request without its developer's permission and has
issues turned off, so the commits live on that fork, and the maintainers
chose to pin it ([#170, November 27,
2026](https://github.com/AnyTogether/AnyPS5-Desktop/issues/170); the four
later commits came after that answer). When upstream moves on, the commits
are applied again with `git am --3way`, and once upstream has equivalent
fixes, `PS3_COMMIT` goes back to upstream itself.

The core is built with the core's own scripts, as its own CI and the
libretro buildbot build it, so the host carries no build of its own to keep
in step with upstream's:

| System | Script | Where |
| --- | --- | --- |
| Linux x64 | `.ci/build-libretro.sh` | the core's CI image `rpcs3/rpcs3-ci-jammy:2.1`, clang, the image's LLVM |
| Windows x64 | `.ci/build-windows-clang-libretro.sh` | MSYS2 clang64, its LLVM; the core links its libraries statically, so the DLL needs only Windows |
| macOS arm64 | `.ci/build-macos-libretro.sh` | Xcode 16.0 (the buildbot's), LLVM from the tree, MoltenVK v1.4.2's release |

The core's submodules use paths relative to their GitHub owner (`../../…`),
which a fork does not have, so the workflow points them at GitHub as the
buildbot does before it fetches them. A whole build takes about an hour, so
`ps3-core.yml` keeps each system's core in the Actions cache under
`PS3_COMMIT` and `PS3_BUILD`, and builds it again only when either changes.

The host applies no patches of its own to parallel-ps3. Its
`library_version` is the core's own; a build identity like SwanStation's and
LRPS2's is only needed for online play, which PS3 does not have here.

## The firmware

parallel-ps3 boots nothing without the PS3's system software. The player
gets `PS3UPDAT.PUP` from Sony; the launcher copies it into `parallel-ps3` in
the system directory, and the core finds it there in any letter case
(`find_firmware_pup` in `rpcs3/libretro/libretro_core.cpp`) and installs it
in `retro_init`, before the game loads. The installed firmware stays in
`parallel-ps3` (its `dev_flash`) for later games. Nothing of Sony's is ever
shipped, fetched or tested in CI.

A game started with no firmware installed ends with `errorCode` `bios` and
"No PS3 firmware is installed.". The host knows it from the core's log line
`RPCS3: booting <path> failed: firmware_missing`, which `do_boot_game` writes
when the boot is refused. A game that needs a newer firmware than the one
installed ends with `bios` and "The installed PS3 firmware is too old for this
game." (the same line ending in `firmware_version`). A firmware the core
cannot install is reported by the core's installer; the boot then fails where
it needs it, as `core`.

## Games

`start.disc` is a disc image (`.iso`), the `PS3_DISC.SFB` of a disc folder,
a game's `EBOOT.BIN` (in `PS3_GAME/USRDIR` of a disc folder, or of an
installed game), or a `.self` or `.elf` program: the files parallel-ps3
boots (`valid_extensions` in `retro_get_system_info`) less `.pkg` and
`.sfo`. A `.pkg` installs a game into the console's hard disk rather than
starting one, and a `PARAM.SFO` names a game rather than being one; a
launcher installs the first and starts the game it installed.

## Drawing

parallel-ps3 asks the frontend for a Vulkan context first. The host makes
only OpenGL contexts, so it refuses; the core then draws on a Vulkan device
of its own, through the Vulkan library it opens at run time, and hands each
finished frame to `retro_run` in memory, as XRGB8888 (its "readback" path,
the one its Android and Apple builds take). The host shows those frames as it
shows any software frame. That costs a copy of each frame through the CPU,
which at 1280 × 720 is about 3.7 MB a frame; it needs no change to how the
host draws. Its OpenGL renderer needs OpenGL 4.5, which macOS does not have,
so the host fixes the renderer to Vulkan on every system.

The core finds Vulkan by name: `libvulkan.so.1` or `libvulkan.so` on Linux,
`vulkan-1.dll` on Windows (both part of the GPU driver), and
`libvulkan.dylib`, `libvulkan.1.dylib` or `libMoltenVK.dylib` on macOS, which
has none of its own. The macOS package therefore ships MoltenVK beside the
core (see "Releases"). A bare name is looked up in the run paths (`LC_RPATH`)
of the library that opens it and of the main program (dlopen(3)); the core
has none, so the macOS host is linked with the run path `@executable_path`,
and finds `libMoltenVK.dylib` in its own folder, where the packages unpack.
The first CI run showed it: with MoltenVK beside the core and no run path,
the core reported "no Vulkan driver".

## Starting a game

A PS3 game's first start installs the firmware (when it is not yet
installed) and compiles the game's PowerPC code with LLVM before the game
draws, which on a first boot can take minutes; later starts reuse the
compiled code. So a PS3 game has ten minutes, not one, to publish its first
frame before it ends with `didNotStart` (protocol.md "Timeouts"). Once it
draws, the usual 10-second stall limit holds; the core hands a duplicate
frame each `retro_run` while it compiles shaders, and a duplicate counts as a
frame there.

The host runs a core on a thread of its own and unloads it only after that
thread has ended, from the game's thread. On Windows, the thread that ran
parallel-ps3 used to unload it and then end, and as it ended Windows ran one
of the core's fiber-local storage callbacks in the unloaded library (an
access violation, `0xC0000005`, now and then after a refused boot). Unloading
it from the control thread instead, when the game was released, made the
host miss a 5-second reply once on Linux; the host logs how long each unload
takes, and in CI it is 3 to 11 ms. `ps3_core.py` starts five games in one host to
cover loading and unloading the core in turn.

## What the protocol gains

- The capability `ps3`, `start.console` `"ps3"` and `status.console`
  `"ps3"`. A host that lists `ps3` also lists `ps2`, which `status.console`
  is tied to.
- The PS3 game files above for `start.disc`; `initialDisc` and `lockstep` are
  `argument` errors for a PS3 game, and the `lockstep` method returns `false`.
- Four options the host fixes and leaves out of `status.options`:
  `rpcs3_renderer` (`vulkan`, see "Drawing"), and `rpcs3_network_enabled`,
  `rpcs3_psn_status` and `rpcs3_upnp` (`disabled`), which would otherwise open
  connections to the internet, to RPCS3's RPCN server and to the router.
- `errorCode` `bios` for a missing or too old firmware, and the ten-minute
  first frame.
- `saveState` and `loadState` answer `false` for a PS3 game (see "Not done
  yet").
- The controller is `RETRO_DEVICE_JOYPAD`, which parallel-ps3 takes for a
  DualShock 3 with its sticks and pressure-sensitive buttons.
- The core keeps the games' saves on the console's hard disk in
  `parallel-ps3` in the system directory, not in `saves`, so the memory card
  rules of protocol.md "start" do not cover them.

## macOS

parallel-ps3 needs macOS 14 or later: its scripts build for
`MACOSX_DEPLOYMENT_TARGET` 14.0, and RPCS3 needs it. The host keeps its own
macOS 11 target, as the maintainers asked, and a launcher does not offer the
PS3 package on an older macOS and says why (protocol.md "Finding and
checking the host"). The macOS package is arm64 only: the core's x86_64 slice
builds, but RPCS3 on an Intel Mac is not a target the maintainers asked for.

## Releases

A release ships parallel-ps3 in a core package of its own, `ps3`, for every
system, as LRPS2 ships in `lrps2` (protocol.md "Finding and checking the
host"): `anyps5-retro-host-<version>-<os>-<arch>-ps3.zip` and its `.files`,
under the same `SHA256SUMS`. It holds `parallel_ps3_libretro`, the core's
licence (GPL-2.0-only) and the notices of the code built into it under
`licenses/ps3-`, and `SOURCE-ps3.txt`, which names `PS3_REPOSITORY` at
`PS3_COMMIT`, the upstream `PS3_BASE` it is built on, and the compare
`.patch` between them, so anyone can see what differs from upstream. The macOS package also holds MoltenVK
(`libMoltenVK.dylib`, v1.4.2, unmodified) with its Apache-2.0 licence, beside
the core, where the core's `dlopen("libMoltenVK.dylib")` finds it.

The release does not run the core from the zip itself, as it does for LRPS2.
It calls `ps3-core.yml`, which runs each system's core through the host from
one folder laid out as the unpacked packages are (host, core and, on macOS,
MoltenVK side by side), and then checks that the zip holds those same bytes.
`--check --ps3-commit` also checks that every `SOURCE-ps3.txt` names that
commit.

On Linux the core needs ALSA's `libasound.so.2` at load time (for RtMidi), as
desktop distributions install it.

## Not done yet

- The macOS release host is built for macOS 11, and `ps3-core.yml` builds
  the host the test uses without that deployment target; the release host
  with the packaged MoltenVK is not run in CI.
- On Windows the CI loader is MSYS2's `vulkan-1.dll` beside the host, not
  the one a GPU driver puts in System32, which players have.
- A game reaching gameplay through the host on macOS arm64, Windows and Linux,
  with the player's own firmware and game.
- The launchers: the PS3 emulator as a download of its own in Settings ›
  Emulators, the firmware row, the experimental label, and the macOS 14 floor.
- Save states: parallel-ps3 writes them at a size of their own each
  (`RETRO_SERIALIZATION_QUIRK_CORE_VARIABLE_SIZE`), and the host's save
  states have not been tried with it, so `saveState` and `loadState` answer
  `false` for a PS3 game.
- Internal resolution: `rpcs3_resolution_scale` reaches the core as given; a
  frame larger than 8192 × 8192 ends the game with `frameTooLarge`.
- Options parallel-ps3 marks "(Restart required)" in their info text rather
  than their title are not listed as `restart`.
