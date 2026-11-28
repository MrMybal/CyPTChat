# Host application integration

The offline manual provides the [guided integration path in English](../Documentation/Documentation.html#/en/integration) and [French](../Documentation/Documentation.html#/fr/integration), a [Core-only executable quickstart](../Documentation/Documentation.html#/en/quickstart), and [troubleshooting](../Documentation/Documentation.html#/en/troubleshooting). Open the complete exported folder locally; this Markdown reference keeps its existing API examples and links.

## Choosing modules

```cmake
# Standalone model/store/authorization, no network/media libraries:
find_package(CyPTChat CONFIG REQUIRED COMPONENTS Core)
target_link_libraries(MyModel PRIVATE CyPTChat::Core)

# Independent local native/WebView UI:
find_package(CyPTChat CONFIG REQUIRED COMPONENTS Core FrontendBridge)
target_link_libraries(MyUI PRIVATE CyPTChat::FrontendBridge)

# Optional concrete capabilities:
find_package(CyPTChat CONFIG REQUIRED COMPONENTS Sync Attachments RTC)
target_link_libraries(MyClient PRIVATE CyPTChat::Sync CyPTChat::Attachments CyPTChat::RTC)
```

For a source Core-only build, disable `CYPTCHAT_BUILD_SYNC`, `CYPTCHAT_BUILD_FRONTEND_BRIDGE`, `CYPTCHAT_BUILD_ATTACHMENTS` and `CYPTCHAT_BUILD_RTC`. Enable only FrontendBridge for a local UI. No unrelated package is discovered. Parent targets/checkouts are reused and optional CyRTC Audio/Video remain under the host application's control.

## Identity and authority

Give each device its own persistent 32-byte seed in a host keystore. Pin `guildId -> ownerPublicKey` independently. A production CyTransport backend must authenticate that same 32-byte public key as its PeerId. Loopback tests use `cytransport::PeerId(engine.publicKey())`.

The owner Engine signs current authorization decisions automatically on ingestion. A non-owner can `sendMessage()` while offline: its returned event lacks `authority`, remains pending, and is not projected as an accepted message. Subscribe to Engine to observe eventual acceptance/denial. Do not show a pending proposal as confirmed.

Three routes are supported:

- TransportSync publishes proposals to the authority and distributes signed decisions automatically.
- FileSegmentSync exports proposals and owner receipts; copying segments between peers completes the same round trip asynchronously.
- `EngineOptions::authorize` can contact a host service or another in-process Engine. Return `owner.authorize(proposal)` or `nullopt` while unavailable. All returned receipts are verified against the pin.

The authority needs durable single-writer state. Do not run clones from divergent backups. Protect its key and retain its certified control history. Legacy prototype entries without receipts are pending on reopen and require deliberate migration of trusted history, not bulk automatic approval.

## Networking and files

```cpp
TransportSync sync(engine, {BackfillPolicy::RecentDays, 7});
sync.attach(backend);
sync.connect(authenticatedSession);
// No explicit publish is required for Engine changes; publish() remains available for generic callers.
auto proposalOrConfirmed = engine.sendMessage(guildId, channelId, "Hello");
sync.requestHistoryPage(channelId, HistoryCursor{}, 50);
// Optional reconnect:
sync.trackPeer({.peer = remoteId, .address = address});
// Host worker: inspect returned diagnostics.
auto errors = sync.pump(64);
```

Construct sync before operations that should be published immediately; state reconciliation repairs missing eligible records. Call pump regularly on the host's worker, never from a backend callback. Backfill None skips old remote history; it still repairs live events after the connection frontier and returns decisions for an author's own proposals. Reconnect addresses/transport authentication remain backend settings.

```cpp
FileSegmentSync files(engine, {.directory = segmentDirectory});
auto exported = files.exportLocal();
auto imported = files.importSegments();
```

Debounce export after local changes and import after directory notifications/scans. The database, seed and cache stay outside that shared directory. Only the matching physical writer appends a namespace. Partial tails recover on the next export/import.

## Concrete attachment provider

```cpp
CyPSendProviderOptions fileOptions{.cacheDirectory = cacheDirectory};
fileOptions.onProgress = [](const AttachmentTransferProgress& p) {
    // Optional: marshal p.operationId / p.peerId / p.completedBytes / p.resumedBytes to your UI.
};
auto files = std::make_shared<CyPSendProvider>(engine, fileOptions);
files->attach(backend);          // also observes newly established transport sessions
files->addPeer(existingSession); // use for sessions established before attach()

auto ref = files->publishFile(guildId, channelId, selectedFile, "image/png");
auto event = engine.sendMessage(guildId, channelId, "Photo", {ref});
bridge.setAttachmentProvider(files);

// On a recipient after the signed message arrives:
files->setSource(ref.id, sourcePeerId); // optional first-attempt preference, not a required source pin
bridge.downloadAttachment(ref.id);
auto transferErrors = files->pump();
```

The provider owns a real TransferManager with real BLAKE3. No source hint is required: it probes authenticated connected peers that currently have view rights, then fetches from an available source. A preferred source gets the first attempt. Refusal, disconnect, source revocation, offer timeout, inactivity or invalid manifest/content automatically switches to another eligible source. Each attempt has a fresh nonce; late replies/offers cannot complete a different attempt. Call `clearSource(id)` to remove a preference.

`CyPSendProviderOptions` bounds this work: `discoveryTimeout` defaults to 1 second for availability/initial offers; `requestTimeout` defaults to 30 seconds of transfer inactivity and is refreshed by progress. Discovery considers at most `maximumDiscoveryPeers` (32 by default, maximum 256), with at most `maximumSourceAttempts` (8 by default, no more than the discovery limit) fetches per download. New sessions are considered during an open discovery window; a failed attempt reopens that window. Cancellation or recipient revocation ends the operation without failover. Completion runs once from `pump()`/`shutdown()`; cache lookup/hashing also happens in `pump()`.

The first discovery window begins when `pump()` dispatches the queued download, so delay in the host's work queue does not consume a network deadline.

Published files and successfully downloaded copies persist their authorized contexts in `catalog.db`. A recipient can therefore act as a source after restart without publishing a new message. Every source checks current local/requester rights and the cached BLAKE3 before announcing availability or sending. Unavailable and unauthorized probes both receive a negative answer. Final received manifests/bytes are independently verified; unsolicited offers are rejected. A local cache-storage failure is terminal rather than triggering redundant network retries.

`resumeOnSourceChange` defaults to true. Each download owns a random staging directory retained across its source attempts. Before handing that directory to a new receive worker, the adapter cancels the old worker and polls its completion without blocking the host; CyPSend has then closed part files and saved its resume bitfield. The new session rehashes the claimed complete blocks and requests only missing/corrupt blocks. Normal CyPTChat sources use the same content-hash filename and deterministic CyPSend block layout. A mismatched partial hash/size/layout is safely ignored; a manifest contradicting the signed reference discards that attempt's partial data. Set `resumeOnSourceChange = false` to use fresh staging for every source.

`onProgress` optionally receives `AttachmentTransferProgress` snapshots from `pump()`, outside the provider lock. `operationId` distinguishes concurrent downloads of the same attachment and stays stable across sources; `peerId` and `attempt` identify the current source attempt. `completedBytes` includes `resumedBytes`. `wireBytes` counts block payload received in this attempt, excluding previous attempts and control framing. These counters are per attempt, not cumulative across source changes. Completion and final BLAKE3 validation still use the download completion callback. Cache hits need no network progress notification.

`resumeAfterRestart` defaults to true. The provider commits an operation journal in its local SQLite `catalog.db` (WAL/FULL) before starting a receive worker. It records the operation/staging IDs, attachment hash/size, original message/channel/guild and pinned authority; callbacks and secret keys are never serialized. CyPSend checkpoints completed blocks periodically and on a clean stop. After process interruption, saved blocks are rehashed rather than trusted from the journal. A crash or power loss may require receiving blocks that were not durably checkpointed again.

Reopen the same Engine history with the same persisted device identity, pinned roots and channel keys. Recreate the provider with the same cache directory and register authenticated transport sessions. `automaticResume` defaults to true: regular `pump()` calls restore saved jobs once authorization is synchronized and an authorized source announces availability (or a complete local cached copy verifies). Register the new application's completion handler if needed:

```cpp
fileOptions.onAutomaticResume = [](const std::string& operationId, TransferResult result) {
    // Dispatch completion or a recoverable waiting/failure result to the current application.
};
```

Automatic startup does not infer authorization freshness from restored SQLite rows, HLC or a quiet timer. By default it queries the pinned authority over an authenticated attachment control stream using a new nonce. `Engine::authorizationHead(guild)` must exactly match the authority's applied control revision/head before an automatic fetch starts. The observation is refreshed halfway through `authorizationFreshness` (5 seconds by default); disconnect, expiry or an unapplied new control frontier pauses automatic runs while retaining valid blocks. Locally received view revocations still cancel/remove jobs immediately through the normal permission checks. The owner Engine is its own current authority. This is a recent authenticated observation, not an instantaneous revocation guarantee across partitions.

The authority's Attachments provider answers frontier queries even if it stores no files and has automatic downloads disabled. It must support this protocol extension; there is no unsafe timeout fallback for older peers. Any replication implementation may apply the required signed controls to Engine. For hosts using a service/file synchronization mechanism instead of this authority query, supply the trusted readiness callback:

```cpp
fileOptions.authorizationSynchronized = [&](const std::string& guild) {
    return permissionsSync.isComplete(guild); // Host-owned authenticated synchronization barrier.
};
```

The callback is evaluated outside the adapter lock; keep it cheap because the host worker polls it. A true result is used only with the unchanged applied Engine frontier captured for that call. It must reflect completion of trusted control synchronization, not merely connection status, loaded history or elapsed time. No concrete Sync target is required by Attachments. Source availability probes/fetches independently enforce current view rights.

Automatic work obeys `maximumConcurrentTransfers` and the pump budget. It fetches only after a positive availability reply; a source preference or a silent legacy source cannot bypass that check. Missing sources/recoverable failures retain the job and use exponential retry delays between `automaticRetryMinimum` (1 second) and `automaticRetryMaximum` (30 seconds). New authenticated sessions or newly synchronized controls wake waiting work. A file becoming available on an already connected source is detected on the next availability scan, within the configured retry schedule. `onAutomaticResume` runs outside the adapter lock once per finished automatic run; retained failures may be followed by a later run. Ordinary progress uses `onProgress`. Repeated identical availability/frontier replies never complete a job twice.

Set `automaticResume=false` for a manual-only provider. Recalling `download(ref, callback)` transparently claims an eligible unpaused saved operation. Explicit calls retain their existing current-local-rights contract, so synchronize controls before issuing them. To restore the unpaused queue explicitly:

```cpp
for (const auto& saved : files->resumableDownloads()) {
    if (saved.paused)
        continue; // Preserve the user's manual pause.
    files->resumeDownload(saved.operationId,
        [id = saved.operationId](TransferResult result) {
            // A new application lifetime needs a new callback; dispatch completion to your app.
        });
}
```

Manual pause/resume is exposed by the optional Attachments provider:

```cpp
files->pauseDownload(operationId); // One operation; obtain its ID from onProgress or the saved list.
files->pause(ref.id);              // All active/saved downloads of this attachment, even before pump().
// Later, after synchronizing permissions:
files->resumeDownload(operationId, [](TransferResult result) { /* dispatch this run's result */ });
```

Pause commits its intent to the journal before cancelling the receive worker, retains verified blocks and frees an active concurrency slot. The interrupted run completes once from `pump()`/`shutdown()` with `success=false` and `error="Download paused"`; each resume receives a new completion callback. Repeated pause calls are idempotent. A paused job remains paused across shutdown, process death, synchronized controls and source reconnects. `resumableDownloads()` exposes its `paused` and `persistent` flags. `download(ref, callback)` cannot implicitly resume it or create a replacement when only matching paused jobs exist: use `resumeDownload()` explicitly. A failed rights/availability or capacity check leaves the pause intact. Resuming rechecks the signed reference/current local rights and waits for the old writer to finish before rehashing its blocks.

Paused jobs remain subject to revocation/reference invalidation and explicit cancellation; they cannot preserve access after it is withdrawn. Missing history/keys keep them hidden and paused until the original reference resolves. With `resumeAfterRestart=false`, pause works only for the current provider lifetime (`persistent=false`); shutdown discards those jobs. Applications continue to own pumping, UI state and synchronization, without a Sync or UI dependency in Attachments.

Existing attachment catalogs migrate transactionally to the pause-aware schema. Its versioned identity marker makes older providers reject the cache rather than automatically restarting paused jobs after a binary downgrade. Keep a separate cache if an application must run an older library version.

`resumableDownloads()` lists dormant operations whose original signed message still contains the same attachment and whose current local view rights permit reading it. Missing history/keys defer availability. Revoked view rights, a removed reference, a changed authority pin or invalid metadata invalidate the checkpoint. Source rights are checked again during discovery/fetch. Cached bytes/journal rows never grant authorization. These checks use the latest certified state available locally; the host must synchronize controls to learn revocations that occurred while disconnected.

Clean shutdown waits for workers and retains authorized unfinished operations; their old callbacks finish once with `success=false` and a saved-for-restart reason. Temporary source exhaustion or a local cache-storage failure ends the current run while retaining an authorized checkpoint for automatic backoff or a later explicit retry. `operationId` survives restarts, while source-attempt counters restart for the new run. `cancel(attachmentId)` discards active and dormant operations for that attachment and prevents automatic resurrection. Success, explicit cancellation and known recipient revocation remove journal entries; staging cleanup waits for receive workers to stop.

One live provider owns a cache directory through an OS lock, released by `shutdown()` or process death. Each cache is bound to one device identity; use separate caches for independent application identities/providers. `maximumResumableDownloads` bounds active plus dormant journal entries (default 1,024, configurable 1..4,096), without silently evicting saved transfers. Set `resumeAfterRestart=false` to disable durable jobs and discard existing saved entries. `resumeOnSourceChange` controls reuse between source attempts within a run; restart retention is configured separately. Concurrent operations always retain separate staging directories. Startup removes unreferenced operation directories left by interrupted cleanup, with canonical path checks confined to the cache's incoming namespace.

Discovery finds content on registered connected peers; opening Internet connections/address discovery remains the host backend's responsibility. There is no DHT, central index, simultaneous multi-source striping or automatic failover between disconnected Internet hosts. Only complete blocks reverified by CyPSend are reused; incomplete blocks are requested again. Limits deliberately bound hostile/unresponsive peers; configure them for the application's scale.

Image auto-download policy defaults to images below 5 MiB; set a global/channel `AttachmentPolicy{0}` to disable it. Manual lookup uses the Engine attachment index, not the last viewport or last 1,000 messages. Cache and source files are local application data; choose app-private directories and apply host disk-at-rest policy if needed.

## Concrete RTC provider

```cpp
CyRtcProviderOptions rtcOptions;
rtcOptions.onFrame = [](const RtcMediaFrame& frame) {
    // Brief callback on a backend thread; enqueue for host decode/render.
};
auto calls = std::make_shared<CyRtcProvider>(engine, rtcOptions);
calls->attach(backend);
calls->addPeer(existingSession);
bridge.setVoiceVideoProvider(calls);
calls->join(voiceChannelId);
calls->setCamera(voiceChannelId, true);
calls->setScreenShare(voiceChannelId, true);
auto callErrors = calls->pump();
```

Default standalone capabilities are PCMU 8 kHz mono/20 ms audio and `raw-rgba` video. Supply matching encoded frames through `sendAudioFrame`/`sendVideoFrame`, or select capabilities/codecs appropriate to your app. Defaults demonstrate transport, not a compressed-video bandwidth recommendation.

For CyRTC's native pipelines, set `configureSession` before constructing the adapter. It receives `(session, channel, peer, track)` before negotiation; attach the host-owned AudioPipeline to voice and separate VideoPipeline instances to camera/screen. The adapter starts the session. Keep pipeline/device objects alive, and do not call start/close from that setup callback. The mapped transport still gates received datagrams by room and current permissions even if a pipeline replaces the default frame handler.

One provider joins one room at a time; use separate instances with disjoint datagram channels for independent concurrent rooms. Mesh calls are established to registered connected peers; the peer must join the same room. Voice requires VIEW_CHANNEL and CONNECT_VOICE; sending screen frames also requires SCREEN_SHARE. Control observers immediately cancel unauthorized sessions; per-frame gates enforce current certified rights. No mandatory microphone/camera/screen device or UI component is linked by this adapter.

## UI RPC

FrontendBridge depends only on Core and `ISyncProvider`. Pass a concrete sync pointer optionally. Notifications include `engine.changed`, `history.window`, `attachment.ready` and `attachment.failed`; marshal them to the application's dispatcher. Engine changes may unblock older proposals, so requery affected views on control changes.

JSON-RPC supports individual calls, notifications and batches of 1..128 calls, with named parameters, maximum input 1 MiB and depth 24. Notifications return an empty response; notification-only batches do likewise. Standard error codes are used, with -32000 for engine/provider failures. This is a trusted local WebView/native boundary, not a public network service.

| Method | Parameters |
| --- | --- |
| `guild.upsert` | `guildId`, `name` |
| `channel.upsert` | `guildId`, `channelId`, `name`, optional `kind=0/1`, `private=false`, `keyEpoch=0` |
| `role.upsert` | `guildId`, `roleId`, `name`, `permissions`, optional scoped `channelId` |
| `member.role.assign` | `guildId`, `member` key hex, `roleId`, optional `assigned=true` |
| `channel.key.generate/share` | `channelId`, `epoch`; share also takes `guildId`, `recipient` |
| `message.send/edit` | `guildId`, `channelId`, `markdown`, optional `attachments`; edit adds `messageId` |
| `message.delete/react` | `guildId`, `channelId`, `messageId`; react adds `emoji`, optional `enabled=true` |
| `history.request` | `channelId`, optional `beforeHlc`, `limit=50` (legacy timestamp cursor) |
| `history.page` | `channelId`, `limit`, optional `before={hlc,messageId}`; response includes `next` |
| `channels.list` | `guildId` |
| `attachment.download` | `attachmentId` |
| `voice.join/leave` | `guildId`, `channelId` |
| `voice.camera/screen` | Same plus `enabled` |
| `ephemeral.send` | `guildId`, `channelId`, `kind=0/1/2`, optional `value` |

Attachment objects contain `id`, `blake3Hash`, `name`, `mime`, `size`, optional hexadecimal `thumbnail`. Raw keys are never returned through RPC. Markdown is a UI-neutral CommonMark/GFM AST; raw HTML is text and unsafe link schemes are removed. Renderers must still escape text/attributes and choose how to resolve links/mentions.

## Platform builds

Windows developer scripts use Ninja and correct a localized MSVC/CMake include-prefix encoding issue when present. Core-only and package consumer tests exercise independence from network/media dependencies and coexistence with host C symbols.

For Android:

```sh
cmake -S . -B build/android -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
  -DCYPTCHAT_CYTRANSPORT_SOURCE_DIR=../CyTransport \
  -DCYPTCHAT_CYPSEND_SOURCE_DIR=../CyPSend -DCYPTCHAT_CYRTC_SOURCE_DIR=../CyRTC \
  -DCYPTCHAT_BUILD_TESTS=OFF -DCYPTCHAT_BUILD_EXAMPLES=OFF
cmake --build build/android
```

Linux/macOS use normal CMake C++20 toolchains and explicit checkout paths or installed packages. Native CI jobs are provided; a checked-in CI definition is not evidence that the job ran locally. Hosts must validate their selected production network backend, OS devices and ABI deployment.
