# SPDX-License-Identifier: GPL-2.0-or-later
# SPDX-FileCopyrightText: 2026 AnyPS5 Desktop contributors

"""Runs the real parallel-ps3 core through the host as a PS3 game (capability ps3, docs/ps3.md) with
no firmware, since parallel-ps3 boots nothing without the player's own PS3UPDAT.PUP installed
(docs/ps3.md "The firmware": Sony's firmware may not be used here). It checks that the host lists
ps3, loads the core, reports its name in status.core, with --expect-core-commit the parallel-ps3
commit it was built from in its version (and writes it with --core-identity-out so CI can compare
systems), and ends the game with errorCode bios when the system directory holds no
firmware, with status.timing null; that status.options leaves out every option the host fixes for
parallel-ps3; that the core loads again for four later games, each released and unloaded in
turn; and that the host exits cleanly.

The game is a small PS3 program in an ELF file this test writes itself (a branch to itself at its
entry point); parallel-ps3 refuses it for the missing firmware once it has read it as a PS3
executable, so it only has to be a well-formed one."""

import argparse
import json
import shutil
import struct
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import conformance as c  # noqa: E402

parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument('--host', required=True)
parser.add_argument('--core', required=True, help='parallel-ps3 (parallel_ps3_libretro)')
parser.add_argument('--log', required=True)
parser.add_argument('--core-identity-out', help='Where to write status.core as JSON')
parser.add_argument('--expect-core-commit', help='Fail unless status.core.version names this parallel-ps3 commit, '
                    'as "(libretro core <its first 7 digits>)"')
options = parser.parse_args()

# parallel-ps3's library_name (rpcs3/libretro/libretro_core.cpp, retro_get_system_info).
CORE_NAME = 'ParaLLEl PS3'
# The options the host fixes for parallel-ps3 and leaves out of status (src/game.cpp, kPs3ForcedOptions).
FIXED = {'rpcs3_renderer', 'rpcs3_network_enabled', 'rpcs3_psn_status', 'rpcs3_upnp'}
# How long a load may take here: the core's first start in a new system directory makes its folders
# and sets up its recompiler before it looks at the game.
LOAD_SECONDS = 180


def loop_elf():
    """An ELF64 big-endian PowerPC64 executable of one loadable segment at 0x00010000 whose entry
    point branches to itself, as a PS3 program's ELF is laid out. The entry is a function descriptor
    (the code's address, then the TOC), as the PS3's PowerPC64 ABI has it."""
    base = 0x00010000
    header_bytes, segment_bytes = 64, 56
    offset = header_bytes + segment_bytes
    code_address = base + offset + 16
    body = struct.pack('>QQ', code_address, 0) + struct.pack('>I', 0x48000000)
    ident = b'\x7fELF' + bytes([2, 2, 1, 0x66]) + bytes(8)
    header = ident + struct.pack('>HHIQQQIHHHHHH', 2, 21, 1, base + offset, header_bytes, 0, 0, header_bytes,
                                 segment_bytes, 1, 64, 0, 0)
    segment = struct.pack('>IIQQQQQQ', 1, 5, 0, base, base, offset + len(body), offset + len(body), 0x10000)
    return header + segment + body


host_path = Path(options.host).resolve()
core_path = Path(options.core).resolve()
c.load_atomics(host_path)
work = Path(tempfile.mkdtemp(prefix='ps3-core-'))
program = work / 'EBOOT.ELF'
program.write_bytes(loop_elf())
log = open(options.log, 'wb')
host = (c.WindowsHost if c.WINDOWS else c.PosixHost)(host_path, log)
ids = iter(range(1, 1 << 30))
pings = iter(range(1, 1 << 30))
state = {'pinged': time.monotonic()}


