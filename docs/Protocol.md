# Protocol and segment format

## Author event and receipt

Unsigned author bytes are canonical definite CBOR:

```text
["CyPTChat/event/1", guildId, authorKeyHex,
 [physicalMilliseconds, logicalCounter], authorSequence, eventKind, payload]
```

The author signs these bytes with RFC 8032 Ed25519. The content ID is `BLAKE2b-256(unsignedBytes || authorSignature)`.

Current envelope:

```text
[unsignedEvent, authorSignatureBytes, authorityReceiptOrNull]
authorityReceipt = [decisionOrder, controlRevision, controlHeadId, approved, rootSignatureBytes]
```

Root signature domain:

```text
["CyPTChat/authority/2", guildId, eventId, isControl,
 decisionOrder, controlRevision, controlHeadId, approved]
```

For approved control, revision increments and head names the previous control ID. For approved content, revision/head name the current control state. Denials do not advance control state. Decision order is positive, unique and monotonically allocated per guild, including denials. The owner validates current rights before signing; HLC is excluded from the authority's ordering decision. Altering HLC changes the author ID and invalidates any existing receipt.

Two-element legacy envelopes decode without confirmation. Current three-element envelopes require canonical re-encoding equality. Invalid signatures never enter storage. Root pins are not learned from the event stream.

| Kind | Payload |
| --- | --- |
| 0 GuildUpsert | `[name]` |
| 1 ChannelUpsert | `[id,guild,name,kind,private,keyEpoch]` |
| 2 RoleUpsert | `[id,guild,name,channelScope,permissions]` |
| 3 MemberRoleAssign | `[memberPublicKeyHex,roleId,assigned]` |
| 4 MsgCreate | `[channel,bodyBytes,encrypted,keyEpoch,hasAttachments]` |
| 5 MsgEdit | `[messageId,channel,bodyBytes,encrypted,keyEpoch,hasAttachments]` |
| 6 MsgDelete | `[messageId,channel]` |
| 7 ReactionToggle | `[messageId,channel,emoji,enabled]` |
| 8 ChannelKeyShare | `[channel,recipientKeyHex,epoch,sealedEnvelope]` |

Plain body is `[markdown, attachments]`; an attachment is `[id,blake3HashHex,name,mime,size,thumbnailBytes]`. Limit: 1 MiB/event, 256 KiB Markdown, 32 attachments, 16 KiB/thumbnail. Private bodies are `nonce[24] || mac[16] || ciphertext`, with associated CBOR `['CyPTChat/body/1',guild,channel,epoch]`. Key envelopes prepend ephemeral X25519 public bytes[32]; key context is `CyPTChat/channel-key/1/<channel>/<epoch>`. KDF domain is `CyPTChat/sealed/1/` plus ephemeral key hex, recipient Ed25519 key hex and context, keyed by the X25519 result. All-zero shared secrets are rejected.

## Chat stream

Outer protocol remains `cyptchat/1.0`; receipt-capable envelope semantics are required by this source release. Each frame is `uint32_le length || CBOR`, 1..2 MiB, definite containers, maximum depth 24. No CBOR tags, floats or indefinite containers are accepted.

| Tag | Frame |
| --- | --- |
| 0 | `[0,{author:[[first,last],...]},{author:eventIdDigest}]` |
| 1 | `[1,encodedEventBytes]` |
| 2 | `[2,channel,[beforePhysical,beforeLogical],limit,optionalBeforeId]` |
| 3 | `[3,guild,channel,ephemeralKind,value,expiresUnixMs]` |
| 4 | `[4,eventId]` (authenticated receipt acknowledgement) |

Author digests hash binary accepted event IDs in `(author,sequence,id)` order. They are reconciliation hints, not replacements for event/receipt verification. Inclusive sequence ranges retain holes from selective history. Requested pages include their creates/mutations and required control history. A stable cursor supplies both HLC and message ID; the legacy HLC-only request remains exclusive on timestamp. Limits are 1..1,000 records/page.

