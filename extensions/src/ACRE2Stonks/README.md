# Stonks RR adapter (work in progress)

This directory is the TeamSpeak-free TRE integration boundary. It is **not yet a functioning audio host**.

## Stonks-facing interface contract (v1)

The Stonks Rust module owns LiveKit authentication, room membership, audio devices and transport. The TRE C++ adapter owns game-facing radio simulation and DSP. The local IPC transport is still to be implemented.

Control-plane messages planned for the local IPC boundary:

- `Hello(version, session_epoch)` / `HelloAck(version)`
- `SessionJoined(local_identity, local_tre_id, room_id)`
- `PeerJoined(identity, tre_id)` / `PeerLeft(identity)`
- `RemoteCommand(authenticated_sender_identity, payload)`
- `LocalSpeakingChanged(speaking_type, radio_id, active)`
- `SessionEnded(session_epoch)`

Audio-plane frame signatures planned for the local IPC boundary:

- `MicToTre(PCM16, 48000 Hz, channels, frame_count)`
- `MicFromTre(PCM16, 48000 Hz, channels, frame_count)`
- `RemotePcmToTre(tre_id, PCM16, 48000 Hz, channels, frame_count)`
- `MixedPcmFromTre(PCM16, 48000 Hz, channels, frame_count)`

Audio callback implementations must be bounded and nonblocking. LiveKit direct remote playback must be disabled in RR mode to avoid playing unfiltered voice alongside TRE's mix.

## Participant IDs

TRE uses a `uint32_t` internal ID but its remote-command parser accepts sender IDs only in the range 0..65535. This adapter reserves zero as invalid and uses IDs 1..65535. `ParticipantRegistry` is a local lookup table, **not an allocator or an authentication authority**. The Stonks room coordinator must assign IDs consistently, authenticate every sender and enforce a session epoch to prevent stale/replayed messages.

## Next implementation work

Implement the `IClient` and `IServer` adapters, initialize `CEngine` with existing Arma pipes, add a versioned local IPC codec and bounded audio rings, and then connect the standalone Rust Stonks module. Existing TRE audio DSP must remain authoritative.
