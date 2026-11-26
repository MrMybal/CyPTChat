---
id: authorization
title: Identity and authorization
description: Persist identities, pin guild owners and apply certified RBAC and private-channel keys.
section: Guides
parent: integration
order: 20
revision: 1
---

## Persist and pin identities {#identity}

Store one persistent 32-byte seed per device in the host's keystore. Set `EngineOptions::guildRoots` from trusted application configuration; never accept an unknown root merely because a remote genesis event claims it. The transport must authenticate exactly the Engine public key as its 32-byte PeerId.

Each guild has one trusted logical authority. Its Engine serializes and signs approval/denial receipts using durable single-writer state. Do not run concurrent clones of its database or seed. A device identity likewise belongs to one writer.

## Pending and accepted actions {#decisions}

`sendMessage()` creates, signs and ingests an event. On a non-owner peer, an unavailable authority leaves it pending; the event is not projected as an accepted message. Keep the pending state visible until an Engine notification reports its decision. HLC is for display/order diagnostics and cannot prove authorization before revocation.

TransportSync and FileSegmentSync exchange proposals and signed decisions. Alternatively, set `EngineOptions::authorize` to a trusted host route returning `owner.authorize(proposal)` or `nullopt` while unavailable. Engine verifies the receipt against the pinned root in every case.

## Roles and private channels {#rights}

Permissions combine valid guild/channel roles. Delegation requires `MANAGE_ROLES`, cannot exceed the issuer's rights, and loses validity when upstream rights disappear. Cycles and chains beyond the bounded depth fail closed. The owner has all rights.

Private message bodies use XChaCha20-Poly1305, with sealed recipient key shares. Losing view rights triggers an owner key-epoch rotation and distribution to remaining readers. Already disclosed plaintext and old keys cannot be recalled. Metadata such as authors and times remains visible to segment participants.

## Revocation during operation {#revocation}

Adapters check current certified local rights and stop/reject unauthorized traffic once controls arrive. Disconnected peers cannot instantly learn remote revocations. Automatic saved downloads use a fresh authority frontier or a trusted host synchronization gate; explicit manual requests require the host to synchronize controls first. See [attachment recovery](doc:attachments#restart) and [limits](doc:limits#authorization).
