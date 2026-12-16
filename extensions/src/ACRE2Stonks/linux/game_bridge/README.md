# Experimental Linux TRE game bridge

This standalone Winelib process relays the legacy TRE game pipe pair to one native Linux Unix-stream peer. It is a **bidirectional, transport-only experiment**, not a native TRE engine, Stonks client integration, game extension replacement, or Windows release artifact. It neither parses TRE RPCs nor opens a network listener.

## Build and run

On Linux, from this directory, with Wine (including its development tools/headers), a C++17 compiler, and GNU Make 4.3+:

```sh
make
WINEPREFIX=/absolute/path/to/test-prefix ./build/tre-game-bridge.exe
```

Keep the launcher and its adjacent `.exe.so` together. The launcher uses Wine and the `.exe.so` is a Linux shared object, not a standalone Windows executable. Use the same Wine runtime, prefix and wineserver as the Win32 peer. For Proton these are the game's actual runtime and environment (including its container if applicable), not a separate stock Wine invocation pointed at a similarly named directory. The default smoke uses local Wine; see the optional disposable Proton smoke below. Neither runs Arma. If Wine's `/tmp` is private to a container, pass `--socket-parent /absolute/shared/directory` for a trusted existing parent visible to both processes. Use a short parent path because Linux limits Unix socket pathname length.

The bridge prints `socket=/absolute/path/to/bridge.sock` once ready. Connect the native Linux peer, then open both Win32 pipes within five seconds. The bridge supports one active pair and one Unix session at a time; on termination of that session both sides must reconnect. The socket is placed in a fresh `0700` directory and set to `0600`; the server additionally checks `SO_PEERCRED` against its effective UID. Linux peers can also check server credentials with `SO_PEERCRED`. This separates Linux users, not processes running as the same user. Keep the Win32 peer in a trusted Wine prefix; the server creates one local-only, first-instance pipe per name with a restricted Windows DACL. Don't run the bridge as root.

The suffix is `_tretest` by default, matching the game extension's existing test-build suffix mechanism (`ACRE_PIPE_SUFFIX`). `--legacy-names` explicitly selects the unsuffixed names used by the stock extension; do not use it alongside another TRE pipe server. No game or mission files are changed by this bridge.

## Frame contract

| Win32 name (before suffix) | Direction | Source behavior |
| --- | --- | --- |
| `\\.\pipe\tre_comm_pipe_toTS` | game → bridge → Linux | Game writes one message without adding a terminating NUL. |
| `\\.\pipe\tre_comm_pipe_fromTS` | Linux → bridge → game | Legacy server writes one message including its terminating NUL. A Linux sender supplies that NUL when reproducing legacy behavior. |

[`NamedPipeServer.cpp`](../../../ACRE2Core/NamedPipeServer.cpp) creates the pair in Win32 message mode and reads through `ERROR_MORE_DATA` to the message boundary. [`CallExt_DllMain.cpp`](../../../ACRE2Arma/arma2ts/CallExt_DllMain.cpp) supplies the pipe names, opens them as a client, and strips trailing NULs after reading a complete `fromTS` message.

Each direction of the Unix stream is independently a sequence of frames: **four-byte unsigned big-endian payload length**, then exactly that many bytes (1 through 1,048,576 inclusive, counting any terminators). There is no magic, handshake, delimiter, padding, or RPC rewrite. The bridge neither appends nor removes NULs. Each accepted `fromTS` payload is sent with one Win32 `WriteFile`; each complete `toTS` message produces one Unix frame. Read the full header and then the exact payload length; Unix stream reads may split or combine writes.

The bridge keeps at most one frame buffer per direction. An idle connection can remain idle. After the first Unix header byte, the bridge has five seconds to finish reading the Unix frame and writing it to the game pipe. In the other direction, the same budget starts when the first Win32 read chunk arrives and covers the rest of the read and the Unix write. Malformed, truncated, empty or oversized messages, I/O failures, and detected disconnects end both sides of the session. Oversized Win32 messages are not drained or forwarded. Half-close and replay are not supported; an interrupted send can leave an incomplete frame, which the receiver must discard. `SIGINT`/`SIGTERM` stop the process, cancel and reap outstanding pipe I/O, and remove the Unix endpoint.

## Local smoke

```sh
make smoke
```

To also exercise the native Rust connector, set `RR_NATIVE_SMOKE` to the
absolute path of the `tre-game-smoke` executable built from `stonks-rr`.

Set `RR_GAME_PROBE` to the absolute path of the `tre-game-probe` executable
from the same crate to also check stock-format ping, client ID (including a
changed unit ID), and plugin version. The fixture supplies a synthetic ID and
version. It checks exact reply bytes, not a game callback or room readiness.

The default smoke uses Python 3 and a disposable Wine prefix (never the game's
prefix). The Win32 fixture opens the `_tretest` pipes and exchanges synthetic
messages with a native Python client. The smoke checks both directions,
including NULs and exact 1 MiB messages, rejects invalid lengths, truncation,
stalls, and oversized Win32 messages, and checks reconnect and signal cleanup.

### Optional Steam Linux Runtime / Proton smoke

After `make smoke` has built both Winelib programs, run:

```sh
python3 smoke.py build \
  --proton /path/to/compatibility-tool/proton \
  --steam-runtime /path/to/matching/SteamLinuxRuntime/run \
  --steam-root /path/to/Steam
```

Pass absolute paths for the selected Proton tool and its matching Steam Linux
Runtime. The probe creates private disposable compatdata with app ID 0 and
uses Proton's own `runinprefix` launcher and wineserver. The Python and optional
Rust clients are outside the container; the relay and Win32 fixture are inside.
This mode checks frame round trips and reconnect (and the optional RPCs), not
the stock Wine failure and signal matrix. Tested with CachyOS Proton
`11.0-100` and Steam Linux Runtime 4. It never opens the game's prefix or launches
Arma; it is not proof that the real extension or RR gameplay works.
