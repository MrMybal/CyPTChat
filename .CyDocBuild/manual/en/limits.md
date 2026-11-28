---
id: limits
title: Operating limits
description: Understand authority availability, file recovery bounds, RTC topology and host responsibilities.
section: Reference
order: 110
revision: 2
previous: troubleshooting
next: api
---

## Authorization and availability {#authorization}

There is one trusted logical authority per guild, without competing-authority consensus or automatic authority failover. Offline actions are proposals awaiting its decision. A compromised root can grant rights; protect its keystore. Revocations take effect when their certified controls arrive; no immediate delivery is possible across an unreachable partition. Already disclosed plaintext/keys cannot be recalled. Manual file requests use the latest local certified state, so synchronize controls before issuing them.

## Files and recovery {#files}

Source discovery covers authenticated connected peers. Opening Internet connections, address discovery and backend authentication belong to the host; there is no DHT, central source index or simultaneous multi-source striping. Only complete reverified blocks are resumed; incomplete, corrupt or uncheckpointed blocks may need downloading again.

Active work, source attempts and persistent jobs have configurable bounds, with a hard 4,096 persistent-job limit. A full journal rejects additional durable operations rather than evicting older work. Completed-object caches have no automatic quota/eviction. File hashing is synchronous in provider work and can occupy its worker on large files. A cache supports one live provider/identity. The pause-aware schema deliberately prevents downgrade to a binary that would ignore its pause flags.

## History and RTC scale {#scale}

Accepted-history metadata/storage grows with retained history. Startup validates persisted events and rebuilds views in proportion to that history; no fixed accepted-history cap implies neither constant startup time nor a proven large-deployment capacity.

RTC is a peer mesh with one joined voice room per provider and no SFU. Bandwidth/session work increases with participants. Defaults include raw video; applications should choose capabilities, codecs and devices suited to their targets. There is no mandatory capture, codec or UI implementation in Core.

## Host and platform contract {#platforms}

The host supplies persistent device identity/keys, pinned roots, an authenticated network backend, workers and UI dispatch. Local RPC is trusted-only. Cache files need app-private disk protection. The source package is in development; Windows x64 is the exercised native environment. Android ARM64 cross-compilation does not establish device runtime, and Linux/macOS native execution still needs target validation. Real Internet backend conditions, media hardware and independent cryptographic auditing remain deployment work.

Current source changes and issue reporting are available at the [repository](https://github.com/MrMybal/CyPTChat) and [issue tracker](https://github.com/MrMybal/CyPTChat/issues). These constraints are not a claim that every bug is known or absent.
