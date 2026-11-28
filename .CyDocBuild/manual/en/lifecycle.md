---
id: lifecycle
title: Lifecycle and local storage
description: Own workers, dispatch callbacks and shut down providers without racing their writers.
section: Operations
order: 90
revision: 2
previous: bridge
next: troubleshooting
---

## Worker and callback ownership {#threads}

The library imposes no application loop. Run Sync/Attachments/RTC `pump()` from host-owned workers, not transport callbacks. Inspect returned diagnostics. Hashing/cache lookups and SQLite work can occupy this worker; keep it separate from UI rendering.

Engine calls are thread-safe. Engine observers execute after commit without its write lock and may call Engine. Bridge notifications run on the caller/pump thread. RTC frame callbacks can run on backend threads and must be brief; enqueue work for decoding/rendering. Unsubscribing cannot recall a callback already copied for dispatch: keep captured objects alive until outstanding dispatches finish.

## Shutdown order {#shutdown}

1. Stop and join the application's pump workers.
2. Unsubscribe UI observers and stop dependent dispatch work.
3. Call attachment/RTC `shutdown()` while Engine and backends still exist.
4. Destroy bridge/synchronizers/adapters before Engine and transport backends.

Do not destroy adapters from their transport callbacks. Attachment shutdown waits for native workers; authorized persistent unfinished jobs survive, while their old callbacks complete once. A paused run has already completed its invocation and retains only metadata/blocks. Resume always registers a callback for the new application lifetime.

## Storage ownership {#storage}

Keep the Engine database, its WAL/SHM, device seed, keys and caches in app-private storage. Back up the durable authority state consistently and never run divergent restored authorities concurrently. File-segment replication shares only segments, with one physical writer per identity namespace.

A cache is identity-bound and exclusively owned by one live provider. Its OS lock is released on shutdown/process death. Reopen recovery requires the same identity, trusted roots, Engine history and keys. The library verifies resumable blocks but does not encrypt completed cache objects at rest or automatically evict them. Set a host disk policy, available-space policy and separate caches for independent applications/identities.
