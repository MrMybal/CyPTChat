---
id: attachments
title: Attachment transfers
description: Publish, discover, download, pause and recover authorized files with CyPSend.
section: Guides
order: 60
revision: 2
previous: tutorial
next: rtc
---


## Publish and download {#download}

Link `CyPTChat::Attachments`. Create one provider per Engine/cache and attach the authenticated host backend. Register existing sessions with `addPeer()`; `attach()` also observes new sessions.

```cpp
CyPSendProviderOptions options{.cacheDirectory = cacheDirectory};
options.onProgress = [](const AttachmentTransferProgress& p) {
    // Dispatch this snapshot to the application's progress UI.
};
auto files = std::make_shared<CyPSendProvider>(engine, options);
files->attach(backend);
files->addPeer(existingSession);
auto ref = files->publishFile(guildId, channelId, selectedFile, "image/png");
auto event = engine.sendMessage(guildId, channelId, "Photo", {ref});
// On a recipient, after the signed message is available:
files->download(ref, [](TransferResult result) { /* handle this run */ });
auto errors = files->pump();
```

The provider copies sources into an immutable content-hash cache. Receivers require the original authorized signed message, matching single-file manifest, size and BLAKE3. Unsolicited offers are rejected. A complete verified download can relay to other currently authorized readers.

## Discovery and source changes {#sources}

No source hint is required. The provider probes authorized connected peers and switches after refusal, disconnect, source revocation, timeout or invalid content. `setSource(attachmentId, peerId)` prefers the first source; `clearSource()` removes the preference. Every attempt has a fresh nonce; late replies cannot complete a different attempt.

`resumeOnSourceChange=true` reuses complete blocks after the old writer closes its files and saves its native bitfield. The next receiver rehashes claimed blocks against its manifest and requests missing/corrupt blocks. A contradictory manifest discards its partial data. Independent operations never share staging.

Progress callbacks run outside the provider lock from `pump()`. `operationId` stays stable across attempts/restarts; `peerId` and `attempt` identify the current source. `completedBytes` includes `resumedBytes`; `wireBytes` counts new file-block payload in this attempt. Counters are per attempt, not cumulative. Complete cache hits need no progress notification.

## Pause and resume manually {#pause}

```cpp
files->pauseDownload(operationId); // One operation identified by progress or the saved list.
files->pause(ref.id);              // Every run of this attachment, including queued runs.
// Later, after synchronizing permissions:
files->resumeDownload(operationId, [](TransferResult result) { /* new run */ });
```

Pause commits its intent before stopping the receive worker, retains blocks and frees an active slot. The current invocation completes once from `pump()`/`shutdown()` with `success=false` and `error="Download paused"`. Repeated pauses are idempotent. Each resume takes a new callback and waits for the old writer before reusing staging. Manual resume preserves valid blocks independently of the source-change policy.

`resumableDownloads()` lists currently authorized dormant operations with `operationId`, `location`, `paused` and `persistent`. A paused job cannot restart through source reconnects, synchronized controls or ordinary `download(ref, callback)`. Explicit `resumeDownload()` clears its flag only after rights/reference and concurrency checks. Failed checks keep it paused. `cancel(attachmentId)` deletes active/saved operations and their partial data after writers stop.

## Recovery and automatic startup {#restart}

`resumeAfterRestart=true` commits an identity-bound SQLite WAL/FULL journal before receive writes. Reopen the same Engine history, device identity, pinned roots, keys and cache. The journal contains no callbacks or independent authority proof. Missing history/keys defer jobs; revoked rights, removed references or changed roots invalidate them. Only reverified checkpointed blocks are reused; a crash may lose the most recent uncheckpointed work.

`automaticResume=true` lets `pump()` resume unpaused jobs after current rights synchronize and a source gives a positive availability reply, or a complete local file verifies. By default, an authenticated pinned-authority reply must match `Engine::authorizationHead(guild)`. The observation lasts `authorizationFreshness` (5 seconds by default), with refresh halfway through. Disconnect, expiry or a different control head suspends automatic runs while retaining blocks. The authority's provider must support frontier queries; it may have no files or automatic downloads of its own.

For another synchronization implementation, set the trusted `authorizationSynchronized(guild)` callback. Return true only after authenticated control synchronization; connection status, loaded history and elapsed time are insufficient. The callback runs outside the lock and is used only if the captured local frontier remains unchanged. No Sync module link is required.

Use `onAutomaticResume(operationId, result)` for automatic runs in the new process. Recoverable failures end a run once and retain it for later retry. Clean shutdown similarly completes old active callbacks once with a saved-for-restart error. No closure from a previous process is restored. Set `automaticResume=false` for manual scheduling. With `resumeAfterRestart=false`, pauses are runtime-only (`persistent=false`) and expire at shutdown.

## Bounds and cache ownership {#options}

| Option | Default | Meaning |
| --- | --- | --- |
| `maximumConcurrentTransfers` | 16 | Active work; paused jobs free slots |
| `maximumDiscoveryPeers` | 32 | Maximum 256 authenticated peers per operation |
| `maximumSourceAttempts` | 8 | At most the discovery-peer limit |
| `discoveryTimeout` | 1 second | Availability / initial offer deadline |
| `requestTimeout` | 30 seconds | Inactivity deadline refreshed by progress |
| `maximumResumableDownloads` | 1,024 | Persistent active/dormant jobs; maximum 4,096 |
| `automaticRetryMinimum/Maximum` | 1 / 30 seconds | Exponential retry bounds |

One OS-locked provider owns a cache. Never share it between identities or live providers. Legacy catalogs migrate to the pause-aware schema; older binaries reject its versioned marker. There is no automatic quota/eviction for completed objects. Protect the local cache using the application's disk policy. See [limits](doc:limits#files).

## Understand the recovery states {#recovery-flow}

```diagram
{"type":"flow","title":"Saved downloads and manual pause","description":"Automatic startup considers only unpaused jobs. Manual resume checks current rights and capacity; cancellation or known revocation removes the job.","nodes":[{"id":"saved","label":"Saved, unpaused job","x":20,"y":20,"link":"doc:attachments#restart"},{"id":"gate","label":"Fresh rights + available source","x":300,"y":20,"kind":"decision"},{"id":"active","label":"Active download","x":600,"y":20},{"id":"paused","label":"Paused job + retained blocks","x":600,"y":230,"link":"doc:attachments#pause"},{"id":"resume","label":"Explicit resume + rights/slot checks","x":300,"y":230},{"id":"removed","label":"Cancel / known revocation: remove job","x":20,"y":370}],"edges":[{"from":"saved","to":"gate"},{"from":"gate","to":"active","label":"Ready"},{"from":"active","to":"paused","label":"Pause"},{"from":"paused","to":"resume","label":"User resumes"},{"from":"resume","to":"active","label":"Valid"},{"from":"paused","to":"removed"}]}
```

An automatic run waiting for fresh controls is different from a manual pause. Check the saved `paused` flag before deciding to resume; a retry timer or new source never clears it. See [download diagnosis](doc:troubleshooting#downloads) for the corresponding errors and actions.
