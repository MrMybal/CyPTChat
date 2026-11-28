---
id: integration
title: Integrate the library
description: Choose independent CMake components and create your first Engine.
section: Start here
order: 10
revision: 2
previous: overview
next: quickstart
---


## Choose modules {#modules}

| Component / CMake target | Dependencies | Purpose |
| --- | --- | --- |
| `CyPTChat::Core` | Bundled permissive C libraries, threads | Identity, events, RBAC, storage and Markdown |
| `CyPTChat::FrontendBridge` | Core | UI-neutral events and local JSON-RPC |
| `CyPTChat::Sync` | Core, CyTransport | Network and segment replication |
| `CyPTChat::Attachments` | Core, CyTransport, CyPSend Core/Blake3 | Authorized file transfers |
| `CyPTChat::RTC` | Core, CyTransport, CyRTC Core | Room and media sessions |

```cmake
find_package(CyPTChat 0.1 CONFIG REQUIRED COMPONENTS Core FrontendBridge)
target_link_libraries(MyApp PRIVATE CyPTChat::FrontendBridge)
```

Request additional components explicitly. `CyPTChat::CyPTChat` aggregates the requested/available components. The Core and bridge do not require networking or media packages.

## Build and install {#build}

Use CMake 3.24+ and a C++20 compiler. Put CyTransport, CyPSend and CyRTC checkouts beside CyPTChat, pass their `CYPTCHAT_*_SOURCE_DIR` settings, provide parent targets, or install their CMake packages under `CMAKE_PREFIX_PATH`. Configuration never downloads dependencies.

```sh
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --config Release --parallel 4
cmake --install build/release --config Release --prefix build/install
```

For Core only, set `CYPTCHAT_BUILD_SYNC`, `CYPTCHAT_BUILD_FRONTEND_BRIDGE`, `CYPTCHAT_BUILD_ATTACHMENTS` and `CYPTCHAT_BUILD_RTC` to `OFF`. Retain only FrontendBridge for a local UI. Installation exports headers, archives, component packages and notices. `CYPTCHAT_INSTALL_DOCUMENTATION` controls installation of this prebuilt manual; generation is independent of CMake.

## Create an owner Engine {#engine}

This minimal in-memory example creates a fresh identity and guild for one run:

```cpp
#include <CyPTChat/CyPTChat.hpp>
using namespace cyptchat;
Identity device;
EngineOptions settings;
settings.guildRoots["team"] = device.publicKey();
Engine engine(std::move(device), settings);
(void)engine.ingest(engine.create("team", GuildUpsert{"Team"}));
(void)engine.ingest(engine.create("team", ChannelUpsert{{"general", "team", "General"}}));
auto message = engine.sendMessage("team", "general", "Hello");
```

A real application must retain its seed and set `settings.database` to an app-private persistent file. Other peers pin this owner's public key independently and obtain certified history through synchronization. See [authorization](doc:authorization#identity) before extending the example.

For a complete executable with its expected result, continue to [the first local conversation](doc:quickstart#run). Add networking only after this Core-only check works.

## Explore module dependencies {#module-map}

Every optional CyPTChat component uses Core. FrontendBridge adds no network dependency; Sync, Attachments and RTC also use CyTransport. Attachments additionally uses CyPSend Core/Blake3, and RTC uses CyRTC Core. Each node opens its integration guide.

```graph
{"id":"module-dependencies-graph","title":"CyPTChat module dependencies","controls":"minimal","nodes":[{"id":"core","title":"Core","description":"Signed events, permissions, storage and Markdown; no network or media dependency.","x":660,"y":20,"inputs":[{"id":"used-by","label":"Used by","type":"data"}],"link":"doc:api#core"},{"id":"bridge","title":"FrontendBridge","description":"Native/WebView UI boundary; depends only on Core.","x":330,"y":20,"outputs":[{"id":"core","label":"Core","type":"data"}],"link":"doc:bridge"},{"id":"sync","title":"Sync","description":"Network and segment synchronization; uses Core and CyTransport.","x":330,"y":190,"outputs":[{"id":"core","label":"Core","type":"data"},{"id":"transport","label":"CyTransport","type":"data"}],"link":"doc:sync"},{"id":"attachments","title":"Attachments","description":"Authorized resumable transfers; also uses CyPSend Core/Blake3.","x":330,"y":360,"outputs":[{"id":"core","label":"Core","type":"data"},{"id":"transport","label":"CyTransport","type":"data"}],"link":"doc:attachments"},{"id":"rtc","title":"RTC","description":"Voice, camera and screen sessions; also uses CyRTC Core.","x":330,"y":530,"outputs":[{"id":"core","label":"Core","type":"data"},{"id":"transport","label":"CyTransport","type":"data"}],"link":"doc:rtc"},{"id":"transport","title":"CyTransport","description":"Host-selected authenticated networking; the application owns endpoints and backend lifetime.","x":660,"y":360,"inputs":[{"id":"used-by","label":"Used by","type":"data"}],"link":"doc:sync#network"}],"links":[{"from":["bridge","core"],"to":["core","used-by"]},{"from":["sync","core"],"to":["core","used-by"]},{"from":["attachments","core"],"to":["core","used-by"]},{"from":["rtc","core"],"to":["core","used-by"]},{"from":["sync","transport"],"to":["transport","used-by"]},{"from":["attachments","transport"],"to":["transport","used-by"]},{"from":["rtc","transport"],"to":["transport","used-by"]}]}
```

The graph opens in reading mode. Choose **Explore graph** for pan/zoom, or expand **Text view: nodes and connections** to find a module and follow its links using the keyboard. Escape leaves exploration; the graph never requires native fullscreen.