Ephemeral kinds are typing=0, presence=1 and voice=2. They rely on the authenticated transport peer, have at most 60 seconds TTL, and never enter the event log. Expiry produces `expired=true` in the C++ handler. The transport PeerId bytes must equal the chat Ed25519 public key.

## Attachment fetch

`cyptchat/attachment/1` carries bounded 32 KiB control frames using the same length prefix:

| Tag | Frame |
| --- | --- |
| 0 | `[0,randomRequestHex,attachmentId,blake3Hash,size]` fetch |
| 1 | `[1,requestHex,reason]` source refusal |
| 2 | `[2,randomProbeHex,attachmentId,blake3Hash,size]` availability query |
| 3 | `[3,probeHex,availableBool]` availability reply |
| 4 | `[4,randomQueryHex,guild]` applied authorization-frontier query |
| 5 | `[5,queryHex,guild,revision,controlHeadEventId]` authority-frontier reply |

The actual file is transferred by CyPSend on its native streams. Its offer name is `cyptchat/<requestHex>/<hash>`. Probe replies and refusals must match the authenticated peer, nonce and control stream. Every fetch attempt uses a new 16-byte random nonce; probe and attempt nonces are distinct. Availability is advisory and is rechecked for fetch. Unauthorized and missing/corrupt content receive the same negative availability reply. Requests are sent only to currently authorized connected peers, with bounded fanout/attempt counts and deadlines. Silent legacy fetch-only peers can receive one direct fetch after discovery expires; fetch tags 0/1 remain unchanged.

Automatic restart additionally binds each frontier reply to its live pinned-authority session, current query nonce, guild, control stream and request deadline. Relays, old nonces and unsolicited responses cannot release its gate. The authority replies only with a frontier whose current control proof is visible to the requester; zero revision/empty head is a non-ready answer. The client requires that exact applied revision/event ID in its own Engine. The gate is never persisted. Default observations live 5 seconds and are refreshed halfway through that interval; loss/expiry or a mismatched applied head pauses automatic fetching. An explicit trusted host synchronization callback can replace this transport-specific freshness observation without linking the Sync module.

Automatic runs require a positive source-availability reply and do not use preferred-source/legacy direct-fetch shortcuts. Source disappearance or transient failure returns the job to its durable state with bounded exponential backoff. New sessions/control synchronization wake it. Active slots and authorization queries respect the pump/concurrency bounds. Cancellation or known local loss of view rights removes the job rather than scheduling another automatic run.

Only a pending request with matching authenticated sender, name, hash, size and single-file shape is accepted. The provider checks the signed message reference and local/remote current view rights. It independently checks received manifest and final content BLAKE3/size before completion, regardless of the remote manifest's claims. Cache destinations use content hashes and random staging tokens, never the untrusted display name. Sources and authorization contexts persist in one catalog database.

Failover changes the active attempt/nonce and cancels the old transfer. Stale control replies/offers are ignored/rejected. Verified downloaded copies can answer probes/fetches using the same current-rights checks and persistent catalog as published sources. No availability announcement grants authorization. Local revocation/cancellation ends all attempts; a revoked source may be replaced by another authorized source.

Resume uses CyPSend's native bitfield exchange, without adding an attachment wire tag. One operation retains its random staging namespace across attempts while every network request keeps a fresh nonce. The next receiver is accepted only after the old receiver publishes completion (part files closed and resume state saved). `verifyPartialDataOnResume` and `verifyFilesAfterTransfer` are always enabled. CyPSend validates partial content hash/size/block layout and rehashes claimed blocks against the next manifest; only verified blocks enter its resume bitfield. Normal source filenames are the content hash. The adapter also checks the signed reference against the manifest and final file; contradictory manifests discard the attempt's partial state. A fully committed staged file can be reused without retransmitting file payload.

Separate operations never share staging, including concurrent requests for the same attachment. With source-change resume disabled, each source attempt within a run uses fresh staging. Durable restart resume remains an independent local policy and adds no wire tag.

