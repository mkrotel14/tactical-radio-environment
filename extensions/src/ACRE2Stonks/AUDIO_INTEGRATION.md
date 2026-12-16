# Stonks RR: portable audio processing boundary

The TRE fork contains two C++17 headers without Windows or TeamSpeak dependencies:

- `AudioWire.h`: binary PCM16 framing compatible with Rust `stonks-rr/src/audio_wire.rs`.
- `AudioProcessor.h`: `AudioProcessor` interface and `processAudioFrame()` dispatcher.

The dispatcher validates input, invokes the injected processor and emits the
corresponding output route. A remote PCM frame invokes both `processRemote`
and `mix` before being labeled `mixed_pcm_from_tre`; a microphone frame
invokes `processMic`. Incoming output-only routes are rejected. The dispatcher
operates on one frame at a time and does not implement cross-peer accumulation,
jitter buffering, channel layout, resampling, or temporal synchronization.

`extensions/tests/stonks_audio_processor_test.cpp` uses a fake processor
to verify callback routing, sample mutation, and validation. The standalone
Linux/Windows CI workflow builds and runs this test and the wire codec test.

## Not implemented yet

**This is an adapter contract, not a running TRE DSP host.** The existing
`AudioBridge.h` contains calls to TRE's `SoundEngine`, but they are not yet
connected to the new dispatcher. A concrete adapter must be implemented and
compiled against the actual TRE API, then exercised with an authenticated
audio transport. Production remote audio must accumulate *all* peer streams
before producing the final mix; this simple per-frame dispatcher is only a
testable boundary for the first integration.

Linux TRE still requires a platform port of Windows-specific engine and audio
dependencies. The Arma/Proton boundary, LiveKit subscriptions and microphone
publish/playback interception are also pending.

## Concrete TRE adapter

`TreAudioProcessor.h` now implements `AudioProcessor` by calling the existing `AudioBridge.h` wrappers around `CSoundEngine` callbacks. This is source-level wiring only: it has not been built or invoked by `stonks-rr-host`. The mixer currently receives a placeholder speaker mask of zero; **do not enable this adapter for production audio** until channel layout and correct multi-peer accumulation are implemented. The portable fake-processor test does not validate TRE DSP behavior.

## Packet processing boundary

`AudioPacketProcessor.h` now provides `processAudioPacket(packet, length, processor, response)`, composing binary decoding, the portable processing dispatcher, and binary output encoding. `stonks_audio_packet_test.cpp` covers the entire in-memory path and malformed packet handling on Linux and Windows. The Windows `stonks-rr-host` source includes and constructs `TreAudioProcessor` to expose integration compile errors in the host build. **No audio pipe is accepting packets yet**, and neither the real SoundEngine behavior nor correct speaker layout/multi-peer mixing has been verified.

## Windows PCM pipe server (disabled)

`WindowsAudioPipe.h` implements a byte-mode Windows named-pipe listener, bounded length-prefixed PCM reads, `processAudioPacket` dispatch, and PCM response writes. It is intentionally **not started by `stonks-rr-host`**: it currently lacks a session-bound authentication handshake, a restrictive pipe security descriptor, timeouts, and multi-peer audio synchronization. Starting it as-is would permit untrusted local clients to submit audio. Implement and test authentication before enabling it. The host still has no live PCM processing loop.
