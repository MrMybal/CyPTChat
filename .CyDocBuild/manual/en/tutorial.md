---
id: tutorial
title: Tutorial — connect two peers
description: Follow a proposal from an authorized second peer to its owner decision and visible history.
section: Guides
parent: sync
order: 50
revision: 1
previous: sync
next: attachments
---

## Prerequisites {#prerequisites}

Start with the [local example](doc:quickstart). Keep its guild `team` and channel `general` on `ownerEngine`, and create a separate `clientEngine` with its own identity and database. Both pin the owner's public key for `team`. Supply authenticated CyTransport backends and sessions whose PeerIds match these two Engines; transport creation and connection addresses belong to your application. The snippets below use these host-owned objects, not a new CyPTChat transport factory.

## Authorize, connect and confirm {#walkthrough}

```steps
{"items":[{"title":"Grant the client a role","body":"On the owner, create the reader/writer role and assign it to `clientEngine.peerId()` using the first snippet.","result":"The owner has certified a role permitting the client to view and send in this guild.","troubleshooting":"An identity match alone does not grant permissions: there is no implicit everyone role. Verify the role and assignment on the owner."},{"title":"Connect synchronization","body":"Construct the two synchronizers, attach their backends and register the existing sessions. Pump both on host workers. Wait for the client to receive the guild, channel and role controls before sending.","result":"The client can resolve the channel and its latest applied authorization frontier.","troubleshooting":"Inspect pump diagnostics, trusted root pins and authenticated PeerIds. A connected socket alone does not mean controls have synchronized."},{"title":"Send from the client","body":"Call `clientEngine.sendMessage()` as shown below. Keep proposals pending in the UI until their owner receipt arrives.","result":"While pumping, the owner certifies the proposal and both histories show the accepted message.","troubleshooting":"If it remains pending, follow the [authorization checks](doc:troubleshooting#messages). Changing HLC does not obtain an approval."},{"title":"Reconnect after interruption","body":"Disconnect the client, keep its identity/database and reconnect the authenticated backend session. Continue pumping to reconcile eligible missing records.","result":"Confirmed history remains local and new owner decisions arrive without recreating identities.","troubleshooting":"Do not clone the owner's seed or SQLite database to make a second authority. Reopen each device's own storage."}]}
```

```cpp
const auto grant = [&](EventPayload payload) {
    return ownerEngine.ingest(ownerEngine.create("team", std::move(payload)));
};
(void)grant(RoleUpsert{{"writer", "team", "Writer", {},
    permissions::VIEW_CHANNEL | permissions::SEND_MESSAGES}});
(void)grant(MemberRoleAssign{clientEngine.peerId(), "writer", true});
```

```cpp
TransportSync ownerSync(ownerEngine, {BackfillPolicy::RecentDays, 7});
TransportSync clientSync(clientEngine, {BackfillPolicy::RecentDays, 7});
ownerSync.attach(ownerBackend);
clientSync.attach(clientBackend);
ownerSync.connect(ownerSession);
clientSync.connect(clientSession);
// Repeat on the host's worker; handle each returned diagnostic.
auto ownerErrors = ownerSync.pump();
auto clientErrors = clientSync.pump();
// Once the client's channel and permission controls are synchronized:
auto proposal = clientEngine.sendMessage("team", "general", "Hello from the second peer");
```

## Observe the result {#observe}

Subscribe to Engine notifications or query `historyPage("general", HistoryCursor{}, 10)` after the owner receipt has arrived. Show a pending proposal separately from accepted history. To add a file, also grant `ATTACH_FILES`, publish and send its signed reference, then use the [attachment provider](doc:attachments#download). For calls, create a voice channel and grant the relevant [RTC rights](doc:rtc#rooms).
