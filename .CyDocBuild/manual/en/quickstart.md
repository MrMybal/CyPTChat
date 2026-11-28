---
id: quickstart
title: First local conversation
description: Run a small Core-only example before adding transport or media dependencies.
section: Start here
parent: integration
order: 20
revision: 1
previous: integration
next: authorization
---

## What you will build {#goal}

Create a temporary owner identity, a guild and a text channel, then send and read one confirmed message. This tutorial uses only `CyPTChat::Core`; it does not need a transport backend, an authority service or media devices. Use it to check your application's basic integration before following [the two-peer tutorial](doc:tutorial).

## Run the example {#run}

```steps
{"items":[{"title":"Link Core","body":"Add the CMake configuration below to a small application using your installed CyPTChat package.","result":"CMake resolves only Core and its bundled dependencies.","troubleshooting":"If the package is missing, install CyPTChat first and put that installation prefix in `CMAKE_PREFIX_PATH`. See [build and install](doc:integration#build)."},{"title":"Create the owner and channel","body":"Save the C++ program below as `main.cpp`. The new identity is the pinned owner of this temporary guild.","result":"The guild and channel events are accepted immediately by their owner.","troubleshooting":"Do not substitute another peer's key as the owner while expecting local confirmation. See [pending actions](doc:authorization#decisions)."},{"title":"Send and read","body":"Build and run the program. It checks the message obtained from the local history index.","result":"The program prints `Hello from CyPTChat` and returns zero.","troubleshooting":"An empty history means the create/channel/send sequence has not been accepted or the local reader lacks rights. Follow [message diagnosis](doc:troubleshooting#messages)."}]}
```

```cmake
cmake_minimum_required(VERSION 3.24)
project(ChatQuickstart LANGUAGES CXX)
find_package(CyPTChat 0.1 CONFIG REQUIRED COMPONENTS Core)
add_executable(chat-quickstart main.cpp)
target_link_libraries(chat-quickstart PRIVATE CyPTChat::Core)
```

```cpp
#include <CyPTChat/Core/Engine.hpp>
#include <iostream>

int main() {
    using namespace cyptchat;
    Identity device;
    EngineOptions options;
    options.guildRoots["team"] = device.publicKey();
    Engine engine(std::move(device), options);
    const auto accept = [&](EventPayload payload) {
        return engine.ingest(engine.create("team", std::move(payload))).status == EventStatus::Accepted;
    };
    if (!accept(GuildUpsert{"Team"}) ||
        !accept(ChannelUpsert{{"general", "team", "General"}}))
        return 1;
    (void)engine.sendMessage("team", "general", "Hello from CyPTChat");
    const auto page = engine.historyPage("general", HistoryCursor{}, 10);
    if (page.messages.size() != 1 || page.messages.front().markdown != "Hello from CyPTChat")
        return 2;
    std::cout << page.messages.front().markdown << '\n';
}
```

## Move to persistent application data {#persistent}

This example intentionally creates a fresh identity and in-memory database on every run. For a real application, save/load the device seed through your keystore, keep the same independently trusted guild roots and set `EngineOptions::database` to an app-private file. Never save that database or seed into a shared segment folder. Read [identity ownership](doc:authorization#identity) and [storage lifecycle](doc:lifecycle#storage) before adding peers.