When restart resume is enabled, the cache's SQLite `downloads` journal commits `(operation,attachment,hash,size,guild,channel,message,root,staging,paused)` before a receive worker can write data. A staging reset is journaled before handing it to another worker. The cache is identity-bound and has one OS-locked live owner. On restart, the provider re-resolves the original signed message and current view rights under the pinned root; missing history/keys defer availability and invalid/revoked references are removed. Checkpoints contain no authority proof of their own. Each network attempt still gets fresh probe/request nonces, even when its local operation ID survives restart.

Manual pause is a local policy and adds no wire tag. Its integer `paused=1` is durably committed before cancelling the receive worker and moving the job to the dormant queue. Automatic authorization/source work excludes paused jobs; a regular download request cannot replace or implicitly resume them. Only explicit `resumeDownload()` clears the flag after validating current rights/reference and capacity. Native writer completion and block rehash barriers still apply. The pause-aware catalog uses `user_version=2` and owner marker `CyPTChat/attachments-cache/2/<devicePeerId>`. Legacy catalogs migrate transactionally with unpaused defaults. Unknown future versions/identity markers are rejected, and invalid pause values are purged rather than interpreted as permission to restart. The versioned marker also prevents pre-pause binaries from accepting the cache.

Clean shutdown and recoverable network/storage failure preserve authorized unfinished checkpoints. Explicit cancellation, success, reference invalidation and known recipient revocation remove their records and clean staging after the writer stops. Unexpected process death releases the cache lock; SQLite recovers committed metadata and CyPSend rehashes checkpointed blocks against the next manifest. Uncheckpointed/torn/corrupt blocks are requested again. No application callback is persisted: automatic runs use the current `onAutomaticResume` handler; explicit runs receive a new callback through `resumeDownload()` or `download()`. Unreferenced random staging directories are removed only within the verified incoming cache namespace.

## RTC routes

Each room/track route is `cyptchat/rtc/1/<BLAKE2b-256(guild + newline + channel + newline + trackNumber)>`. Native CyRTC negotiation is preserved through a mapped session/stream; room and track routing are outside the CyRTC payload format.

Voice/camera/screen reserve three configurable datagram channels (default 0x60..0x62). Every datagram prepends the first 16 bytes of BLAKE2b of its route; the adapter subtracts that overhead from MTU and rejects mismatched room/track tags. Current certified rights gate incoming media before the handler/pipeline. Simultaneous offers use deterministic peer-ID glare resolution. Keep the three datagram channels disjoint from other host protocols.

## Segments

Filename: `author_<writerPublicKeyHex>_<timeBucket>_<part>.cypseg`. Default bucket is `physicalMs / 3,600,000`; part increases at the configured size (16 MiB default).

| Offset | Bytes | Header field |
| --- | --- | --- |
| 0 | 8 | `CYPSEG1` and NUL |
| 8 | 32 | Physical writer public key |
| 40 | 8 | Bucket duration ms, uint64 little-endian |
| 48 | 8 | Bucket index, uint64 little-endian |
| 56 | 4 | Part, uint32 little-endian |

Record: `uint32_le encodedLength || encodedEvent || BLAKE2b-256(encodedEvent)[32]`. The event must be authored by the writer or carry a receipt signed by that writer; Engine then verifies that receipt against the independently pinned guild root. Bucket, filename, signature, canonical encoding and digest are checked. A partial header/tail is deferred, while a damaged complete record is reported. The sole local writer repairs its torn tail before appending. Proposal and receipt encodings of one ID are separate records and import idempotently enriches the event.

One device owns each writer identity. Local OS locking prevents concurrent local writers; cloning a seed on separate offline devices violates ownership and cannot be made conflict-free by a file format. Retained history requires storage proportional to its bytes; grouping avoids one-file-per-message overhead. Ignore `.writer_*.lock`, `*.db`, `*.db-wal`, `*.db-shm` in shared folders.
