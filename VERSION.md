# CyPTChat 0.1.0

Modular source release under MIT. The original unsigned-authority prototype is superseded by the certified-decision protocol described below.

Status: **IN DEVELOPMENT**. This repository distributes sources and the offline English/French manual; no standalone chat application is included.

## Implemented

- Independent Core and FrontendBridge; optional Sync, concrete CyPSend Attachments and concrete CyRTC RTC targets. Component-based packages do not discover unrelated dependencies.
- Immutable author-signed events with root-signed approval/rejection receipts, chained control revisions, persistent authority order and idempotent proposal confirmation. HLC does not authorize events.
- Current-state delegation validation, denial after revocation despite malicious backdating, automatic private-channel epoch/key rotation, sealed key redistribution, and published permission snapshots for media checks.
- Incremental indexed projections for ordinary ingestion, sparse historical recovery, payloads loaded from SQLite on demand, bounded quarantine and no fixed accepted-history cap. Startup verifies the persisted log and reconstructs projections.
- Bounded transport queues, indexed metadata reconciliation, automatic publication of proposals/decisions, realtime tail repair after pressure, explicit viewport requests, stable HLC/ID cursors, opt-in reconnect and ephemeral expiry notifications.
- Writer-owned segment proposal/receipt round trips, checksum/signature checks, duplicate suppression and torn-tail recovery.
- Real BLAKE3-verified CyPSend transfers, authenticated connected-source discovery, bounded automatic failover, reverified partial-block resume across sources/restarts, manual pause/resume with durable pause intent and migration, automatic startup gated by fresh synchronized authorization and source availability, backoff/concurrency controls, identity-bound operation journals with exclusive cache ownership, writer-completion barriers, progress snapshots, persistent verified-cache relays, unsolicited-offer rejection, cancellation/timeout and permission revocation enforcement.
- Real CyRTC audio/camera/screen sessions, independent datagram tracks, room tags, incoming permission gates, simultaneous offer resolution, encoded-frame API and host pipeline hook.
- CommonMark/GFM AST with chat mentions and safe URL handling, JSON-RPC batches and attachment lookup independent of the current viewport.
- Private C symbol names prevent collisions with an embedding application's own C libraries.

## Security/availability contract

The pinned guild owner is the trusted authorization authority. It serializes decisions using its own durable database and signs the event ID, decision order, control revision/head and approval flag. A revoked member cannot obtain a new approval by changing HLC. Receipts for content genuinely approved before revocation remain valid historical records; current view rights still gate retrieval/rendering.

This deliberately trades offline confirmation for strict durable authorization: offline authors can create and synchronize proposals, but they are not accepted as messages until the authority decides. P2P does not require a dedicated server executable; the owner can be an ordinary peer or a host service. There is no claim of Byzantine consensus among competing authorities or immediate revocation at an unreachable partition. One authority writer and one device identity per writer are required. Do not clone authority databases/seeds onto simultaneous offline writers.

Already-disclosed plaintext and keys cannot be recalled. On receipt of a certified loss of view rights, the owner blocks new private bodies until rotating affected keys and sends the terminal control history to the removed peer. Media adapters enforce the latest certified rights available locally and stop/reject media once the revocation is received. Control metadata, authors, times and reaction labels remain visible to folder participants; private message bodies and attachment references/thumbnails are encrypted.

The library owns no application loop, physical device or mandatory network backend. Hosts provide transport authentication, scheduling, rendering and optionally capture/codec pipelines. JSON-RPC is a trusted local UI boundary. Size/range/depth/queue limits intentionally reject excess input rather than allocate indefinitely. Accepted-history metadata grows with retained history; event bodies remain on disk and startup validation remains proportional to retained history.

## Compatibility and coverage

Practical limits include connected-peer-only file discovery, one source at a time, at most 4,096 persistent download jobs, no completed-cache quota/eviction, synchronous file hashing on the provider worker, startup work proportional to retained history and one voice room/peer mesh per RTC provider. The host supplies authenticated networking, capture/codecs, disk protection and its application loop. See the [operating guide](Documentation/Documentation.html#/en/limits).

The event envelope now carries an optional authority receipt. Old two-element envelopes decode as proposals, never as confirmed messages. Existing unsigned prototype databases reopen with such entries pending; do not blindly authorize untrusted old history during migration. Control signatures and receipt hashes are not interchangeable with the old HLC-only trust model.

See [Validation.md](docs/Validation.md) for executed toolchains, actual CyPSend/CyRTC integration coverage and platforms that still require a native runtime. No independent cryptographic audit or production backend/device certification is implied by passing these tests.

Report reproducible problems through the [issue tracker](https://github.com/MrMybal/CyPTChat/issues); documented limitations are not a complete bug inventory.
