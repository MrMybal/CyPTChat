---
id: overview
title: CyPTChat
description: Add modular messaging, authorized file transfers and RTC sessions to a C++20 application.
section: CyPTChat
order: 0
revision: 1
---

## Start here {#getting-started}

CyPTChat 0.1.0 is a library in development for native applications, services and WebViews. It supplies signed guild/channel events, certified role permissions, encrypted private messages, SQLite persistence, synchronization and optional CyPSend/CyRTC adapters. Your application owns its interface, network backend, devices, identity store and worker lifetime.

1. Choose the [modules](doc:integration#modules) your application needs.
2. Store one identity per device and pin the [guild authority](doc:authorization#identity).
3. Create an Engine, then connect synchronization and optional providers.
4. Run providers on your worker and dispatch notifications to the UI.

## Find a task {#topics}

| Task | Guide |
| --- | --- |
| Build or consume selected components | [Integration](doc:integration) |
| Understand pending proposals, roles and private keys | [Identity and authorization](doc:authorization) |
| Synchronize over a backend or shared folder | [Synchronization](doc:sync) |
| Download, pause and resume files | [Attachments](doc:attachments) |
| Connect voice, camera and screen tracks | [RTC](doc:rtc) |
| Attach a native UI or WebView | [UI bridge](doc:bridge) |
| Find public entry points | [API map](doc:api) |
| Own workers, shutdown and local storage | [Lifecycle](doc:lifecycle) |

Read the [operating limits](doc:limits) and [licenses](doc:licensing) before distribution. This manual opens directly from local files: keep `Documentation.html` beside the complete `DocData` directory. Search, page navigation and English/French switching work without a web server.
