---
id: rtc
title: Voice, camera and screen
description: Connect actual CyRTC sessions to the host's encoded-frame or native pipeline integration.
section: Guides
order: 70
revision: 2
previous: attachments
next: bridge
---

## Join and send frames {#sessions}

Link `CyPTChat::RTC`. The provider creates real CyRTC sessions for authorized authenticated peers, with separate voice/camera/screen routes and datagram channels.

```cpp
CyRtcProviderOptions options;
options.onFrame = [](const RtcMediaFrame& frame) {
    // Queue for host decoding/rendering; keep the callback brief.
};
auto calls = std::make_shared<CyRtcProvider>(engine, options);
calls->attach(backend);
calls->addPeer(existingSession);
calls->join(voiceChannelId);
calls->setCamera(voiceChannelId, true);
calls->setScreenShare(voiceChannelId, true);
auto errors = calls->pump();
```

Supply frames using `sendAudioFrame()` and `sendVideoFrame()`, matching the negotiated capability/clock. Their return value counts peers whose actual session accepted the frame. `RtcMediaFrame` includes channel, peer, track, timestamp, key-frame flag and payload.

## Select capabilities and devices {#pipelines}

Defaults are PCMU 8 kHz mono / 20 ms audio and raw RGBA video. They demonstrate transport rather than an efficient compressed-video configuration. Choose compatible capabilities/codecs for your application. CyPTChat does not open microphones, cameras or screen capture devices.

`configureSession` runs before session start and lets the host attach its CyRTC Audio/Video pipelines or handlers. Keep those pipelines alive; do not start/close the session from this callback. Incoming datagrams remain gated by the adapter's current rights checks.

## Room and lifetime rules {#rooms}

Each provider joins one voice room at a time and creates a mesh of peer sessions. There is no integrated SFU. Three datagram channels starting at `firstDatagramChannel` (default `0x60`) must remain disjoint from the host's other protocols. Room tags prevent cross-room payload routing; simultaneous offers use deterministic glare resolution.

Current certified permissions gate sending/receiving; `pump()` closes unauthorized calls after membership changes. Stop the worker and call `shutdown()` before destroying Engine/backends. Marshal frame/state callbacks to your UI/device threads. See [lifecycle](doc:lifecycle#threads).
