---
id: api
title: Public API map
description: Find public headers, operations, result types and callback contracts without implementation listings.
section: Reference
order: 120
revision: 2
previous: limits
next: licensing
---

## Core {#core}

Include `<CyPTChat/Core/Engine.hpp>` for Engine, or `<CyPTChat/CyPTChat.hpp>` for the available components. APIs use namespace `cyptchat`. Optional umbrella includes follow the CMake component definitions.

| Operation | Inputs and result | Contract |
| --- | --- | --- |
| `Engine(Identity, EngineOptions)` | Identity, database path and trusted roots | Opens storage, verifies history and rebuilds views; errors throw |
| `create(guild, EventPayload)` | Guild and typed payload → `Event` | Reserves a sequence and signs; does not ingest/publish |
| `ingest(event)` | Signed event → `IngestResult` | Verifies and stores accepted/pending/denied state |
| `authorize(event)` | Proposal → `AuthorityReceipt` | Available on the guild owner's Engine |
| `sendMessage(guild, channel, markdown, attachments)` | Content → `Event` | Creates/signs/ingests; non-owner may remain pending |
| `editMessage(guild, channel, message, markdown, attachments)` | Existing ID and new content → `Event` | Applies the same authorization path |
| `historyPage(channel, before, limit)` | `HistoryCursor`, 1..1000 → `HistoryPage` | Stable pagination over currently visible history |
| `attachment(id)` | Reference ID → optional `AttachmentLocation` | Current visible-message index |
| `authorizationHead(guild)` | Guild → `AuthorizationHead` | Applied control revision/event ID; not a network freshness proof |
| `subscribe(observer)` / `unsubscribe(token)` | Callback / returned token | Notifications after commit on the caller thread |

Model/event headers define `AttachmentRef`, `AttachmentLocation`, `Event`, `IngestResult`, `HistoryCursor`, `Message` and typed payloads such as `GuildUpsert`, `ChannelUpsert`, `MsgCreate` and `MsgDelete`. Use the public headers for complete declarations and default values.

## Sync and UI {#sync-ui}

`<CyPTChat/Sync/TransportSync.hpp>` exposes `attach`, `connect`, `publish`, `requestHistoryPage`, `trackPeer`, `sendEphemeral` and diagnostic-returning `pump(budget)`. `<CyPTChat/Sync/FileSegmentSync.hpp>` exposes segment `exportLocal()` and `importSegments()`.

`<CyPTChat/Bridge/FrontendBridge.hpp>` exposes local `dispatch(jsonRpc)`, notifications, viewport requests, attachment policy and abstract provider registration. `<CyPTChat/Bridge/Providers.hpp>` defines `IAttachmentTransferProvider` and `IVoiceVideoSessionProvider`, allowing a custom adapter without concrete media dependencies.

## Attachments {#files}

Include `<CyPTChat/Adapters/CyPSendProvider.hpp>` and link Attachments. `publishFile(guild, channel, path, mime)` returns an `AttachmentRef`. `download(ref, completion)` starts/claims a run. `pause(attachmentId)` suspends all matching runs; `pauseDownload(operationId)` suspends one. `resumableDownloads()` returns dormant-operation snapshots; `resumeDownload(operationId, completion)` explicitly resumes one. `cancel(attachmentId)` discards matching operations. `pump(budget)` returns diagnostics; `shutdown()` waits for workers.

`TransferResult` carries `success`, `path` and `error`. Completion runs once per invocation. Pause ends that invocation with an error and resume takes a new callback. `AttachmentTransferProgress` carries attachment/peer/operation IDs, attempt and byte counters. See [the transfer contract](doc:attachments#pause).

## RTC {#rtc}

Include `<CyPTChat/Adapters/CyRtcProvider.hpp>` and link RTC. Methods are `attach`, `addPeer`, `join`, `leave`, `setCamera`, `setScreenShare`, `sendAudioFrame`, `sendVideoFrame`, `connectedSessions`, `pump` and `shutdown`. `RtcTrack` selects Voice, Camera or Screen. Configure `onFrame`, `onState` and optional `configureSession` through `CyRtcProviderOptions`. See [RTC](doc:rtc) for capabilities and thread ownership.
