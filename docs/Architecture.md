# Architecture

CyPTChat is a library embedded in a host application. Public APIs are C++20; no UI framework, network daemon, device loop or foreign SQLite/JSON header is required by Core.

```mermaid
flowchart TD
    UI[Host native UI or WebView] --> Bridge[FrontendBridge: Core only]
    Bridge --> Core[Core: signed proposals and authority receipts]
    Bridge --> Contract[ISyncProvider / media provider contracts]
    Contract --> Sync[Optional Sync: CyTransport and segments]
    Contract --> Files[Optional Attachments: real CyPSend]
    Contract --> RTC[Optional RTC: real CyRTC]
    Core --> DB[(SQLite WAL projections and immutable events)]
    Sync --> Owner[Pinned guild authority peer/service]
```

## Modules

| Target | Required dependencies | Role |
| --- | --- | --- |
| `CyPTChat::Core` | Standard C++20, Threads, embedded permissive C code | Model, Ed25519/HLC, certified RBAC, SQLite, Markdown, scheduler |
| `CyPTChat::FrontendBridge` | Core | Local reactive facade, generic sync/media contracts, JSON-RPC |
| `CyPTChat::Sync` | Core, CyTransport contract | Framing, reconciliation, history and shared-folder segments |
| `CyPTChat::Attachments` | Core, CyTransport, CyPSend Core/Blake3 | Catalog, authorized fetch negotiation and actual transfers |
| `CyPTChat::RTC` | Core, CyTransport, CyRTC Core | Mesh calls, independent tracks, frame transport and pipeline hook |
| `CyPTChat::CyPTChat` | Selected available modules | Convenience aggregate |

Component exports are separate. `find_package(... COMPONENTS Core)` does not call `find_dependency(CyTransport/CyPSend/CyRTC)`. Private C entry points are prefixed; the installed consumer test supplies its own SQLite, Monocypher and Markdown symbol names to exercise coexistence.

## Authorization

An author signs the canonical immutable event. Its content ID is BLAKE2b-256 of the unsigned author bytes and Ed25519 signature. An event without an authority receipt is a proposal and remains pending; it never enters message projections merely because its HLC appears old enough.

The guild owner's key is pinned by the host. Its engine validates a proposal against **current certified permissions**, reserves a persistent decision order and signs an approval or denial bound to that event ID. Approved control events advance a hash-linked control revision; content receipts bind to the control revision in effect at approval. This preserves sparse content replication: peers need the control chain, not every intermediate message, to verify a selected history window.

Receipts are verified independently of transport. The author cannot replace the event body, reuse an approval for another ID, flip a denial, select a stale role revision or recover rights by backdating HLC. The same event ID receives the same persisted decision. An authority does not certify a second accepted event at an already-used author sequence. Control revisions must link before they apply; missing ancestors/content creates are pending and retried on arrival. Historical projections use authority order, and out-of-order mutations are reconstructed without resurrecting deleted messages.

Permissions union valid guild/channel roles. Issuers need `MANAGE_ROLES` and cannot delegate bits beyond their own rights. Grant chains retain their issuer, fail closed on cycles/depth 32 and lose authority when an upstream issuer's rights disappear. The owner implicitly has all rights. HLC remains useful for display/history ordering and diagnostics; it is never proof that an action predates a revocation.

The owner is a trusted single logical authority, not an elected Byzantine quorum. It can be an ordinary P2P peer or a service behind the same API. While it is unreachable, proposals queue; strict authorization and unrestricted offline confirmation are intentionally not combined. Roots and writer identities must not be cloned into competing offline authorities. A compromised root can grant rights; protecting its key is a host keystore responsibility.

## Private channels and live operations

Private messages encode Markdown, attachment references and thumbnails inside XChaCha20-Poly1305 bodies. Associated data binds guild, channel and key epoch. `ChannelKeyShare` envelopes seal the random key to a recipient's Ed25519-derived X25519 identity. Only authorized channel managers can propose shares and only view-authorized recipients can receive keys. Other members may relay sealed control proofs without learning those keys.

When certified control removes view rights, the owner detects affected private channels and establishes a key-rotation barrier. It advances epochs, generates fresh keys and shares them only with remaining members. New private bodies are refused while the barrier is present. Previously disclosed keys/content remain disclosed. Key material is wiped on replacement/destruction; local generated keys are stored self-sealed.

Current permission snapshots are published as immutable shared state under a brief independent publication lock. RTC datagram gates can check rights without waiting for SQLite replay. Adapters also subscribe to control changes: unauthorized active file transfers are cancelled and media sessions are closed. This enforces a revocation when received; no distributed system can deliver an unreachable partition a revocation instantaneously.

## Storage and replication

