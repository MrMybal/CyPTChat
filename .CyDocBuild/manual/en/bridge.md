---
id: bridge
title: Native UI and WebView bridge
description: Bind local JSON-RPC, notifications, stable history and attachment policy to your application.
section: Guides
order: 80
revision: 2
previous: rtc
next: lifecycle
---

## Trusted local boundary {#boundary}

Link `CyPTChat::FrontendBridge`; it depends only on Core. Construct `FrontendBridge(engine, optionalSyncProvider)`, register an observer with `subscribe()`, and forward events to the host UI dispatcher. `dispatch()` is JSON-RPC 2.0 for a trusted local native/WebView boundary, not a public network RPC server. Batch requests, notifications and structured errors are supported. Raw keys are not returned through RPC.

```cpp
FrontendBridge bridge(engine);
auto subscription = bridge.subscribe([](const FrontendEvent& event) {
    // Marshal event.method and event.json to the UI.
});
auto reply = bridge.dispatch(R"({"jsonrpc":"2.0","id":1,"method":"channels.list","params":{"guildId":"team"}})");
// Before releasing the observer's captured objects:
bridge.unsubscribe(subscription);
```

## Tasks and providers {#methods}

Methods cover guild/channel/role updates, member-role assignment, message send/edit/delete/reactions, history requests, channel lists, attachment downloads, voice/camera/screen and ephemeral state. `history.request` uses stable HLC/message-ID cursors. The host renders pending proposals separately from confirmed messages.

Attach implementations through `setAttachmentProvider()` and `setVoiceVideoProvider()`. The bridge accepts abstract provider interfaces; a custom implementation does not require concrete CyPSend/CyRTC targets. Transfer pause/resume APIs belong to the concrete Attachments provider and are called directly by the host; they are not additional JSON-RPC methods.

## Rendering and automatic images {#rendering}

Markdown is a CommonMark/GFM AST with chat mentions. Raw HTML remains text and unsafe URL schemes are removed. Renderers must still escape text/attributes and decide how links/mentions resolve. Do not treat local RPC input or rendered HTML as a network authentication mechanism.

`AttachmentPolicy` defaults to automatic images smaller than 5 MiB. Channel policy overrides the user default; zero disables automatic images. Manual attachment lookup uses the Engine index rather than the current viewport. A paused concrete download remains paused even if a UI path calls ordinary download again.
