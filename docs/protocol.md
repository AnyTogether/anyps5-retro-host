<!-- SPDX-License-Identifier: MIT -->
<!-- SPDX-FileCopyrightText: 2026 AnyPS5 Desktop contributors -->

# anyps5-retro-host protocol, version 1

This document is the whole contract between an AnyPS5 launcher (the Flutter
launcher on Windows and Linux, the Swift launcher on macOS) and
`anyps5-retro-host`, the separate program that runs emulator cores. Either
side can be written from this document and the fixtures in
[`fixtures/v1`](../fixtures/v1) alone.

Version 1 runs one PS1 game for local players: start, play, change discs,
change settings, stop. The `coreIdentity` capability adds the core build
identity two players' launchers compare before PS1 online play
([netplay.md](netplay.md) "Core build identity"), and `gameTiming` the
frame rate the host paces the game to and the console's region. A launcher
may use it, for example to pace an online match ([netplay.md](netplay.md)
"Frame rate", a proposal). The `ps2` capability starts a PS2 game the same
way as a PS1 game, on LRPS2 with the player's own BIOS ([ps2.md](ps2.md)).
`ps1Lockstep` adds a PS1 game that runs one frame per input the launcher
hands it, so two hosts given the same inputs run the same frames (see
[Lockstep](#lockstep)). `gamePerformance` adds how fast the game really
runs and which GPU draws it, so a launcher can choose settings the PC keeps
up with. The `ps3` capability starts a PS3 game on parallel-ps3 with the
player's own firmware ([ps3.md](ps3.md)). How a match would use lockstep, joining a
running game from a state, rollback and how a match reaches the other player
are part of [netplay.md](netplay.md)'s proposal, which the maintainers have
not agreed on yet.

The words MUST, MUST NOT and SHOULD are used as in RFC 2119.

## Licences

| Part | Licence |
| --- | --- |
| This document, the fixtures and the fixture checker | MIT |
| `anyps5-retro-host` | GPL-2.0-or-later |
| SwanStation (the PS1 core) | GPL-3.0, [libretro/swanstation](https://github.com/libretro/swanstation), modified by the host's patches in [`cores/patches`](../cores/patches) |
| LRPS2 (the PS2 core, capability `ps2`) | GPL-3.0, [libretro/parallel-ps2](https://github.com/libretro/parallel-ps2), modified by the host's patches in [`cores/patches`](../cores/patches) |
| parallel-ps3 (the PS3 core, capability `ps3`) | GPL-2.0-only, [libretro-fork/parallel-ps3](https://github.com/libretro-fork/parallel-ps3) with the commits that make it build, and draw on its own Vulkan device, on every system, from [B-Howell/parallel-ps3](https://github.com/B-Howell/parallel-ps3) ([ps3.md](ps3.md) "The core") |
| MoltenVK (in the macOS PS3 package) | Apache-2.0, [KhronosGroup/MoltenVK](https://github.com/KhronosGroup/MoltenVK), unmodified |

The launcher never links the host or a core, and shares no code with the
host. A launcher MAY copy code from this document or the fixtures. Each host
release names the SwanStation commit it was tested with, and the distributed
SwanStation build is made from that commit's source with the patches in
[`cores/patches`](../cores/patches) applied ([host.md](host.md) "SwanStation
patches"). The same holds for LRPS2 and its commit ([host.md](host.md)
"LRPS2 patches"). Releases ship this patched SwanStation and this patched
LRPS2, not unmodified ones, LRPS2 in a package of its own, and no PS2 BIOS
([ps2.md](ps2.md) "Releases"). LRPS2 is GPL-3.0, and the PCSX2 files in it
are LGPL-3.0-or-later; its package carries both licence texts, and each
package carries the notices of the code its core builds in ([host.md](host.md)
"Releases").
The host is GPL-2.0-or-later so that one host can later run GPL-3.0 cores
(SwanStation, LRPS2) and GPL-2.0-only cores (RPCS3). It only ever loads one
core at a time. A core's patches are published with the host, in
[`cores/patches`](../cores/patches), with the repository and commit they
apply to. As GPL-3.0 section 5(a) asks, each patch, and each file it changes,
carries a dated notice that it was modified, and a package's `SOURCE.txt` or
`SOURCE-<core>.txt` and the `anyps5-core-source.txt` in the release's source
archive give the date the patches last modified the core. The release's source archive holds the patched source.

## Processes

The launcher starts the host the first time the player opens a PS1 game. A
player who never opens one never starts it. One host runs games one after
another until the launcher exits or the host fails.

The host has no window, no console and no dialog boxes. It draws only into the
frame ring. The **launcher's window is the target for screenshots, capture,
Remote Play and focus** for an emulated game. The host plays the game's audio
itself, so per-process audio capture uses the host's process id. It keeps
about 80 ms of sound queued, so a frame's sound plays about 80 ms plus the
sound device's own buffer after the frame is published (host.md "Sound").

**Process id.** The launcher uses the process id it got when it started the
host (from `CreateProcessW` or `posix_spawn`) for audio capture, focus and
killing. It never uses the `pid` in [`welcome`](#welcome) for those. A
`welcome` whose `pid` is not that process id is a protocol error.

**Network.** In version 1, the host and the core MUST NOT open any network
connection or listening socket. This would hold for online play too:
whatever carries a match between players, the host only runs the frames it
is given ([netplay.md](netplay.md) "Who owns the network" proposes that the
launcher carries them). The only channel the host has is the one the
launcher hands it. LRPS2 can emulate the PS2's ethernet adapter with real
sockets, so the host fixes its `pcsx2_dev9_eth` option at `disabled` (see
[start](#start)), whatever the launcher sends. Reading a game or BIOS file
that the operating system serves from a network share (SMB, NFS) is ordinary file access, not a
network connection under this rule, and neither is playing sound through the
system's sound service over its local socket (PulseAudio or PipeWire on
Linux). The host repository's CI traces the host's network calls with
`strace -f -e trace=%network` on Linux while it runs the conformance
sessions and its own host tests, among them an OpenGL game with `DISPLAY`
naming an X server over TCP (`host_test.py`, `gpu_network`). A session fails on any socket that is not `AF_UNIX`, on any `bind`
or `listen`, and when its trace is missing or holds none of the host's reads
of the control stream, which every session has, so a trace that recorded
nothing cannot pass. The host makes its OpenGL contexts without a window
system (host.md, "GPU rendering"), so `DISPLAY` and `WAYLAND_DISPLAY` lead it
nowhere.

### Starting the host

| OS | Control stream | Command line |
| --- | --- | --- |
| Windows | Two anonymous pipes, one per direction | `--ipc-read <handle> --ipc-write <handle> --parent-pid <pid>` |
| Linux | `socketpair(AF_UNIX, SOCK_STREAM \| SOCK_CLOEXEC)` | `--ipc-fd 3 --parent-pid <pid>` |
| macOS | `socketpair(AF_UNIX, SOCK_STREAM)` with `FD_CLOEXEC` set on both ends | `--ipc-fd 3 --parent-pid <pid>` |

`<pid>` is the launcher's own process id, in decimal.

- **Windows.**
  - The launcher creates both pipe ends not inheritable. Just before it
    starts the host it makes the host's two ends inheritable, and passes
    exactly those two handles with `PROC_THREAD_ATTRIBUTE_HANDLE_LIST`, so
    no other handle is inherited. Straight after `CreateProcessW` returns, it
    makes them not inheritable again and closes its copies. Handle values
    are decimal.
  - While the two ends are inheritable, no other process start in the
    launcher may take a copy. So every process the launcher starts with
    inherited handles passes its own `PROC_THREAD_ATTRIBUTE_HANDLE_LIST`, and
    one that cannot is started under the same lock as the host, never while
    the two ends are inheritable.
  - The host also opens the launcher with `SYNCHRONIZE` only and treats the
    launcher's exit like end-of-stream, so a copy of a pipe end left anywhere
    else cannot keep it running.
  - The host is started with `CREATE_SUSPENDED`, assigned to a job object
    with `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE` that only the launcher holds,
    and only then resumed. So the host never runs outside the job, and it
    ends when the launcher ends.
  - The host calls `SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)`
    and `SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX)` before
    loading a core, and loads the core with
    `LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS`. So a
    library the core or the sound library loads by name comes from the
    host's directory, the core's directory (for the core's own imports) or
    System32, never from the working directory or `PATH`.
- **Linux.**
  - The launcher's end keeps `SOCK_CLOEXEC`. The host's end is moved to
    descriptor 3 in the child (`posix_spawn_file_actions_adddup2`, which
    clears close-on-exec on the copy). The launcher spawns with
    `POSIX_SPAWN_SETSIGMASK` (an empty mask) and `POSIX_SPAWN_SETSIGDEF`
    (`SIGTERM` back to its default), so a signal the launcher blocks or
    ignores is not blocked in the host.
  - At start the host closes every descriptor above 3 (`close_range(4,
    ~0U, 0)`, or a loop over `/proc/self/fd` where that is missing),
    unblocks every signal, sets `SIGTERM` back to its default (so it does
    not depend on the launcher's `POSIX_SPAWN_SETSIGDEF`), then calls
    `prctl(PR_SET_PDEATHSIG, SIGTERM)`. It then exits at once if `getppid()`
    is not `--parent-pid`. `SIGTERM` is handled like [`shutdown`](#shutdown).
  - `PR_SET_PDEATHSIG` fires when the thread that started the host exits,
    so the launcher MUST start the host from a thread that lives as long as
    the launcher.
- **macOS.**
  - The launcher spawns with `POSIX_SPAWN_CLOEXEC_DEFAULT` and a dup2 action
    for descriptor 3, so only that descriptor reaches the host. It also sets
    `POSIX_SPAWN_SETSIGMASK` and `POSIX_SPAWN_SETSIGDEF` as on Linux.
  - At start the host unblocks every signal, sets `SIGTERM` back to its
    default and exits at once if `getppid()` is not `--parent-pid`, as on
    Linux. `SIGTERM` is handled like [`shutdown`](#shutdown).
  - Both sides set `SO_NOSIGPIPE` on their end.
  - The host watches `--parent-pid` with a kqueue `EVFILT_PROC` /
    `NOTE_EXIT` filter and treats the launcher's exit like end-of-stream. If
    registering the filter fails with `ESRCH`, the launcher is already gone,
    and the host exits at once.
  - macOS has no `MSG_CMSG_CLOEXEC`, so each side sets `FD_CLOEXEC` on a
    received descriptor straight after `recvmsg` returns it.
- **Linux and macOS** send with `MSG_NOSIGNAL` where it exists, so a closed
  peer gives an error, not `SIGPIPE`.

### Finding and checking the host

A release launcher runs only a host it ships with or a host release it
downloads, kept in storage of its own that only the user can write:

- **A host it ships with** is in its own directory on Windows and Linux, and
  in `Contents/Helpers` in the app bundle on macOS. It finds its own
  directory with `GetModuleFileNameW`, `/proc/self/exe` or
  `_NSGetExecutablePath`.
- **A host it downloads** MAY be kept in a folder of its own data folder
  instead: `%LOCALAPPDATA%\<launcher>` on Windows, `$XDG_DATA_HOME/<launcher>`
  (by default `~/.local/share/<launcher>`) on Linux, and
  `~/Library/Application Support/<launcher>` on macOS. Its own directory often
  cannot take a download: an AppImage mounts it read-only, and an installer
  may put the launcher where the user cannot write.

Wherever the host is kept, the launcher makes the checks below, the
signature first, and holds what it checked until the host has exited, as
the paragraph after them says for each system. Where the host is kept
changes nothing in those checks.

**Signed files.** A host release is signed the way launcher releases are:

- `SHA256SUMS` lists one file a line as `shasum` writes it, `<64 hex
  digits>  <file name>`, with names that contain no `/` or `\`.
- `SHA256SUMS.sig` holds `ed25519 <key id> <base64 signature>` lines: Ed25519
  signatures of `SHA256SUMS` by the release keys built into the launcher.
  One good signature by a built-in key is enough.
- For each system the release has the **host package**,
  `anyps5-retro-host-<version>-<os>-<arch>.zip`, which holds the host and
  SwanStation, and `anyps5-retro-host-<version>-<os>-<arch>.files`, which
  lists every file in that zip in the same `shasum` format, with `/` between
  directories. `<version>` is the host's release, as in [`welcome`](#welcome).
- A core that not every player needs ships in a **core package** of its own,
  `anyps5-retro-host-<version>-<os>-<arch>-<core>.zip` with its `.files`, in
  the same release: `lrps2`, which holds LRPS2 (`pcsx2_libretro`) for a
  host with `ps2`, and `ps3`, which holds parallel-ps3
  (`parallel_ps3_libretro`) for a host with `ps3` and, for macOS, MoltenVK
  (`libMoltenVK.dylib`) beside it ([ps3.md](ps3.md) "Releases"). A core package holds its core
  library, `SOURCE-<core>.txt` and its licences under `licenses/<core>-`. No
  file in it has the name of a file in the host package, so both unpack into
  one folder. A release has a core package for every system or for none, and
  only beside a host package of the same system. A release from before LRPS2
  shipped, such as 1.0.0, has no core package.
- The launcher matches entries by exact file name. It looks only for the
  names of its own system. A launcher that knows no core package finds the
  host package under the same names as before and ignores the rest.

**When it checks.**

- *On download*: it checks the signature first, before it uses anything
  else it fetched, then the zip and the `.files` against `SHA256SUMS`, and
  only then unpacks the zip. It keeps
  `SHA256SUMS`, `SHA256SUMS.sig` and the `.files` beside the unpacked host.
- *Adding a core package*: the player adds a core package as an emulator of
  its own, and a player who never adds it never downloads it. The launcher
  takes it from the same release as the installed host, the one whose
  `SHA256SUMS` it keeps, and checks it the same way as on download. It then
  unpacks it into the host's folder and keeps its `.files` there. When the
  launcher installs another host release, it installs every core package it
  had in the same step from that release. A core package the new release
  lacks is removed. So one signed `SHA256SUMS` covers every file in the
  folder. Removing a core package deletes the files its `.files` lists and
  the `.files` itself, once the host has exited.
- *Before it starts the host*: it checks the signature again, and the
  host package's `.files` and the `.files` of every core package it
  installed against `SHA256SUMS`. It then checks the host executable and
  every core library those `.files` list against them, and on Windows holds
  them all (below). It does not check only the core of the first game: a
  launcher can keep one host for several games, and the host loads a core
  for each `start`, so a PS2 game started on a host that was started for a
  PS1 game loads LRPS2 too. A core library that no checked `.files` lists
  is never given to the host. A launcher offers PS2 games only when the LRPS2
  package is installed and the host lists `ps2`, and PS3 games only when the
  `ps3` package is installed and the host lists `ps3`. parallel-ps3 needs
  macOS 14 or later while the host runs on macOS 11, so on an older macOS a
  launcher does not offer the `ps3` package and says why ([ps3.md](ps3.md)
  "macOS").
- *Minimum version*: each launcher release has a minimum host version built
  in. It does not use an older host, even a signed one, so an old signed
  host with a known fault cannot be put back in its place.

On Windows the launcher hashes each file from a handle it opened without
`FILE_SHARE_WRITE` or `FILE_SHARE_DELETE`, and keeps those handles open
until the host has exited. The host loads a core library again for each
game it starts, so a handle closed after the first game would leave the next
game's load unprotected. Holding the handles does not stop the host loading
the library, and no other program can write, rename or delete the file while
they are open. So the file it checked is the file that runs. The launcher's
own updater cannot replace those files either, so before it updates the host
or a core the launcher shuts the host down ([`shutdown`](#shutdown)) and
waits for it to exit. On Linux the
launcher hashes the host executable from a
descriptor it opened with `O_CLOEXEC` at a number above 3 (moved there with
`F_DUPFD_CLOEXEC` if it came out lower, so the `dup2` to descriptor 3 cannot
replace it), and starts the host through that same
descriptor (`/proc/self/fd/<n>` as the path given to `posix_spawn`; the
kernel opens it before close-on-exec descriptors are closed, so the
descriptor itself never reaches the host), so the file
it checked is the file that runs. On macOS the system itself checks the code
signature of the host and of each core library as they are loaded (see
macOS signing below), so a changed file does not run. The core libraries on
Linux are checked by path in the launcher's own storage (its own
directory or its data folder, as above), which only the user can write.

These checks protect against a damaged download and a changed mirror, not
against another program the same user runs, which could change the launcher
itself.

If any check fails, the launcher does not start the host and shows that the
emulator needs to be downloaded again.

A launcher is built in one of three ways, and only a release is published:

- **A release** is what players download. It only ever runs the core
  libraries from the signed host release, after the checks above, and never a
  core the player picks. It ignores the environment variable
  `ANYPS5_RETRO_HOST`. A build that is optimized like a release but not
  published (the Flutter launcher's profile build) is a release here too.
- **A debug build** MAY run the host named by `ANYPS5_RETRO_HOST`, and any
  core, without the checks.
- **A test build** is compiled like a release, with the release's runtime
  libraries, and MAY do what a debug build does. It exists to hand a tester a
  host they built, since a debug build can need runtime libraries that may not
  be given away (Microsoft's debug C++ runtime on Windows). It is made a test
  build when it is compiled, never by a setting, file, argument or
  environment variable of the running launcher, and it MUST NOT be published
  as a release. A launcher's release and nightly builds MUST fail on a test
  build. The Flutter launcher's test build is
  `flutter build <windows or linux> --release
  --dart-define=ANYPS5_UNCHECKED_RETRO_HOST_BUILD=true`, and its release and
  nightly builds run `tool/check_release_build.dart`, which fails when Flutter
  compiled the build with that define or its AOT snapshot holds the test
  build's mark (its `docs/AnyPS5 Desktop - Emulator Host Client.md`, "Debug
  and test builds").

A test build that runs an unchecked host MUST say so where the game plays,
on the game's screen, every time that screen is shown, so that no screenshot
of the game can pass for a release. A note in its settings alone is not
enough. A debug build that runs an unchecked host SHOULD say so in the same
way. The Flutter launcher marks the game's screen with a small corner label
while a game plays on an unchecked host, and a release is compiled without
it (its `docs/AnyPS5 Desktop - Emulator Host UI.md`, "The unchecked-host
mark").

**macOS signing.** The host is signed with Developer ID, the hardened runtime
and library validation, and notarized. The core libraries in a macOS host
release are signed by the same team, so library validation lets the host
load them without the `disable-library-validation` entitlement.

## Framing

Each message is a 4-byte little-endian unsigned length followed by that many
bytes of UTF-8 JSON. The JSON is one object. The length MUST be between 2 and
1,048,576 (1 MiB). Each side handles messages in the order they arrive.

On Linux and macOS, only a [`ring`](#ring) message carries a file descriptor.
It carries exactly one, as `SCM_RIGHTS` data on a `sendmsg` whose data starts
with the first byte of the message's length. If that `sendmsg` sends only part
of the message, the rest goes with plain sends.

The receiver keeps each descriptor with the message it belongs to:

- every read is a `recvmsg` with room for 4 descriptors, using
  `MSG_CMSG_CLOEXEC` where it exists;
- a read never asks for more bytes than are left of the current message: 4
  for a length, then the body's remaining bytes;
- descriptors that arrive on the read holding the first byte of a length
  belong to that message. A descriptor on any other read is a protocol
  error.

A Unix socket never returns data sent before some ancillary data together
with that ancillary data in one read, so these rules keep each descriptor
with its message. If the stream ends in the middle of a message, the receiver
closes any descriptor that came with it.

A write that has not finished after 5 seconds is a failure of the peer: the
launcher handles it as a [host failure](#host-failure), and the host exits.

### Protocol errors

The following are **protocol errors**, on whichever side receives them.

Framing:

- a length outside the range above;
- a body that is not valid UTF-8 or not one JSON object (see [Values](#values));
- a message without a string `type`;
- a known message with a missing or wrongly typed field, or a value out of
  its range. A call's `args` is not checked here: a method argument that is
  wrong is answered with an `argument` error (see [Methods](#methods)), and
  the connection goes on;
- a descriptor on any message other than `ring`, or more than one descriptor;
- a control message other than `SCM_RIGHTS`, or truncated ancillary data
  (`MSG_CTRUNC`).

Order, as the host sees it:

- a first message that is not `hello`;
- a second `hello`.

Order, as the launcher sees it:

- a first message that is not `welcome` or `unsupported`, a second
  `welcome` or `unsupported`, or any message after `unsupported`;
- a `welcome` whose `version` or `pixelFormat` the launcher did not offer,
  or whose `pid` is not the host's process id;
- a `reply` whose `id` is not that of the oldest call still waiting for one;
- a `pong` whose `id` is not that of the oldest ping still waiting for one;
- a `frame` before any `ring`, or a [ring check](#checks-the-launcher-makes)
  that fails.

The launcher sends nothing but `hello` before `welcome`, and nothing after
`unsupported`. The host sends nothing before it has received `hello`.

The receiver closes every descriptor that came with the message in error.
When the launcher sees a protocol error, it kills the host and handles it as a
[host failure](#host-failure). A `welcome` with a version or pixel format the
launcher did not offer is the exception: the launcher kills the host and shows
the [update message](#unsupported), not the crash message. When the host sees
a protocol error, it stops its game the way `shutdown` does and exits.

## Compatibility

- Both sides MUST ignore a `type` they do not know, and MUST ignore object
  fields they do not know, in messages and in method arguments and results.
  Adding a message, a field or a method does not change the version.
- Both sides MUST ignore values they do not know in these lists: the entries
  of `pixelFormats` in `hello` and `unsupported`, and the entries of
  `capabilities` in `welcome`.
- An error `code` or a status `errorCode` the launcher does not know is
  handled as a failure without a known cause: a call that failed, or a game
  that ended with an error.
- Any other value outside what this document allows is out of range, so it
  is a protocol error.
- A change that an existing peer would misread raises the version.

## Values

JSON is read as [RFC 8259](https://www.rfc-editor.org/rfc/rfc8259) describes,
with these rules:

- **Objects.** A key that appears twice in one object, at any depth, is a
  protocol error, because JSON parsers disagree on which one wins.
- **Strings.** A string MUST be valid Unicode. An escape for a lone
  surrogate (such as `\ud800` with no low surrogate after it) is a protocol
  error.
- **Integers.** *Integer* means a JSON number whose value is a whole number.
  A sender writes it with no fraction or exponent, but a receiver decides by
  the value, so `1.0` and `1e0` are the integer 1. Each field gives its range.
  No range in version 1 goes beyond -2147483648 to 4294967295, so a 64-bit
  integer or a double holds every value exactly.
- **Numbers.** *Number* means a JSON number whose value is finite as a
  64-bit IEEE double. `1e400` is out of range.
- No binary data crosses the control stream in version 1. A save state goes
  through a file in the folder `start.states` names
  ([saveState and loadState](#savestate-and-loadstate)).

### Paths

A *path* is a string naming a file or directory with an absolute path for the
host's system, with no NUL character:

- **Windows**: a drive path (`C:\Games\a.cue`), a UNC path
  (`\\nas\games\a.cue`), or either one in long form (`\\?\C:\Games\a.cue`,
  `\\?\UNC\nas\games\a.cue`). `/` is accepted as a separator in the first two
  forms. Device paths (`\\.\…`), drive-relative paths (`C:a.cue`) and
  root-relative paths (`\a.cue`) are not absolute.
- **Linux and macOS**: a path that starts with `/`.

A path MUST NOT contain a `.` or `..` segment or an empty segment (two
separators in a row, other than the `\\` that starts a UNC path). The launcher
resolves those before it sends a path. A path that breaks these rules is an
`argument` error.

The launcher sends paths as UTF-8. A Linux file name that is not valid UTF-8,
or a Windows file name with an unpaired surrogate, cannot be sent. The
launcher does not offer such a game to the player; if the player picks one,
it says that the file name cannot be used and sends nothing.

File extensions (`.cue`, `.CUE`) match without regard to ASCII case.

A file named inside a `.cue` or `.m3u` is found as the core finds it.
SwanStation treats a name as absolute only when it is a drive path on
Windows (`C:\Games\a.bin` or `C:/Games/a.bin`) or starts with `/` on Linux
and macOS, and the core opens such a name as written. It joins any other
name to the directory of the file that names it. The host's own reading of
an `.m3u` entry, for `initialDisc`, follows the same rule, and counts the
entries as SwanStation does: it trims spaces, tabs, CR, LF, vertical tabs and
form feeds from both ends of each line, and skips a line left empty, one
starting with `#`, and one of a single character. A byte order mark is not
removed, so it is part of the first line.

**UNC names.** On Windows, a `.cue` or `.m3u` can name a UNC path
(`\\server\share\track.bin`). The core does not open it as a UNC path: it
joins the name to the directory of the file that names it, and Windows reads
the run of separators as one, so the name points to a file under that
directory (`C:\Games\server\share\track.bin`). So a UNC name in a shared
`.cue` or `.m3u` does not make Windows connect to that server. A drive path
is still opened as written, so a name on a mapped network drive reaches the
server behind that drive. A core that opened UNC names as written would let
the named server get the player's Windows account name and, when the sign-in
uses NTLM, a response it can try to crack offline. Before the host moves to
another SwanStation commit, its maintainers check this again.

## Messages

| Type | Direction | Reply |
| --- | --- | --- |
| [`hello`](#hello) | launcher → host | `welcome` or `unsupported` |
| [`welcome`](#welcome) | host → launcher | — |
| [`unsupported`](#unsupported) | host → launcher | — |
| [`call`](#call-and-reply) | launcher → host | `reply` |
| [`reply`](#call-and-reply) | host → launcher | — |
| [`input`](#input) | launcher → host | none |
| [`ping`](#ping-and-pong) | launcher → host | `pong` |
| [`pong`](#ping-and-pong) | host → launcher | — |
| [`shutdown`](#shutdown) | launcher → host | none, the host exits |
| [`ring`](#ring) | host → launcher | none |
| [`frame`](#frame) | host → launcher | none |
| [`rumble`](#rumble) | host → launcher | none |
| [`step`](#step) | launcher → host | none (capability `ps1Lockstep`) |
| [`sync`](#sync) | host → launcher | none (capability `ps1Lockstep`) |

### hello

The first message of a connection, sent by the launcher. The host sends
nothing before it.

```json
{"type":"hello","minVersion":1,"maxVersion":1,"pixelFormats":["rgba8","bgra8"]}
```

| Field | Type | Meaning |
| --- | --- | --- |
| `minVersion`, `maxVersion` | integer, 1 to 4294967295, `minVersion` ≤ `maxVersion` | The protocol versions the launcher speaks |
| `pixelFormats` | array of strings | The frame pixel formats the launcher can draw, preferred first. Version 1 defines `rgba8` and `bgra8` |

### welcome

The host's answer when it speaks a version in the launcher's range and one of
its pixel formats.

```json
{"type":"welcome","version":1,"pid":4242,"hostVersion":"1.0.0","capabilities":["ps1"],"pixelFormat":"rgba8"}
```

| Field | Type | Meaning |
| --- | --- | --- |
| `version` | integer, 1 to 4294967295 | The highest version both sides speak; used for the rest of the connection |
| `pid` | integer, 1 to 4294967295 | The host's process id. The launcher checks it (see [Processes](#processes)) |
| `hostVersion` | string | The host's release, for logs and error reports |
| `capabilities` | array of strings | What this host can do (see [Capabilities](#capabilities)) |
| `pixelFormat` | string | The pixel format of every frame ring this host will send: the first entry of `pixelFormats` that it supports |

Calls, input and pings MUST NOT be sent before `welcome`. The launcher's
first call after every `welcome` is [`volume`](#volume), with the player's
current volume, before any `start`.

### unsupported

The host's answer when there is no common version or pixel format. The host
exits after sending it.

```json
{"type":"unsupported","minVersion":1,"maxVersion":1,"pixelFormats":["rgba8"]}
```

The fields are the versions and pixel formats the host supports. The launcher
tells the player that the emulator host does not match this launcher and
needs updating. This is not the crash message.

### Capabilities

A capability names a group of methods and messages. The launcher MUST NOT use
a method whose capability the host did not list, and MUST NOT send a field or
a message that a capability adds to a host that did not list it: an older
host ignores an unknown field and an unknown message type, so it would go on
as if they had not been sent. In particular, a launcher MUST NOT send
`start.lockstep` or `step` to a host without `ps1Lockstep`, which would run
the game on its own while the launcher thinks it is in lockstep.

| Capability | Adds |
| --- | --- |
| `ps1` | The methods below, for PS1 games, with controller ports 1 and 2 |
| `coreIdentity` | `core` in [`status`](#status): the loaded core's name and build identity, which two players' launchers compare before a match |
| `gameTiming` | `timing` in [`status`](#status): the frame rate the host paces the game to and the console's region. A launcher may use it, for example to pace an online match ([netplay.md](netplay.md) "Frame rate", a proposal) |
| `ps2` | PS2 games: `console` in [`start`](#start) and in [`status`](#status), with the same methods and ports as PS1 ([ps2.md](ps2.md)) |
| `ps1Lockstep` | [Lockstep](#lockstep) for PS1 games: `start.lockstep`, the method `lockstep`, and the messages `step` and `sync` |
| `saveStates` | [Save states](#savestate-and-loadstate) for PS1 and PS2 games, for one player: `start.states` and the methods `saveState` and `loadState` |
| `ps2ResolutionLimits` | A PS2 game's internal resolution (`pcsx2_upscale_multiplier`) is limited to what the host can pass on, as PS1's is ([`status`](#status)). A launcher offers a PS2 internal resolution only to a host that lists it: a `ps2` host without it gives LRPS2 the value as given, and a frame larger than 8192 × 8192 ends the game with `frameTooLarge` |
| `gamePerformance` | `performance` and `gpu` in [`status`](#status): how fast the game ran over the last 5 seconds of play, and the OpenGL context that draws it |
| `ps3` | PS3 games: `console` `"ps3"` in [`start`](#start) and in [`status`](#status), with the same methods and ports as PS1 but lockstep, and `saveState` and `loadState` answer `false` ([ps3.md](ps3.md)). A host that lists `ps3` also lists `ps2` |

[netplay.md](netplay.md) proposes more capabilities for PS1 online play.

### call and reply

The launcher calls a [method](#methods):

```json
{"type":"call","id":7,"method":"pause","args":true}
```

| Field | Type | Meaning |
| --- | --- | --- |
| `id` | integer, 1 to 2147483647 | Unique for the connection; the launcher counts up from 1. Calls and pings count separately. A launcher about to run out shuts the host down once no game is loaded, and starts a new one for the next game |
| `method` | string | The method name |
| `args` | any | The method's argument; `null` when the method takes none. May be absent, which means `null` |

The host sends exactly one reply for each call, in call order:

```json
{"type":"reply","id":7,"result":null}
{"type":"reply","id":3,"error":{"code":"busy","message":"A game is already loaded."}}
```

A reply has either `result` (any JSON value) or `error`, never both. `error`
has a `code` string, which programs act on, and a `message`, written for a
log. These codes are defined:

| Code | Meaning |
| --- | --- |
| `unknownMethod` | The host has no method of that name |
| `argument` | The argument is missing, the wrong type, or outside the range this document gives |
| `busy` | `start` was called while a game is loaded |
| `start` | The game could not be started; `message` says why |
| `tooLarge` | The result would not fit in one message (1 MiB); this does not happen with reasonable data |

`saveState` and `loadState` add codes of their own
([saveState and loadState](#savestate-and-loadstate)).

The host MUST reply to every call within 5 seconds. Long work, such as
loading a game, runs after the reply, and `status` reports how it is going.

### input

The controller state of one port. It has no reply. The host keeps the last
state of each port and gives it to the core on its next frame. The launcher
sends it when the state changes, and once with all zeros when a game starts
or input focus is lost.

```json
{"type":"input","port":0,"buttons":12,"leftX":0,"leftY":-32768,"rightX":0,"rightY":0}
```

| Field | Type | Meaning |
| --- | --- | --- |
| `port` | integer, 0 or 1 | Controller port 1 or 2 of the console |
| `buttons` | integer, 0 to 65535 | One bit per button, from the table below |
| `leftX`, `leftY`, `rightX`, `rightY` | integer, -32768 to 32767 | The sticks. -32768 is fully left or fully up |

| Bit | Button | Bit | Button |
| --- | --- | --- | --- |
| 0 | Cross | 8 | Circle |
| 1 | Square | 9 | Triangle |
| 2 | Select | 10 | L1 |
| 3 | Start | 11 | R1 |
| 4 | D-pad up | 12 | L2 |
| 5 | D-pad down | 13 | R2 |
| 6 | D-pad left | 14 | L3 |
| 7 | D-pad right | 15 | R3 |

These are the libretro RetroPad bits (`RETRO_DEVICE_ID_JOYPAD_*`) as
SwanStation maps them. Each connected port is a DualShock
(`RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 0)`), so the sticks always
reach the game. Input for a port that is not connected (see
[`connectedPorts`](#connectedports)) is kept and used once the port is
connected.

### ping and pong

```json
{"type":"ping","id":12}
{"type":"pong","id":12}
```

`id` is an integer from 1 to 2147483647, counted up from 1 like call ids. The
host answers each ping from the same thread that answers calls, in order with
the replies, so pongs come in ping order. The launcher sends a ping every 2
seconds while the host runs, whether or not a call is waiting. See
[Timeouts](#timeouts).

### shutdown

```json
{"type":"shutdown"}
```

The host stops its game as [`stop`](#stop) does (memory cards are written),
then exits. The host MUST exit within 10 seconds of receiving it.

### ring

New frame memory, sent before the first frame that needs it. That is the
host's first frame, and any frame larger than the current ring's slots.

```json
{"type":"ring","bytes":3690496,"handle":1234}
```

| Field | Type | Meaning |
| --- | --- | --- |
| `bytes` | integer, 4108 to 805310464 | The size of the ring in bytes. It MUST equal `4096 + 3 × slotBytes` from the ring's header |
| `handle` | integer, 1 to 4294967295 | Windows only: the section handle's value in the host process |

On Windows the launcher takes the section with `DuplicateHandle` from the
host process. It holds the host's process handle, which includes
`PROCESS_DUP_HANDLE`. On Linux and macOS the memory comes as the message's
descriptor. See [Frame ring](#frame-ring) for what the launcher checks before
using it.

### frame

```json
{"type":"frame"}
```

A new frame has been published in the current ring. The launcher's raster
thread reads the newest frame when it next draws. Frames can be skipped; only
the newest frame matters.

### rumble

```json
{"type":"rumble","port":0,"strong":65535,"weak":0}
```

The core's vibration for one port changed. `port` is 0 or 1. `strong` and
`weak` are integers from 0 to 65535, for the large and small motor. The
launcher forwards them to the controller seated at that port, if it can
vibrate. The launcher itself sets both motors of every port to 0:

- when the game ends, and when it calls `release` or `start`;
- when it pauses the game (`pause` with `true`) and when input focus is lost;
- when a controller leaves its port;
- on a [host failure](#host-failure).

The host sends nothing for those resets. While the game is paused or the
launcher does not have input focus, the launcher does not forward `rumble`.

## Methods

All methods below have the `ps1` capability, except `lockstep`, which has
`ps1Lockstep`, and `saveState` and `loadState`, which have `saveStates`. A
call whose argument has the wrong
type, or a value outside the range given below, is an `argument` error
whether or not a game is loaded. With a valid argument and no game loaded,
`status` returns `null`; `pause`, `stop` and `release` do nothing and return
`null`; and `connectedPorts`, `changeDisc`, `option`, `saveState` and
`loadState` return `false`.

### start

Loads and starts a PS1 game, or, with the `ps2` capability and `console`
`"ps2"`, a PS2 game, or, with the `ps3` capability and `console` `"ps3"`, a
PS3 game.

```json
{"core":"C:\\Users\\p\\AppData\\Roaming\\AnyPS5\\retro-host\\swanstation_libretro.dll",
 "disc":"D:\\Games\\PS1\\FF7\\FF7.m3u",
 "system":"C:\\Users\\p\\AppData\\Roaming\\AnyPS5\\retro\\system",
 "saves":"C:\\Users\\p\\AppData\\Roaming\\AnyPS5\\retro\\saves\\ps1",
 "options":{"swanstation_GPU_ResolutionScale":"4","swanstation_GPU_TextureFilter":"Bilinear"},
 "initialDisc":1}
```

| Field | Type | Meaning |
| --- | --- | --- |
| `console` | string, optional | Capability `ps2`: `"ps1"` (the default) or `"ps2"`; capability `ps3`: also `"ps3"`. Any other value is an `argument` error. The launcher MUST NOT send it to a host without `ps2`, nor `"ps3"` to a host without `ps3` |
| `core` | path | The SwanStation library the launcher checked; for a PS2 game, LRPS2 (`pcsx2_libretro`); for a PS3 game, parallel-ps3 (`parallel_ps3_libretro`) |
| `disc` | path | A `.cue`, `.chd`, `.pbp` or `.m3u` file; for a PS2 game a `.iso`, `.chd`, `.cso`, `.zso`, `.cue` or `.elf` file, and no `.m3u`; for a PS3 game a disc image (`.iso`), the `PS3_DISC.SFB` of a disc folder, a game's `EBOOT.BIN`, or a `.self` or `.elf` program ([ps3.md](ps3.md) "Games") |
| `system` | path | The core's system directory (BIOS files). LRPS2 looks for the PS2 BIOS in `pcsx2/bios` in it ([ps2.md](ps2.md) "The BIOS"). parallel-ps3 keeps everything in `parallel-ps3` in it: the installed firmware, the console's hard disk with the games' saves, and its caches, and installs the firmware from a `PS3UPDAT.PUP` the launcher put there ([ps3.md](ps3.md) "The firmware") |
| `saves` | path | Where memory cards are kept; the host creates it if needed. Memory card 1 is the file `<disc's name without its extension>.srm` in it, as libretro frontends name it, and is checked for changes every 5 seconds between frames, also while paused, and written whenever the game ends: to a file beside it, flushed to the disk, then renamed over it, so a crash or power cut leaves the old card or the new one. A card file the host cannot read is left as it is and never written over, and `status.cardUnreadable` is `true`. A game started with `lockstep` neither reads nor writes the file ([Lockstep](#lockstep), "The memory card") |
| `options` | object of strings, optional | Core option values saved by the player, by key, including the internal resolution (`swanstation_GPU_ResolutionScale`, and for a PS2 game `pcsx2_upscale_multiplier`). Unknown keys and values are ignored |
| `initialDisc` | integer 0 to 127, optional | Only for an `.m3u`: the index of the playlist entry to insert at boot. With any other `disc`, and for a PS2 or PS3 game, it is an `argument` error |
| `states` | path, optional | Capability `saveStates`: the folder where this game's save states are kept ([saveState and loadState](#savestate-and-loadstate)). The host creates it on the first save, and writes nothing else in it. Without it, `saveState` and `loadState` are `argument` errors. The launcher MUST NOT send it to a host without `saveStates` |
| `lockstep` | object, optional | Capability `ps1Lockstep`: the game starts in [lockstep](#lockstep), as the `lockstep` method's argument says, on the host's empty memory card rather than the player's, and runs not even its first frame before a `step`. For a PS2 or PS3 game it is an `argument` error |

A PS2 game's memory card is the core's own: LRPS2 keeps card 1 as `<disc's
name without its extension>.ps2` in `saves`. When the file is missing it
creates a blank, unformatted 8 MiB card (every byte 0xFF, `create_card` in
LRPS2's `pcsx2/MemoryCardFile.c`), which a game offers to format before its
first save. The core writes the card itself, so the `.srm` rules above and `cardUnreadable` do not cover
it. The host gives LRPS2 fixed values for `pcsx2_shared_memory_cards`
(`disabled`, which makes that per-game card), `pcsx2_renderer` (`Auto`),
`pcsx2_multitap` (`disabled`), `pcsx2_usb_camera` (`disabled`, so the core
opens no webcam or microphone), `pcsx2_dev9_eth` (`disabled`, so it opens no
network connection; see "Network" above), `pcsx2_dev9_hdd` (`disabled`, so it
creates no hard disk image), `pcsx2_dev9_hdd_size` (`40 GiB`, its default,
which does nothing with no hard disk), `pcsx2_vr_mode` (`disabled`, since the
host presents no stereo views, and stereo would put two pictures side by side
in a frame twice as wide) and `pcsx2_vr_depth` (`100%`, its default, which does
nothing with VR off), whatever `options` says, and leaves them out of
`status.options` ([ps2.md](ps2.md) "What the protocol gains").
`pcsx2_bios` has `restart` `true`: LRPS2 reads it only when it loads a game.

A PS3 game keeps its saves on the console's own hard disk, which parallel-ps3
keeps in `parallel-ps3` in `system`, so the memory card rules above do not
cover it either. The host gives parallel-ps3 fixed values for
`rpcs3_renderer` (`vulkan`: with no Vulkan context from the host the core
draws on a Vulkan device of its own and hands each frame over in memory),
`rpcs3_network_enabled`, `rpcs3_psn_status` and `rpcs3_upnp` (all
`disabled`, so it opens no network connection; see "Network" above),
whatever `options` says, and leaves them out of `status.options`
([ps3.md](ps3.md) "What the protocol gains").

The host knows the `library_name` of the cores it is built with: `SwanStation`
and `SwanStation Debug` for PS1, `ParaLLEl PS2` for PS2, `ParaLLEl PS3` for
PS3. A core that reports
one of them for the other console (for example LRPS2 with `console` `"ps1"`)
ends the game with `errorCode` `core` and `status.core` `null`, before the
host gives it the game or any option. The host does not judge any other name.

The result is `{"epoch":<integer>}`. The epoch identifies this game's frames
in the ring (see [Frame ring](#frame-ring)). It is 1 for the host's first
game and one more for each later game, so it is never reused in a host's
run. A host that has already started 2147483647 games answers `start` with a
`start` error.

After the reply the game loads in the background. `status` shows when the
first frame is ready, or that the game ended with an error. A playlist with
no entry at `initialDisc` ends the game this way, with `errorCode` `disc`.

Errors:

- `busy`, if a game is loaded, running or ended. The launcher calls
  `release` for an ended game before the next `start`.
- `argument`.
- `start`, if this host has already started its last game (see above).

The host replies before it opens the core or the disc, so a reply always comes
within the time limit. A core that cannot be loaded, or that is not a libretro
version 1 core, ends the game with `errorCode` `core`; a disc file that cannot
be opened ends it with `errorCode` `disc`.

### status

No argument. Returns `null` when no game is loaded, or:

```json
{"ready":true,"ended":false,"error":"","errorCode":"","aspect":1.3333333333333333,"hardware":true,
 "resolutionError":"","graphicsPending":false,"progressLabel":null,"progressPercent":null,
 "options":{"swanstation_GPU_ResolutionScale":{"title":"Internal Resolution","values":["1","2","4"],
   "labels":["1x","2x","4x"],"selected":2,"activeValue":"4","restart":false}},
 "discs":{"labels":["Disc 1","Disc 2"],"inserted":0,"insertedDiscPath":"D:\\Games\\PS1\\FF7\\FF7 (Disc 1).cue",
   "playedDiscPath":"D:\\Games\\PS1\\FF7\\FF7 (Disc 1).cue","busy":false,"failed":false}}
```

| Field | Type | Meaning |
| --- | --- | --- |
| `ready` | boolean | The first frame has been published |
| `ended` | boolean | The game has ended (stopped, failed or the core quit); it stays loaded until `release` |
| `error` | string | Why the game ended, in English for logs, or `""` |
| `errorCode` | string | Why the game ended, for the UI to show in the player's language (table below), or `""` |
| `aspect` | number, greater than 0 and at most 10 | The display aspect ratio the core reports; 1.3333333333333333 until it reports one |
| `hardware` | boolean | The core draws with its OpenGL renderer, in a context the host made, not with its own software renderer. The OpenGL implementation itself may run on the CPU (Mesa's or Apple's software renderer on a machine with no GPU driver for it) |
| `resolutionError` | string | Why the last internal resolution could not be used, or `""` |
| `graphicsPending` | boolean | A graphics option is waiting to be applied |
| `progressLabel` | string or null | What is loading right now, while there is something to show |
| `progressPercent` | integer 0 to 100, or null | How far it is, when known |
| `options` | object | Each core option the player can change now, by key |
| `console` | string | Capability `ps2`: `"ps1"` or `"ps2"`, and with `ps3` also `"ps3"`, as the game was started. A host without `ps2` sends none |
| `cardUnreadable` | boolean | Memory card 1's file is there but the host could not read it as a card (for example, it is not the core's card size), so it is left as it is and this game's saves are not written anywhere; the launcher can tell the player so. A launcher treats a status without this field as `false` |
| `core` | object or null | Capability `coreIdentity`: the core the game loaded, or `null` until it is loaded and when it could not be (`errorCode` `core`). It stays once the game has ended. See below |
| `timing` | object or null | Capability `gameTiming`: the frame rate the host paces the game to and the console's region, or `null` until the core has loaded the game and when it did not (a game that ended with `bios`, `disc` or `core` before its first frame). It stays once the game has ended. See below |
| `performance` | object or null | Capability `gamePerformance`: how fast the game ran over its last 5 seconds of play, or `null` before that (at the earliest 5 seconds after its first picture), while it is paused or in lockstep, and once it has ended. See below |
| `gpu` | object or null | Capability `gamePerformance`: the OpenGL context the core draws in, given from the time `hardware` first turns `true` and kept for the rest of the game, while it stops and once it has ended, or `null` before that and for a game that draws in none. See below |
| `discs` | object, optional | Present for multi-disc games |

| `errorCode` | Meaning |
| --- | --- |
| `""` | The game has not ended, or ended without an error (it was stopped) |
| `bios` | No BIOS was found in `system`, the way the core looks for one. A file the core takes as a BIOS but that is damaged shows as `didNotStart` instead. For a PS2 game: LRPS2 found no file it takes as a PS2 BIOS in `pcsx2/bios`, and any other failed load is `core`. For a PS3 game: parallel-ps3 refused to boot the game because no firmware is installed in `parallel-ps3` (`error` "No PS3 firmware is installed.") or because the installed one is older than the game needs ("The installed PS3 firmware is too old for this game."), and any other failed load is `core` |
| `disc` | The disc, or a file it names, could not be read |
| `core` | The core could not be loaded, or failed while loading or running the game |
| `stalled` | The game stopped producing frames (see [Timeouts](#timeouts)) |
| `didNotStart` | The game produced no first frame in time |
| `frameTooLarge` | The game's frame was larger than 8192 × 8192 |
| `other` | Any other cause |
| `hostExited` | Only the launcher's client reports it: the host exited without being asked or sent a protocol error (see [Host failure](#host-failure)) |
| `hostHung` | Only the launcher's client reports it: the host missed one of the launcher's time limits and the launcher closed it (see [Host failure](#host-failure)) |

The host always sends every field above (`discs` only for a multi-disc
game, `core` only with the `coreIdentity` capability, `timing` only with
`gameTiming`, `console` only with `ps2`, `performance` and `gpu` only with
`gamePerformance`), including for a game
that ended before its first frame. The shorter
form in [Host failure](#host-failure) is never sent by a host; only the
launcher's client reports it. A launcher that gets `hostExited` or
`hostHung` from a host treats it as `other`.

`core` has `name` and `version`: the `library_name` and `library_version`
the core gives `retro_get_system_info` when the host loads it, each as it is
when it is printable ASCII (0x20 to 0x7E) of at most 256 bytes, and `""`
otherwise. The host's SwanStation builds report `SwanStation` and
`anyps5-1-<64 lowercase hex digits>`, the core build identity
[netplay.md](netplay.md) "Core build identity" defines: the same on Windows,
Linux and macOS for a core built from the same SwanStation commit, with the
same patches and emulation build options. A Debug build reports another
`name` (`SwanStation Debug`), and a core built without the host's patch
script keeps SwanStation's own `version` (`1.0.0 ` and a git description).
The host's LRPS2 builds report `ParaLLEl PS2` and an identity of the same
form, made from the LRPS2 commit and its patches ([ps2.md](ps2.md) "The
core"); without the host's patch script LRPS2 keeps `v2.0.0-` and its git
revision.
Before a match each launcher compares both strings with its friend's, and
plays online only when both are equal and `version` has the `anyps5-1-`
form; anything else is a different core. The host does not judge the value.
A host without the `coreIdentity` capability sends no `core`; a launcher
plays local games with it as before and does not play online with it
(session `older-host-without-core`, whose host lists only `ps1`). A host
without `gameTiming` sends no `timing`.

`timing` has `fps` and `region`:

- `fps`, a number above 1 and below 1000, is the frames a second the host
  runs the game at when it keeps its own time: on its own, and in
  [lockstep](#lockstep) with `paced`. It is the `timing.fps` of the core's
  newest `retro_system_av_info`, from `retro_get_system_av_info` once the
  game has loaded or from `RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO` after a
  frame, or 60 when that is not above 1 and below 1000. SwanStation gives the
  vertical frequency of the video mode the game has set, about 60 for NTSC
  and 50 for PAL (at 631f0fb on every system: 59.81733322143555 for a
  progressive NTSC mode and 49.74681854248047 for a PAL one), and gives a
  new one when the game changes it (to an interlaced or a progressive
  picture, or to the other standard): the host takes it between two
  frames, also while the game is paused, and the next frame keeps to it.
- `region` is what the core's `retro_get_region` answers at the same times:
  `ntsc` for `RETRO_REGION_NTSC`, `pal` for `RETRO_REGION_PAL`, and `""` for
  any other value. SwanStation answers with the console's region, which
  `swanstation_Console_Region` sets or, by default, the disc decides; NTSC-J
  and NTSC-U are both `ntsc`. The region is the console's and `fps` the
  video mode's, so a game on a PAL console that sets an NTSC mode reports
  `pal` and about 60 (59.271724700927734 at 631f0fb).

Both come from the emulated console, so two players' hosts running the same
disc on the same core build report the same values at the same frame. A
launcher reads them from each `status`; a new `fps` reaches it with the next
one.

`performance` has `speed`, `work` and `seconds`, measured by the host over
the 5 seconds before the `status` call, from the frames the game ran in that
time:

```json
{"speed":0.6273,"work":1.5752,"seconds":5}
```

- `speed` is the frames in which the core handed over a picture (pixels, or
  `RETRO_HW_FRAME_BUFFER_VALID` for a game drawn on the GPU), divided by 5 ×
  `timing.fps`, rounded to 4 decimal places. A game the host keeps up with
  is at 1, give or take a frame or two (about 0.0033 each at 60 frames a
  second) from where the 5 seconds fall and the host's own timing, so a
  launcher judges a few windows, not one. Below that the game itself runs
  slow, sound included: 0.5 is half speed. A frame the core repeats without
  a picture (`NULL`) is not counted, since it is no progress: LRPS2 repeats
  one when its emulation has not reached the frame in time ([ps2.md](ps2.md)
  "What the protocol gains"). A core that repeats unchanged pictures as `NULL`
  while keeping time would show below 1; the host's SwanStation and LRPS2
  hand over a picture every frame while they keep up.
- `work` is the median time one `retro_run` took, divided by a frame's time
  (1 / `timing.fps`), rounded to 4 decimal places. It includes the host's
  work inside the core's video callback: reading a GPU frame back and
  converting the picture. Above 1 the PC cannot keep up with the game at
  these settings. Below 1 the host waits between frames, but how much of
  the rest is headroom depends on the core: SwanStation emulates the frame
  inside `retro_run` (Spyro the Dragon at 1x took 0.06 to 0.10), while
  LRPS2 emulates on threads of its own and its `retro_run` waits for them,
  so its `work` includes that wait (Jak and Daxter at 1x, at full speed,
  took 0.26 to 0.89). `speed`, not `work`, says whether a game keeps up.
  `work` is `null` when no frame ended in those 5 seconds, for example
  while the core is stuck in one.
- `seconds` is 5, the time measured.

[`call-status-performance.json`](../fixtures/v1/messages/call-status-performance.json)
is a status recorded with the real SwanStation and a PS1 game that kept up,
and [`call-status-ps2-performance.json`](../fixtures/v1/messages/call-status-ps2-performance.json)
one recorded with the real LRPS2 and a PS2 game at 8x that did not.

`performance` is `null` until the game has played for 5 seconds since the
last of these: the game showed its first picture (`ready` turned `true`), it
was resumed, the inserted disc changed, a state was saved or loaded, the
core applied an option (`activeValue` took the value chosen) or `timing.fps`
changed. So it is `null` while `ready` is `false`, however long a game takes
to show its first picture (a PS2 boot or a first shader compile can take
more than 5 seconds), the 5 seconds never mix two settings, and a launcher
that changes one waits 5 seconds for the result. Every `status` call measures again; two calls 5
seconds apart measure frames that do not overlap. `performance` is also
`null` while the game is paused, while it is in [lockstep](#lockstep) (which
runs the frames the launcher's steps ask for), once it has ended, and while
`timing` is `null`. It says how the game ran on this PC; it does not say why
(the GPU, the CPU, another program or the core).

`gpu` has `renderer`, `vendor` and `maxTexture`, from the OpenGL context the
host made for the core. It is given from the time `hardware` first turns
`true`, never before, and kept for the rest of the game: while it stops,
after `hardware` turns `false` again as the host takes the context away, and
once it has ended. Once a game's `status` has given `gpu`, it is never
`null` again for that game:

```json
{"renderer":"NVIDIA GeForce RTX 4080 SUPER/PCIe/SSE2","vendor":"NVIDIA Corporation","maxTexture":32768}
```

`renderer` and `vendor` are `GL_RENDERER` and `GL_VENDOR` as the driver gives
them, as valid UTF-8 of at most 256 bytes, or `"?"` when it gives none, and
`maxTexture` is `GL_MAX_TEXTURE_SIZE`. They name the GPU and driver that
really draw the game, which can differ from the one a launcher sees on a
PC with two. Two GPUs of the same model give the same strings, and a new
driver may change them.

Each option has `title` (string), `values` (array of strings), `labels`
(array of strings, the same length as `values`), `selected` (index into
`values` of the value chosen, which may still be pending), `activeValue` (the
value the host gives the core now; a core's own per-game compatibility
settings can still override it) and `restart` (true when a change only takes
effect when the game is started again; until then the host keeps giving the
core the value the game started with).

For the internal resolution (`swanstation_GPU_ResolutionScale`), while
`hardware` is `true`, `values` lists only the whole-number scales whose
largest frame the host can pass on (at most 8192 × 8192 and no larger than
the OpenGL context can draw), and any value that is not a whole number. A saved value
larger than those starts the game at the largest one listed, and
`resolutionError` says why until the player chooses another value. Without
an OpenGL context, or when not even the smallest scale fits, every value is listed; a
frame larger than 8192 × 8192 then ends the game with `frameTooLarge`.

With the capability `ps2ResolutionLimits`, a PS2 game's internal resolution
(`pcsx2_upscale_multiplier`, whose values are written `<n>x`, alone or
followed by a space and a label, as in `"1x (Native)"`) is limited the same
way, with the differences that follow from LRPS2 applying it only when the
game loads (`restart` is `true`):

- The host judges it at `start`, before the game loads, in the OpenGL context
  it then makes for the game. When it can make one, `values` lists only the
  scales whose largest frame fits, as above, and whose GS targets (1280 × 1280
  pixels times the scale) fit the context's largest texture, 1x always
  counting as fitting it (upstream PCSX2's rule), from then on,
  also when the game later fails to load. When not even the smallest scale
  fits, every value is listed and the check below ends the game.
- A saved value larger than those starts the game at the largest one listed:
  `selected` and `activeValue` are that value, and `resolutionError` says why
  until the player chooses another. `activeValue` stays the value the game
  started with; a value chosen while the game runs is used at the next start.
- A game whose core then reports a larger frame than that value allows ends
  before its first frame, with `errorCode` `other` and `resolutionError`
  saying why.
- The frame is judged at one picture's width: the host keeps `pcsx2_vr_mode`,
  whose stereo would double it, at `disabled` (see `start` above).

`discs` has `labels` (array of at most 128 strings, the discs `changeDisc`
reaches), `inserted` (index of the inserted disc, or null while the tray is
open or when the core has inserted a disc past the 128th), `insertedDiscPath`
(string or null), `playedDiscPath` (the inserted disc's path once the game has
run with it, otherwise `""`), `busy` (a disc change is in progress) and
`failed` (the last change failed).

Text the host takes from the core (option keys, titles and labels, disc labels
and paths, `error`) can hold bytes that are not UTF-8: SwanStation labels a
playlist's discs with the file names in the `.m3u`, which may be saved in
Latin-1. The host sends each such byte sequence as U+FFFD, one for each
maximal subpart as Unicode describes, so a status reply is always valid UTF-8.
A disc path cleaned this way is for showing; it may not name a file. Option
keys are compared after this cleaning: `options` lists two keys that become
the same once, with the core's first definition, and `option` and
`start.options` take the key as `status` sends it.

### pause

Argument: `true` to pause, `false` to resume. Returns `null`. Audio stops
while paused.

### connectedPorts

Argument: an integer, 1 or 2. This is how many controller ports have a
controller in, counting from port 1. With 1, port 2 has no controller
(`RETRO_DEVICE_NONE`), so a game offers a second player only once one has
joined. A game starts with 1. The core is told between frames. Returns `true`
when the count was taken, and `false` when the game has ended or is in
lockstep, where each `step` carries the count.

### changeDisc

Argument: an integer from 0 to 127, the index into `discs.labels`. It opens
the tray, inserts that disc and closes the tray, between frames. It returns
`true` when the change has started, and `discs.busy` then shows its progress.
It returns `false` for a game with one disc, for an index past the last
disc, while another change is in progress, when the game has ended, or while
it is in lockstep.

### option

Argument: `{"key":<string>,"value":<string>}`. Sets a core option that
`status` lists. Returns `true` when the value is one of the option's `values`
and was accepted (it may be pending, see `graphicsPending` and `restart`), and
`false` otherwise, and always while the game is in lockstep: every player's
console must keep the options it started with.

### volume

Argument: `{"level":<number 0 to 1>,"muted":<boolean>}`. Sets the host's
output volume, for this and every later game, until the host exits. A new
host starts at `{"level":1,"muted":false}`, and the launcher sends the
player's volume after every `welcome` (see [welcome](#welcome)). Returns
`null`. This method works whether or not a game is loaded.

### stop

No argument. Asks the game to end. The host writes the memory cards and
unloads the core, then `status` shows `ended: true`. Returns `null` at once.
The game MUST end within 5 seconds of the call.

### release

No argument. Forgets an ended game, so `status` returns `null` and a new
`start` can follow. It does nothing while the game is still running. Returns
`null`.

A game that ended by a [game limit](#timeouts) may have left its core stuck
inside `retro_run`, where the host cannot unload it. Then the host sends the
reply to `release` and exits. No game is loaded at that point, so the
launcher does not show an error, and it starts a new host for the next game.

### saveState and loadState

Capability `saveStates`. `saveState` saves the running game's state to a
file, and `loadState` loads one back, so a player can return to that moment
later, also after the host has exited. These states are for one player on one
machine; nothing here decides how an online match would start from a state.

Argument: `{"slot":<integer 0 to 7>}` or `{"path":<path>}`, not both.

- **A slot** is the file `<disc's name without its extension>.<slot>.state`
  in `start.states`, so a game has 8 slots, which the launcher shows as it
  likes. A new save in a slot replaces the state it held.
- **A path** names any other `.state` file directly in `start.states`, for
  example one the launcher saves when the player quits, to resume from later
  (as RetroArch's auto save state and DuckStation's resume state do).

The host reads and writes no other file for these methods. A game started
without `start.states`, and a `path` that is not a `.state` file directly in
that folder (compared as written, not in a folder under it), are `argument`
errors. So is any call while the game is in [lockstep](#lockstep), or in a
game started with `start.lockstep`, even after it left lockstep: such a game
plays on the host's empty memory card, not the player's, and its state would
carry that card into the player's game. On Windows a file name that Windows
would not keep as written is an `argument` error too: one with a `:` (which
names a stream of another file), another character Windows forbids in a
name, or a trailing dot or space, and a device name such as `NUL.state` or
`com1.0.state`, also when it is a slot of a disc named so.

Both run on the game's thread between two frames, also while the game is
paused, and the host replies once the work is done. A state loaded while the
game is paused shows with the next frame, once it is resumed. Both return
`{"bytes":<integer>,"micros":<integer>}`: the state file's size in bytes, and
how long the host took, in microseconds. Both return `false` when no game is
loaded, when it has not published its first frame (`status.ready`), when it
has ended, or when the game's thread did not get to the call in time: within
4 seconds of a `saveState`, and within 3.5 seconds of a `loadState`. Each
call ends, file included, within 4.5 seconds, inside the 5-second reply
limit:

- A save whose file is not written by then is a `fileError`. A save that
  late is not put in place, unless it had already reached its rename, so the
  file holds the old state or the new one, whole.
- A load reads and checks its file within 3 seconds of the call. A file not
  read by then is a `fileError`, and the game is not touched.
- The game's thread gives the core a load (`retro_unserialize`) only within
  3.5 seconds of the call, so the core has at least 1 second to finish it. A
  load not given to the core by then returns `false` with the game
  untouched. A load that the core began but did
  not finish within 4.5 seconds of the call ends the game with `errorCode`
  `other`, and the reply is `false`. The stock cores load a state in well
  under that second (about 30 ms for a PS1 state and 90 ms for a PS2 one on
  a desktop), so this ending is for a core that hangs or a machine that
  barely runs.
- Until a late write or read has finished, every `saveState` and
  `loadState` is a `fileError` at once.

The 4.5 seconds count from when the host reads the call, and a call queued
behind a slow one waits for it. So a launcher MUST NOT send another call
after `saveState` or `loadState` until that reply has come; otherwise the
second reply could come more than 5 seconds after its call was sent. Pings go
on as usual; one sent meanwhile is answered right after the reply.

`saveState` takes the core's state (`retro_serialize_size`, then
`retro_serialize`, with `RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT` answering
`RETRO_SAVESTATE_CONTEXT_NORMAL`) and writes the file as memory cards are
written: to a file beside it, flushed to the disk, then renamed over it, so a
crash or power cut leaves the old state or the new one. It creates
`start.states` if needed. A save that the file cannot hold (a core state
larger than 1 GiB, or a core name or build identity longer than 65535 bytes)
is `coreRefused`, and nothing is written. `loadState` reads the file, checks
its header and checksum, and gives the core's state to `retro_unserialize`.

These error codes are added to those of [call and reply](#call-and-reply):

| Code | Meaning |
| --- | --- |
| `noState` | `loadState`: there is no file there |
| `badState` | `loadState`: the file is not a state file of a version this host reads, its header does not match its size, its checksum does not match its bytes, or its core state is larger than the running core's `retro_serialize_size`. The host does not read a file whose size is larger than the largest state file can be, and reads no further than that in one that grows as it is read |
| `otherGame` | `loadState`: the state was saved from another game: the console or the disc's name differs |
| `otherCore` | `loadState`: the state was saved by another core or core build: the core's name or build identity differs from this game's `status.core` (capability `coreIdentity`). A host release that moves to another core commit or patch set refuses the states of the one before, rather than giving the core data it may misread |
| `coreRefused` | The core gave no state or one the file cannot hold (`saveState`), or refused the one in the file (`loadState`). The game runs on as the core leaves it |
| `fileError` | The file could not be written or read, or not within the time above |

The file is the header below, then the core's state. Integers are
little-endian.

| Offset | Size | Value |
| --- | --- | --- |
| 0 | 8 | The bytes `AP5STATE` |
| 8 | 4 | 1, the file's version |
| 12 | 4 | The header's size in bytes, H |
| 16 | 8 | The size of the core's state, as `retro_serialize_size` gave it: 1 to 1073741824 |
| 24 | 8 | How many bytes of it the file stores, S: the state up to its last byte that is not zero. The rest is zeros and is not stored |
| 32 | 4 | The console: 1 for PS1, 2 for PS2 |
| 36 | 4 | 0 |
| 40 | 8 | The checksum: 64-bit FNV-1a (offset basis 14695981039346656037, prime 1099511628211) over every byte of the file, these 8 taken as zeros |
| 48 | H - 48 | Three strings, each a 2-byte length and then that many bytes of UTF-8: the core's name and build identity, as `status.core` gives them, and the disc's name without its extension (the `.m3u`'s for a playlist) |

The file is exactly H + S bytes long. The checksum turns a file damaged on
the disk or half copied, for example by a folder synced to the cloud, into
`badState` rather than a state the core loads: damage inside the game's
memory or the memory card would not make the core refuse it. A load gives
the core its state at its saved size, the bytes after S as zeros, and only
when that size is not larger than the running core's
`retro_serialize_size`, so a junk header never makes the host allocate more
than the core uses. The disc is known by its name, not by
a hash of its contents: hashing a PS2 disc of several GiB would make every
load slow, and the launcher keeps a game's states by that name anyway.

**The memory card.** A PS1 state holds memory card 1, since SwanStation
saves its cards in its states. Loading a state puts the card back as it was
when the state was saved, and the host writes that card to `saves` at its
next check, as it writes any change. A game saved to the card after the state
was saved is then lost, as with RetroArch's default. SwanStation's
`Pad::DoStateMemcard` has the start of DuckStation's code that keeps the card
the player has when the two differ, but never takes that path, and libretro
gives a frontend no way to take a card out and put it back so a game reads it
again. A load that ended the game with `other` (above) may still have
replaced card 1: the core finishes the load after the reply, and the host
writes the card when the game ends. A launcher that sees that ending after a
`loadState` should tell the player that the memory card may now be the
state's. A PS2 state does not hold the memory card: LRPS2 keeps its card file
as it is. LRPS2 at c0d39a5 also ejects the cards for 60 ticks after a load
when a card's CRC differs from the one in the state (`sio2Freeze` in
`pcsx2/Sio.c`, with `McdEnableEjection` on by default), so the game reads
the card again rather than trusting what the state remembered of it.

**Keeping states.** A host release that changes a core (another commit or
patch set) changes `status.core`, so every state saved before it is
`otherCore`. That is intended. Release notes, and the launcher when a load
gives `otherCore`, should tell players that their states from before stopped
loading and why. A PS1 state also holds the disc image's absolute path,
which SwanStation's `retro_serialize` adds (`libretro_host_interface.cpp` at
631f0fb), so a state file carries the player's folder names. That is fine on
one machine, and worth knowing if states ever leave it.

## Lockstep

Capability `ps1Lockstep`, for PS1 games only: a PS2 game cannot enter
lockstep. A game in lockstep runs one frame for each `step` the launcher
sends, with exactly the input in it, and runs no frame without one. Each
sends a [`sync`](#sync) with hashes of what the frame left behind, so the
launchers can compare them. The host opens no socket ("Network" above); how
a match would use lockstep, and what would carry it between players, is part
of [netplay.md](netplay.md)'s proposal.

Two hosts that start a game with `start.lockstep` stay alike frame for frame
when everything that reaches the console is the same on both. The launchers
must see that both have the same:

- core: `status.core` (capability `coreIdentity`);
- BIOS file;
- `start.options` and `initialDisc`;
- disc image file, byte for byte. The same game is not enough: a `.chd`
  and a `.cue` and `.bin` of the same disc, or two rips of it, need not read
  alike;
- `step` for each frame.

The host decides the memory card itself, as below.

**The memory card.** Most PS1 games read the memory card at boot, so it is
an input too. A game started with `start.lockstep` does not load card 1 from
`saves`, and never writes card 1 there, not even after it leaves lockstep:
it keeps the card the core makes when the frontend gives it none, in memory
only, and drops it when the game ends. For SwanStation, whose card options
the host keeps at their defaults, that is an empty, formatted 128 KiB card 1
and no card 2, so it is the same byte for byte on two hosts with the same
`status.core`. A player's own card therefore never reaches a match, and a
match never writes over it; what a game saves during a match is not kept.
`status.cardUnreadable` is `false`. A game that enters lockstep through the
`lockstep` method keeps the card it has, the player's own, and keeps writing
it to `saves` as before.

Lockstep frames count up from 0, from the moment the game enters lockstep
(`start.lockstep`, or the `lockstep` method on a running game), and are
integers from 0 to 4294967295. Every frame of a game in lockstep is a frame
run for a step, so:

- `input` messages are kept, as always, but reach the core only after the
  game leaves lockstep;
- `connectedPorts`, `changeDisc` and `option` return `false`, and
  `saveState` and `loadState` are `argument` errors, also in a game started
  with `start.lockstep` after it has left lockstep
  ([saveState and loadState](#savestate-and-loadstate));
- `pause` still works. A paused game takes steps but runs none until it is
  resumed. Since at most 600 steps wait, a launcher stops sending steps
  while its game is paused;
- time spent waiting for the next step does not count toward the stall and
  first-frame [game limits](#timeouts), just as time paused does not.

### lockstep

Argument: `{"check":<integer 1 to 3600>,"paced":<boolean, optional>,
"hashes":<array, optional>}`, or `false`.

- With an object, the game enters lockstep, or, when it already is in
  lockstep, keeps its frame count and takes the new settings. `check` is how
  often a `sync` is sent: after every frame whose number is a multiple of it.
  `paced` (default `true`) keeps the game to its core's frame rate
  (`status.timing.fps`, capability `gameTiming`) even when steps queue up;
  `false` runs queued steps as fast as the machine can, as a player catching
  up does. `hashes` (default `["ram","video","state"]`) names the hashes a
  `sync` carries: one to three of `"ram"`, `"video"` and `"state"`, each at
  most once; any other value is an `argument` error. The change takes effect
  between two frames: the
  host waits for the frame being run to end before it replies. Returns
  `{"frame":<integer>}`, the frame the next `step` is for, which is 0 when the
  game has just entered lockstep. Returns `false` for a PS2 game, when the
  game has ended, or when the frame being run did not end within 4 seconds.
- With `false`, the game leaves lockstep and drops the steps it has not run.
  It then runs on its own, with the input of the last `input` messages, and
  with as many connected ports as the last step it ran had. It too takes
  effect between two frames. Returns `true`, or `false` when the game has
  ended or the frame being run did not end within 4 seconds.

`start.lockstep` takes the same object.

### step

```json
{"type":"step","frame":120,"ports":[{"buttons":1,"leftX":-32768,"leftY":0,"rightX":0,"rightY":0},
 {"buttons":0,"leftX":0,"leftY":0,"rightX":0,"rightY":0}]}
```

The input of one lockstep frame. It has no reply.

| Field | Type | Meaning |
| --- | --- | --- |
| `frame` | integer, 0 to 4294967295 | The lockstep frame this is for |
| `ports` | array of 1 or 2 objects | One per connected controller port, from port 1. Each has the fields of [`input`](#input) other than `type` and `port`. The number of entries is the number of connected ports for this frame, as [`connectedPorts`](#connectedports) would set it |

Steps come in frame order with no gaps: the first is for the frame the
`lockstep` reply named (0 for a game started with `start.lockstep`), and each
next one for the frame after. At most 600 steps wait to be run. A `step`
sent while no game is loaded, while the game is not in lockstep, for any
other frame, or as the 601st waiting, is a protocol error. A `step` for a
game that has ended is ignored.

### sync

```json
{"type":"sync","frame":120,"ram":"8f67e12ab88b0626","video":"2a2019e82fedaa1a","state":"edcd2ac6e2993c68"}
```

Sent after each lockstep frame whose number is a multiple of `check`, in
frame order. Each hash is the 64-bit FNV-1a hash of some bytes, as 16
lowercase hexadecimal digits, or `null` when the core cannot give them or
`hashes` left it out:

| Field | The hash of |
| --- | --- |
| `ram` | The console's main RAM (`RETRO_MEMORY_SYSTEM_RAM`) after the frame |
| `video` | The last picture published by this frame or an earlier one: its width and height as two 32-bit little-endian integers, then the red, green and blue bytes of each pixel, top row first, whichever pixel format the ring has. `null` before the first picture |
| `state` | The core's `retro_serialize` data after the frame, in a buffer of `retro_serialize_size` bytes that starts zeroed. The host tells the core the state is for netplay (`RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT` answers `RETRO_SAVESTATE_CONTEXT_ROLLBACK_NETPLAY`) while it serializes it, and `RETRO_SAVESTATE_CONTEXT_NORMAL` at any other time |

Two hosts that ran the same steps from the same start have the same `ram`,
as long as the game reads no VRAM back while the two draw with different
renderers ([netplay.md](netplay.md) "Lockstep first, rollback after").
`video` can be the same on two machines only when both report the same
`status.hardware`: SwanStation's OpenGL and software renderers draw
different pictures from the same frames, and GPUs may round differently, so
it is the same everywhere only when both draw in software. A launcher
would therefore treat a `ram` difference as a desync and compare `video`
only between hosts with the same `hardware`. `state` also differs when the
core keeps something of the machine in it: SwanStation's state names the disc's path, so two players'
`state` match only when both keep the disc at the same path
([netplay.md](netplay.md) "Lockstep first, rollback after").

**The cost of a check.** The hashes are made on the game's thread, after the
frame and before the next one, so they take time from it. `ram` reads 2 MiB.
`video` reads the picture once. `state` serializes the whole console first,
and with the OpenGL renderer SwanStation's `GPU::DoState` then reads all of
VRAM back from the GPU, so it costs the most; on a slow PC a check with all
three can take a large share of a 16.7 ms frame. A desync seldom goes away,
so a launcher need not check every frame: a `check` of 30 finds one within
half a second, and `hashes` `["ram"]`, the one hash that must match on
every machine, spares the state. A `check` of 1 with every hash is for
tests.

## Frame ring

The ring is one block of shared memory: a 4096-byte header, then 3 slots of
`slotBytes` bytes. All integers are little-endian. Every platform AnyPS5 runs
on is little-endian.

| Offset | Size | Field | Value |
| --- | --- | --- | --- |
| 0 | 4 | `magic` | `0x46523541` (the bytes `A5RF`) |
| 4 | 4 | `version` | 1 |
| 8 | 4 | `slotCount` | 3 |
| 12 | 4 | `headerBytes` | 4096 |
| 16 | 8 | `slotBytes` | A multiple of 4, from 4 to 268,435,456 |
| 24 | 4 | `latest` | Index of the newest frame's slot, or `0xFFFFFFFF` for none |
| 28 | 4 | `reading` | Index of the slot the launcher is reading, or `0xFFFFFFFF` |
| 32 | 4 | `pixelFormat` | 1 = `rgba8`, 2 = `bgra8`; as agreed in `welcome` |
| 36 | 4 | reserved | 0 |
| 40 + 24 × *i* | 4 | slot *i* `width` | 1 to 8192 |
| 44 + 24 × *i* | 4 | slot *i* `height` | 1 to 8192 |
| 48 + 24 × *i* | 4 | slot *i* `visible` | 1 when the frame has any pixel that is not black, else 0 |
| 52 + 24 × *i* | 4 | slot *i* `epoch` | The `epoch` of the game this frame belongs to |
| 56 + 24 × *i* | 8 | slot *i* `sequence` | Counts frames up from 1, over the host's whole run |
| 112 | 3984 | reserved | 0 |
| 4096 + *i* × `slotBytes` | `slotBytes` | slot *i* pixels | `height` rows of `width` × 4 bytes, no padding, top row first |

The ring is never larger than 4096 + 3 × 268,435,456 = 805,310,464 bytes.
A game whose frame would be wider or taller than 8192 pixels ends with
`errorCode` `frameTooLarge` instead of being drawn.

`latest` and `reading` are 4-byte aligned and accessed with sequentially
consistent atomic operations. The other header fields are plain memory. They
are ordered by the atomics, which works because each slot has one writer and
one reader at a time.

**Host (writer).** It picks a slot that is neither `latest` nor `reading`.
There is always one, because there are three slots. It writes the pixels and
the slot's fields, then stores the slot's index in `latest`. The host never
waits. Starting or releasing a game sets `latest` to none before the reply.

**Launcher (reader).** To read a frame:

1. It loads `latest` once. If that is `0xFFFFFFFF` there is no frame, and
   the launcher keeps showing what it showed before. Any value other than 0,
   1, 2 or none is a protocol error.
2. It stores the value in `reading` and loads `latest` again. If the two
   loads agree, the slot is pinned. If they still disagree after three
   tries, it skips this draw and tries again on the next one.
3. It loads the pinned slot's `width`, `height` and `epoch` once each, into
   its own copies, and checks those copies. From here on it uses only them.
4. It draws the frame only when its copy of `epoch` is the one `start`
   returned for the current game. A frame of an earlier game is skipped, and
   is not an error.

A pinned slot is never written. The launcher holds one pin at a time, until
its next read. It never reads `reading` back, and it never trusts any other
header field after the ring's arrival. A host that writes into a pinned slot
anyway can only spoil the picture: every offset and length the launcher uses
comes from its own checked copies.

### Checks the launcher makes

A failed check, or a failed `DuplicateHandle`, `MapViewOfFile` or `mmap`, is
a protocol error.

**When a ring arrives**, before using it, in this order:

1. **The memory.**
   - Windows: `DuplicateHandle` with `FILE_MAP_READ | FILE_MAP_WRITE` as the
     access (not `DUPLICATE_SAME_ACCESS`); `MapViewOfFile` of exactly `bytes`
     bytes; and `VirtualQuery` on the view shows `MEM_COMMIT` and a region of
     at least `bytes` bytes. A section made with `SEC_RESERVE` fails this
     check.
   - Linux: `fstat` gives exactly `bytes`, and `F_GET_SEALS` includes
     `F_SEAL_SHRINK` and `F_SEAL_SEAL`. Then `mmap` of `bytes` bytes.
   - macOS: `fcntl(fd, F_GETFL)` shows `O_RDWR`; `fstat` gives at least
     `bytes` and less than `bytes` plus one page (macOS rounds a shared memory
     object up to whole pages); and `ftruncate(fd, bytes)` fails. A POSIX
     shared memory object on macOS takes only its first `ftruncate` and
     refuses every later one. A writable regular file would accept the call,
     so this shows the object's size cannot change. Then `mmap` of `bytes`
     bytes.
2. **The header**, each field loaded once into the launcher's own copy:
   - `magic`, `version`, `slotCount`, `headerBytes` and `pixelFormat` have
     the values above;
   - `slotBytes` is a multiple of 4 from 4 to 268,435,456. Only then does
     the launcher compute `4096 + 3 × slotBytes`, in 64 bits, and check that
     it equals `bytes`.
3. **Growth.** When there is a current ring, the new `slotBytes` is larger
   than the current one, and at least twice it or 268,435,456, whichever is
   smaller. So a host can send at most 27 rings, and a ring at the limit is
   the last.

The launcher keeps its copies of `slotBytes` and `bytes` and never reads the
header's geometry again.

**For each frame**, on its copies of the pinned slot's fields: `width` and
`height` are 1 to 8192, and `width × height × 4` is at most the kept
`slotBytes`. This is computed in 64 bits; it cannot overflow with those
limits.

### Memory objects

| OS | Created with | Notes |
| --- | --- | --- |
| Windows | `CreateFileMappingW(INVALID_HANDLE_VALUE, …, PAGE_READWRITE \| SEC_COMMIT, …)`, unnamed | A section never shrinks |
| Linux | `memfd_create(…, MFD_CLOEXEC \| MFD_ALLOW_SEALING)`, `ftruncate`, then `F_ADD_SEALS` with `F_SEAL_SHRINK \| F_SEAL_GROW \| F_SEAL_SEAL` | Sealing stops a truncate that would give the launcher `SIGBUS` |
| macOS | `shm_open(name, O_RDWR \| O_CREAT \| O_EXCL, 0600)` with a random name of at most 30 characters, such as `/a5r-` and 12 random letters; `shm_unlink` at once; one `ftruncate` to the ring's size | The size is fixed after that `ftruncate`; the launcher checks it as above, and the host's macOS CI tests it |

A ring only grows. When a frame needs more room, the host makes a new ring,
sends `ring`, and publishes into the new one. The new `slotBytes` is the
larger of twice the old one and what the frame needs, capped at the limit,
which is what the launcher's [growth check](#checks-the-launcher-makes)
expects. The host keeps every ring it has announced until it exits, so on
Windows the launcher can always still duplicate the handle.

Both sides map the whole ring for reading and writing, shared:
`MapViewOfFile(…, FILE_MAP_READ | FILE_MAP_WRITE, …)` on Windows, and
`mmap(…, PROT_READ | PROT_WRITE, MAP_SHARED, …)` elsewhere. The launcher
unmaps the old ring once it holds no pin in it, so it maps at most two rings
at a time.

A zero-copy GPU path (a D3D11 shared texture, a dmabuf) may be added later
as another capability. The macOS mechanism for it (IOSurface) is undecided.

## Timeouts

**Process limits.** Missing one is a [host failure](#host-failure). A host
that misses its own limit ends its process at once.

| What | Limit |
| --- | --- |
| `welcome` or `unsupported` after the host starts | launcher: 10 s |
| A `reply` to a call | launcher: 5 s after the call |
| A `pong` to a ping | launcher: 5 s after the ping |
| A write on the control stream finishes | launcher and host: 5 s |
| The host exits after `shutdown` | host: 10 s; the launcher kills it at 15 s |
| The host exits after end-of-stream or the launcher's exit | host: 10 s |
| A game ends after `stop` | host: 5 s; the launcher kills the host at 10 s |

**Game limits.** These end only the game. The host keeps running, and
`status` shows `ended: true` with the `error` and `errorCode` given. Time
paused, and time a game in [lockstep](#lockstep) waits for its next step, is
not counted.

| What | Limit | `error` | `errorCode` |
| --- | --- | --- | --- |
| A running game's core produces no frame after its first one | 10 s | "The emulator stopped responding." | `stalled` |
| A game publishes its first frame after `start` | 60 s; 10 minutes for a PS3 game, whose first start installs the firmware and compiles the game's code before it draws ([ps3.md](ps3.md) "Starting a game") | "The game did not start." | `didNotStart` |

A frame here is a call of the core's video callback. A duplicate frame
(libretro passes no pixels because nothing changed) counts as a frame, though
the host publishes nothing new for it.

The launcher MUST NOT read, write or wait on the control stream, or wait for
the host to exit, on its UI thread or raster thread.

## Host failure

The host has failed if it exits without being asked, sends a protocol error,
or misses a launcher limit. The launcher then kills it if it is still
running. If a game was loaded:

- the launcher's client reports `status` as `{"ready":false,"ended":true,
  "error":"The emulator closed unexpectedly.","errorCode":"hostExited"}`, or
  with `"error":"The emulator stopped responding and was closed."` and
  `"errorCode":"hostHung"` after a missed limit. `pause`, `stop`, `release`
  and `volume` report `null`; `connectedPorts`, `changeDisc`, `option`,
  `saveState` and `loadState` report `false`. This lasts until the UI calls `release`.
- The UI shows the error and goes back to the library the same way it does
  for any game that has ended. The next game starts a new host.

A launcher that gets `unsupported`, or a `welcome` with a version or pixel
format it did not offer, shows its own message. That message says the
emulator needs updating, and is not the crash message.

## Fixtures

[`fixtures/v1`](../fixtures/v1) is the test data for both conformance tests:
a fake launcher that tests a host, and a fake host that tests a launcher.
Every file is one JSON object with a `description`.

**Paths.** A string `${name}` stands for a real file or directory that the
test provides on its own system:

- `${core}`: SwanStation;
- `${disc}`: a one-disc game;
- `${playlist}`: an `.m3u` of two discs, `${disc1}` and `${disc2}`;
- `${system}`, `${saves}` and `${states}`: directories.

**`messages/`** has one file per message and per method:

- `from` is `launcher` or `host`, and `message` is the message as sent;
- a call has its `reply`, and a ping has its `pong`;
- `os` is `windows` or `posix` when the message exists only on those systems;
- `anyValueFor` lists fields whose value differs between real runs, such as
  `pid`. A test checks only that those fields are present and have the right
  type. A name with a dot, such as `error.message`, names a field inside an
  object;
- `invalid` names the rule a message breaks on purpose, such as a call with
  an argument out of range, and the reply is the host's answer to it.

**`sessions/`** has whole conversations:

- `tests` lists the sides the session tests, `host` and/or `launcher`. For
  each, a fake plays the other side.
- `os`, when present, is `windows`, `posix`, `linux` or `macos`: the session
  runs only there.
- Steps from the fake are sent as written. Steps from the side under test are
  what it must send. A fake host's `welcome` carries its real process id.
- The side under test may also send `ping`, `pong` and `input` at any time.
  A test ignores those unless a step names them. A host under test also
  sends `frame` (one per published frame) and `rumble` (as its core asks),
  so a test ignores those too unless the next step names one.
- When the host is under test, a `ring` step's `header` is checked only for
  `magic`, `version`, `slotCount`, `headerBytes`, `slotBytes` and
  `pixelFormat`. The host keeps publishing, so by the time a test reads the
  ring, the other fields have moved on. At each `frame` step the test checks
  the slot named by `latest`, as the [launcher's checks](#checks-the-launcher-makes)
  do.
- A host under test runs whatever core the test provides as `${core}`. The
  host repository's CI uses a small test core, not SwanStation. So a status
  reply that a host is tested on lists the fields that depend on the core
  (`result.options`, `result.hardware`, `result.aspect`) in `anyValueFor`.
- `steps` run in order. Each step is one of:

| Step | Meaning |
| --- | --- |
| `{"from":…,"message":{…}}` | That side sends the message. Optional additions: `anyValueFor`; `descriptors` (how many descriptors are attached: 0 by default, 1 for `ring`); on a fake host's `welcome`, `"wrongPid":true` (it sends a process id other than its own); and, on a fake host's `frame`, `publish`: `{"latest":<index>,"slot":{…}}`, which the fake writes into the current ring (the slot's fields, then `latest`, as the [host](#frame-ring) does) before it sends the `frame`. Without `publish`, a `frame` announces what the ring's `header` already holds |
| `{"from":…,"message":{…},"ring":{…}}` | A `ring` message. `ring` describes the shared memory: `memoryBytes` (the size of the memory: the fake gives it `bytes` with `ftruncate` or `CreateFileMappingW`, and in a `macos` session it may be the size macOS reports after rounding up to a whole 16 KiB page), `sealed` (whether the Linux seals are present; used only on Linux) and `header` (every header field named as in the [table](#frame-ring), with `slots` as an array of three objects). On Windows the fake host adds `handle` and sends no descriptor |
| `{"from":…,"bytes":"<hex>"}` | That side writes these raw bytes on the stream |
| `{"pollWithin":<seconds>}` | The launcher side repeats the call before this step, with a new `id` each time, until the reply matches the next step. This may take up to that many seconds |
| `{"hostExits":<code>}` | The host process ends with that exit code |
| `{"silence":<seconds>}` | The fake sends nothing for that long, and answers nothing, pings included |
| `{"wait":<seconds>,"status":<result>}` | The fake host sends nothing of its own for that long, but answers each ping, and each `status` call with that result. The launcher under test sends no other call during it |
| `{"launcherKillsHost":true}` | The launcher ends the host |
| `{"launcherDraws":<boolean>}` | Whether the launcher's client hands the frame announced by the last `frame` to its renderer: true exactly when that frame's `epoch` is the current game's |
| `{"launcherReports":{"method":…,"result":…}}` | What the launcher's client gives its UI for that method from then on |

A step with `"invalid":"<rule>"` breaks the named rule on purpose. The fixture
checker reports that rule for the step, and fails if the step breaks no rule
or a different one.

`outcome` is where the side under test ends up:

| Outcome | Meaning |
| --- | --- |
| `clean` | Everything is answered and the host exits with code 0 |
| `protocolError` | The side under test ends the connection as [Protocol errors](#protocol-errors) says: a host exits; a launcher kills the host |
| `unsupported` | The launcher reports the version or pixel format mismatch, not a crash |
| `hostFailure` | The launcher handles a [host failure](#host-failure) |

[`tools/check_fixtures.py`](../tools/check_fixtures.py) checks every message
in the fixtures against the fields, types, ranges and order in this document.
In a session, every `status` the host sends has the fields of the
capabilities its `welcome` listed: `core` with `coreIdentity`, `timing`
with `gameTiming`, `console` with `ps2`, and `performance` and `gpu` with
`gamePerformance`. A launcher sends `start.states`,
`saveState` and `loadState` only to a host that listed `saveStates`, and
`start.lockstep`, `lockstep` and `step` only to one that listed `ps1Lockstep`; each `step`
is for the next lockstep frame, counting from 0 after `start.lockstep` or
from the frame a `lockstep` reply named; and each `sync` follows the step for
its frame, in frame order, for a frame that is a multiple of `check`.