SQLite uses prepared statements, WAL for disk databases, FULL synchronous commits, disabled loadable extensions and bounded input sizes. Immutable author bytes and receipt enrichment are distinct concepts: confirming a proposal attaches its signed receipt while preserving its original ID/signature/body. Derived tables include guilds, roles, grants, channels, messages and private-token attachment indexes.

Ordinary events update only affected projections. Signature checks stream persisted bodies during startup; accepted body payloads are not retained in the in-memory event index or message headers. Requested bodies are loaded from SQLite. Out-of-order certified dependencies can trigger recovery replay. Quarantine is bounded independently of accepted history. Stable history queries index `(channel, physical, logical, id)` and use exclusive HLC/ID cursors.

State ranges and author digests are computed from indexed metadata rather than decoding bodies. Network callbacks buffer bounded frames; `pump()` performs authorization, SQLite and scheduling. Control proofs, including opaque key envelopes, go to authorized members. A removed member receives the control prefix through its terminal revocation; authors can recover decisions for their own proposals. Body access otherwise requires current view rights.

Realtime tail repair is separate from background-history policy. If a bounded scheduler is full, periodic reconciliation retries live events after the connection frontier even with `BackfillPolicy::None`. `trackPeer()` enables host-backend reconnect attempts. Ephemeral states expire from the same host-driven pump. Weighted scheduling gives realtime, viewport and background queues eight, four and one slots per cycle.

Segments have one physical writer identity per namespace. The writer may emit its own unsigned proposals and signed authority receipts it issued for other authors. Record digests distinguish proposal and receipt versions of the same immutable ID. Import verifies writer/author/authority signatures and then uses the same Engine path. Never synchronize the SQLite database/WAL; only the dedicated segment directory is shared.

## Lifetime and threads

Attachment discovery and resume live entirely in the optional Attachments module. Its bounded per-download state tracks authenticated probes, positive/negative availability, tried sources and a fresh nonce for each fetch. Preferred-source and discovered-source requests converge on the same CyPSend validation path. Each operation retains isolated staging across its attempts; an explicit draining phase waits for the old worker to close files/save its bitfield before another receiver uses that staging. CyPSend rehashes saved complete blocks before requesting the remainder. Late packets cannot write through a terminated worker, and concurrent operations never share partial files. Terminal cleanup waits for worker completion. Optional progress snapshots use standard C++ types and run outside the provider lock. Verified downloads become durable relay sources under current guild/channel rights. Core, FrontendBridge and RTC have no discovery/resume dependency.

Restart recovery adds an identity-bound SQLite operation journal in the attachment cache, protected by an exclusive OS writer lock. The journal precedes file writes and binds staging to the signed attachment's original message, scope and pinned authority. Authorized unfinished jobs survive normal shutdown, recoverable failure and process termination; their completion callbacks belong only to the current application lifetime. Reopening resolves current Engine history/keys/permissions before exposing or claiming a dormant job. Neither persisted counters nor saved metadata grant view rights. Explicit cancellation, invalidation and success delete checkpoints; cleanup never races a live receive writer. All persistence/locking APIs remain private or public members of the optional Attachments target.

Automatic startup is also contained in Attachments. It queries a fresh applied control frontier from the pinned authority and compares it with Core's generic `authorizationHead()` view. Root authentication, a nonce/stream/deadline match and an expiring observation prevent historical local ACLs or a relay's stale snapshot from declaring synchronization complete. Core gains only a value/query API, with no networking dependency. Any synchronizer may deliver signed controls; a trusted host callback supports alternate synchronization barriers without a Sync link. The scheduler waits for a positive source probe, preserves worker handoff barriers, bounds active work and backs off recoverable failures. Authority disconnect/freshness loss pauses jobs; explicit cancellation/known revocation removes them. App-owned pumping and callbacks remain the only lifecycle/UI integration points.

Manual suspension is a separate persistent user intent within Attachments. It is committed before stopping a receive worker and moving its checkpoint/draining handle out of the active queue. Paused operations release concurrency slots but cannot enter automatic retries or be implicitly replaced by `download()`. Explicit resume first resolves current rights/reference and available capacity, then clears the pause durably and uses the existing writer-completion barrier. Pause completes the current invocation once; callbacks remain per run. Runtime-only providers retain the same behavior until shutdown without creating durable jobs. Schema migration/versioned cache identity prevent an older binary from ignoring the pause flag. No Core, Sync, bridge or RTC interface gains a transfer-lifecycle dependency.

Keep Engine and transport backends alive until adapters/sync/bridge are stopped. Stop host pump threads before destruction; do not destroy adapters from their transport callbacks. Engine observers run after commit without the engine write lock. Frame callbacks run on backend threads and must be brief; UI observers run on the caller/pump thread and should marshal to the application dispatcher. A subscription already copied for dispatch may finish after unsubscribe.
