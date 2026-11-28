---
id: sync
title: Synchronization
description: Exchange proposals, decisions and history over CyTransport or writer-owned file segments.
section: Guides
order: 40
revision: 2
previous: authorization
next: tutorial
---

## Network replication {#network}

Create TransportSync before local actions that should publish immediately. Attach the host backend and connect authenticated sessions whose PeerIds match Engine identities:

```cpp
TransportSync sync(engine, {BackfillPolicy::RecentDays, 7});
sync.attach(backend);
sync.connect(authenticatedSession);
auto errors = sync.pump(64);
```

Backend/session objects come from your CyTransport integration. Invoke `pump()` regularly from an application worker and handle its diagnostics. Backend callbacks buffer input; they do not run the database work. `trackPeer()` enables reconnects using host-supplied connection addresses. It does not discover Internet endpoints.

## Request history {#history}

`requestHistoryPage(channelId, HistoryCursor{}, limit)` requests a viewport page; accepted limits are 1..1000. Use the returned stable `(HLC, messageId)` cursor to avoid skipping equal-time messages. `BackfillPolicy::None` skips old remote history while preserving live reconciliation and decisions for the author's proposals. It does not mean that current permission controls can be ignored.

Sparse state vectors and indexed metadata reconcile missing eligible records. Weighted realtime/viewport/background work and bounded queues prevent unbounded transmission buffering. `publish()` remains available, but normal Engine changes are published automatically.

## Shared folders {#segments}

```cpp
FileSegmentSync segments(engine, {.directory = segmentDirectory});
auto exported = segments.exportLocal();
auto imported = segments.importSegments();
```

Debounce exports after changes and import after directory notifications/scans. Only the matching physical writer appends its segment namespace. Segments carry author proposals and owner receipts with checksums/signature checks; torn tails recover on later import/export. Keep SQLite files/WAL, seeds and attachment caches outside the shared directory. Do not synchronize the database itself. See the [writer lifecycle](doc:lifecycle#storage).
