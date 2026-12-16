"""Exercise the game relay using an independent Win32 and optional Rust peer."""

import argparse
from contextlib import contextmanager
import os
from pathlib import Path
import select
import signal
import socket
import stat
import struct
import subprocess
import sys
import tempfile
import time

MIB = 1024 * 1024
IO_TIMEOUT = 10


def check(condition, message):
    if not condition:
        raise AssertionError(message)


def read_line(proc):
    limit = time.monotonic() + IO_TIMEOUT
    line = bytearray()
    while len(line) < 256 and not line.endswith(b"\n"):
        remaining = limit - time.monotonic()
        if remaining <= 0 or not select.select([proc.stdout], [], [], remaining)[0]:
            raise TimeoutError(f"No status line from {proc.args!r}")
        byte = os.read(proc.stdout.fileno(), 1)
        check(byte, f"Unexpected EOF from {proc.args!r}, exit status {proc.poll()}")
        line.extend(byte)
    check(line.endswith(b"\n"), f"Overlong status line from {proc.args!r}")
    return bytes(line[:-1])


def receive(sock, count):
    parts = bytearray()
    while len(parts) != count:
        part = sock.recv(count - len(parts))
        check(part, "Premature Unix EOF")
        parts.extend(part)
    return parts


def frame(data):
    return struct.pack("!I", len(data)) + data


def received(sock, expected):
    header = receive(sock, 4)
    check(header == struct.pack("!I", len(expected)), f"Wrong Unix message length: {header.hex()}")
    check(receive(sock, len(expected)) == expected, "Wrong Unix payload")


@contextmanager
def process(args, env, log):
    with subprocess.Popen(args, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log) as proc:
        try:
            yield proc
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=3)


def finish_peer(proc):
    proc.stdin.close()
    check(proc.wait(timeout=IO_TIMEOUT) == 0, "Win32 smoke peer failed")


@contextmanager
def game_session(path, peer_command, env, log, mode="idle"):
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
        sock.settimeout(IO_TIMEOUT)
        sock.connect(os.fspath(path))
        with process([*peer_command, mode], env, log) as peer:
            check(read_line(peer) == b"ready", "Win32 smoke peer did not open both pipes")
            yield sock, peer


def eof(sock):
    # An unread payload leaves AF_UNIX free to report ECONNRESET on close instead of EOF.
    try:
        check(sock.recv(1) == b"", "Rejected session forwarded data")
    except ConnectionResetError:
        pass