def pump(until, timeout=5.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if time.monotonic() - state['pinged'] >= 2:
            host.send_message({'type': 'ping', 'id': next(pings)})
            state['pinged'] = time.monotonic()
        try:
            message, _ = host.read(max(0.1, min(1.0, deadline - time.monotonic())))
        except c.Idle:
            continue
        if until(message):
            return message
    raise c.Failed(f'the host sent nothing that was waited for within {timeout} s')


def call(method, args=None):
    ident = next(ids)
    message = {'type': 'call', 'id': ident, 'method': method}
    if args is not None:
        message['args'] = args
    host.send_message(message)
    reply = pump(lambda m: m.get('type') == 'reply' and m.get('id') == ident, 5)
    if 'error' in reply:
        raise c.Failed(f'{method}: {reply["error"]}')
    return reply.get('result')


def ended(system, what):
    """Starts the program as a PS3 game with system as the system directory, and returns the status of
    the game once it has ended, which it must within LOAD_SECONDS and before its first frame."""
    call('start', {'console': 'ps3', 'core': str(core_path), 'disc': str(program), 'system': str(system),
                   'saves': str(work / 'saves')})
    deadline = time.monotonic() + LOAD_SECONDS
    status = None
    while time.monotonic() < deadline:
        status = call('status')
        if status['ended'] or status['ready']:
            break
        time.sleep(0.5)
    shown = {key: status.get(key) for key in ('ready', 'ended', 'errorCode', 'error', 'console', 'core', 'timing')}
    print(f'{what}: {json.dumps(shown, sort_keys=True)}, {len(status.get("options", {}))} options listed')
    listed = sorted(FIXED & set(status.get('options', {})))
    if listed:
        raise c.Failed(f'{what}: status lists options the host fixes: {listed}')
    if not status or not status['ended'] or status['ready']:
        raise c.Failed(f'{what}: the game did not end before its first frame; last status {status}')
    if status['errorCode'] != 'bios' or status['error'] != 'No PS3 firmware is installed.':
        raise c.Failed(f'{what}: the game ended with {status["errorCode"]!r} {status["error"]!r}, '
                       'not the missing firmware')
    if status.get('console') != 'ps3' or status['hardware']:
        raise c.Failed(f'{what}: status gives console {status.get("console")!r} and hardware {status["hardware"]!r}; '
                       'a PS3 game that never loaded has ps3 and false')
    if status.get('timing', 'missing') is not None:
        raise c.Failed(f'{what}: status.timing is {status.get("timing", "missing")!r}, not null for a game that '
                       'never loaded')
    core = status.get('core')
    if not core or core.get('name') != CORE_NAME:
        raise c.Failed(f'{what}: status.core is {core!r}, not {CORE_NAME}')
    if options.expect_core_commit:
        built = f'(libretro core {options.expect_core_commit[:7]})'
        if built not in core.get('version', ''):
            raise c.Failed(f'{what}: status.core.version is {core.get("version")!r}, which does not name {built}')
    if call('release') is not None or call('status') is not None:
        raise c.Failed(f'{what}: the ended game was not released')
    return status


failed = False
try:
    host.send_message({'type': 'hello', 'minVersion': 1, 'maxVersion': 1, 'pixelFormats': ['rgba8']})
    welcome = pump(lambda m: m.get('type') == 'welcome')
    print(f'capabilities: {welcome["capabilities"]}')
    if 'ps3' not in welcome['capabilities']:
        raise c.Failed('the host does not list ps3')
    call('volume', {'level': 0.0, 'muted': True})

    bare = work / 'system-without-firmware'
    bare.mkdir()
    status = ended(bare, 'no firmware')
    if options.core_identity_out:
        Path(options.core_identity_out).write_text(json.dumps(status['core'], sort_keys=True) + '\n', encoding='utf-8')

    for again in range(1, 5):
        ended(bare, f'the core loaded again ({again})')

    host.send_message({'type': 'shutdown'})
    code = host.exits(30)
    if code != 0:
        raise c.Failed(f'the host exited with {code}')
    print('ps3 core passed')
except c.Failed as error:
    failed = True
    print('FAILED:', error)
    try:
        code = host.exits(5)
        print(f'the host exited with {code} ({code & 0xFFFFFFFF:#010x})')
    except c.Failed:
        pass
finally:
    host.close()
    log.close()
    shutil.rmtree(work, ignore_errors=True)
sys.exit(1 if failed else 0)