def roundtrip(path, peer_command, env, log):
    with game_session(path, peer_command, env, log, "roundtrip") as (sock, peer):
        first = frame(b"probe_host,1,\0middle\0")
        sock.sendall(first[:2])
        sock.sendall(first[2:] + frame(b"probe_host,2,"))
        received(sock, b"probe_game,17,radio")
        received(sock, b"probe_game,18,\0\0")
        received(sock, (bytes(range(251)) * (MIB // 251 + 1))[:MIB])
        sock.sendall(frame((bytes(range(250, -1, -1)) * (MIB // 251 + 1))[:MIB]))
        check(read_line(peer) == b"verified", "Win32 peer did not verify reverse messages")
        finish_peer(peer)
        eof(sock)


def rust_roundtrip(path, peer_command, native_exe, env, log):
    with process([native_exe, path], env, log) as native:
        check(read_line(native) == b"ready", "Rust peer did not connect")
        with process([*peer_command, "roundtrip"], env, log) as peer:
            check(read_line(peer) == b"ready", "Win32 peer did not open both pipes")
            check(read_line(peer) == b"verified", "Win32 peer did not verify Rust frames")
            finish_peer(peer)
        check(read_line(native) == b"verified", "Rust peer did not verify Win32 frames")
        check(native.wait(timeout=IO_TIMEOUT) == 0, "Rust peer failed")


def rpc_roundtrip(path, peer_command, probe_exe, env, log):
    with process([probe_exe, path, "27", "1.1.0.1"], env, log) as probe:
        check(read_line(probe) == b"Connected to local TRE game bridge.", "RPC probe did not connect")
        with process([*peer_command, "rpc"], env, log) as peer:
            check(read_line(peer) == b"ready", "Win32 RPC peer did not open both pipes")
            finish_peer(peer)
        check(probe.wait(timeout=IO_TIMEOUT) == 0, "Native TRE RPC probe failed")


def endpoint(proc):
    status = read_line(proc)
    check(status.startswith(b"socket="), "Bridge did not publish an endpoint")
    return Path(os.fsdecode(status[len(b"socket="):]))


def check_endpoint(path):
    for node, mode, kind in ((path, 0o600, stat.S_ISSOCK), (path.parent, 0o700, stat.S_ISDIR)):
        info = node.stat()
        check(stat.S_IMODE(info.st_mode) == mode and info.st_uid == os.geteuid() and kind(info.st_mode),
              f"Wrong private endpoint permissions/type/owner: {node}")


def run(build, env, log, native_exe=None, probe_exe=None):
    peer_command = [build / "smoke-peer.exe"]
    bridge_exe = build / "tre-game-bridge.exe"
    with process([bridge_exe], env, log) as bridge:
        path = endpoint(bridge)
        check_endpoint(path)

        roundtrip(path, peer_command, env, log)
        print("PASS: bidirectional message boundaries, NUL preservation, and exact 1 MiB frames", flush=True)
        if native_exe is not None:
            rust_roundtrip(path, peer_command, native_exe, env, log)
            print("PASS: native Rust ↔ Wine relay ↔ Win32 fixture", flush=True)
        if probe_exe is not None:
            rpc_roundtrip(path, peer_command, probe_exe, env, log)
            print("PASS: TRE ping, client/unit ID, and plugin version over Wine", flush=True)

        for malformed, half_close in ((struct.pack("!I", 0), False), (struct.pack("!I", MIB + 1), False),
                                      (struct.pack("!I", 12) + b"short", True), (b"\x00\x00", False)):
            with game_session(path, peer_command, env, log, "reject") as (sock, peer):
                sock.sendall(malformed)
                if half_close:
                    sock.shutdown(socket.SHUT_WR)
                eof(sock)
                finish_peer(peer)
        with game_session(path, peer_command, env, log, "oversize") as (sock, peer):
            eof(sock)
            finish_peer(peer)
        roundtrip(path, peer_command, env, log)
        print("PASS: zero, oversized (both transports), truncated, and stalled frames; reconnect", flush=True)

        with game_session(path, peer_command, env, log) as (sock, peer):
            sock.sendall(b"\x00")
            bridge.terminate()
            check(bridge.wait(timeout=3) == 0, "Bridge did not shut down cleanly on SIGTERM")
            eof(sock)
            finish_peer(peer)
        check(not path.exists() and not path.parent.exists(), "Bridge left its private endpoint behind")
        print("PASS: private socket permissions and SIGTERM with a live session", flush=True)

    with process([bridge_exe, "--socket-parent", str(Path(env["WINEPREFIX"]).parent)], env, log) as bridge:
        path = endpoint(bridge)
        check(path.parent.parent == Path(env["WINEPREFIX"]).parent, "Bridge ignored --socket-parent")
        bridge.send_signal(signal.SIGINT)
        check(bridge.wait(timeout=3) == 0, "Bridge did not shut down cleanly on SIGINT")
        check(not path.exists() and not path.parent.exists(), "Idle bridge left its private endpoint behind")
        print("PASS: custom socket parent and SIGINT while waiting for clients", flush=True)


def run_proton(build, temp, args, env, log, native_exe, probe_exe):
    # Run both Winelib binaries under one Proton prefix, while the Unix peers
    # stay outside pressure-vessel. Never reuse the game's compatdata.
    compatdata = temp / "compatdata"
    compatdata.mkdir()
    env = {k: v for k, v in env.items() if not k.startswith(("STEAM_COMPAT_", "WINE"))}
    env.update(STEAM_COMPAT_DATA_PATH=str(compatdata), STEAM_COMPAT_CLIENT_INSTALL_PATH=str(args.steam_root),
               SteamAppId="0", SteamGameId="0", WINEPREFIX=str(compatdata / "pfx"),
               WINEDEBUG="-all", WINEDLLOVERRIDES="mscoree,mshtml=")
    runtime = [args.steam_runtime, "--"]
    proton = [*runtime, args.proton]
    wineserver = (args.proton.parent / "files/bin/wineserver").resolve(strict=True)
    try:
        subprocess.run([*proton, "getcompatpath", temp], env=env, stdout=log, stderr=log, timeout=90, check=True)
        launch = [*proton, "runinprefix"]
        peer_command = [*launch, build / "smoke-peer.exe.so"]
        with process([*launch, build / "tre-game-bridge.exe.so", "--socket-parent", temp], env, log) as bridge:
            path = endpoint(bridge)
            check(path.parent.parent == temp, "Bridge socket is not under the scratch directory")
            check_endpoint(path)
            roundtrip(path, peer_command, env, log)
            if native_exe is not None:
                rust_roundtrip(path, peer_command, native_exe, env, log)
            else:
                roundtrip(path, peer_command, env, log)
            if probe_exe is not None:
                rpc_roundtrip(path, peer_command, probe_exe, env, log)
        print("PASS: Proton/Steam Linux Runtime relay, 1 MiB bidirectional frames, NULs and reconnect", flush=True)
        if probe_exe is not None:
            print("PASS: TRE ping, client/unit ID, and plugin version over Proton", flush=True)
        if native_exe is not None:
            print("PASS: native Rust ↔ Proton relay ↔ Win32 fixture", flush=True)
    finally:
        # Kill only the private wineserver; the launch wrappers do not promise
        # to forward a POSIX signal to the actual Winelib process.
        for flag in ("-k", "-w"):
            subprocess.run([*runtime, wineserver, flag], env=env, stdout=log, stderr=log, timeout=15, check=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--proton", type=Path, help="Proton launcher (with files/bin/wineserver alongside it)")
    parser.add_argument("--steam-runtime", type=Path, help="matching Steam Linux Runtime's run launcher")
    parser.add_argument("--steam-root", type=Path, help="Steam client installation directory")
    args = parser.parse_args()
    proton_paths = args.proton, args.steam_runtime, args.steam_root
    if any(proton_paths) and not all(proton_paths):
        parser.error("--proton, --steam-runtime and --steam-root are required together")
    if args.proton:
        args.proton, args.steam_runtime, args.steam_root = (path.resolve(strict=True) for path in proton_paths)
    build = args.build.resolve(strict=True)
    native = os.environ.get("RR_NATIVE_SMOKE")
    native_exe = Path(native).resolve(strict=True) if native else None
    probe = os.environ.get("RR_GAME_PROBE")
    probe_exe = Path(probe).resolve(strict=True) if probe else None
    with tempfile.TemporaryDirectory(prefix="tre-bridge-smoke-") as temp:
        env = {**os.environ, "WINEPREFIX": str(Path(temp) / "prefix"), "WINEDEBUG": "-all",
               "WINEDLLOVERRIDES": "mscoree,mshtml=", "WINEARCH": "win64"}
        with tempfile.TemporaryFile() as log:
            try:
                if args.proton:
                    run_proton(build, Path(temp), args, os.environ, log, native_exe, probe_exe)
                    return
                subprocess.run(["wineboot", "-u"], env=env, stdout=log, stderr=log, timeout=90, check=True)

                run(build, env, log, native_exe, probe_exe)
                log.seek(0)
                output = log.read()
                for diagnostic in (b"Invalid Unix frame length: 0\n", b"Invalid Unix frame length: 1048577\n",
                                   b"Truncated Unix frame\n", b"Unix frame timed out\n", b"Oversized game pipe message\n"):
                    check(diagnostic in output, f"Missing expected rejection: {diagnostic!r}")
            except Exception:
                log.seek(0)
                print(log.read().decode(errors="replace"), file=sys.stderr)
                raise
            finally:
                if not args.proton:
                    subprocess.run(["wineserver", "-k"], env=env, stdout=log, stderr=log, timeout=10, check=False)
                    subprocess.run(["wineserver", "-w"], env=env, stdout=log, stderr=log, timeout=10, check=False)


if __name__ == "__main__":
    main()
