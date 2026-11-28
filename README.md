<table width="100%">
  <tr>
    <td width="300" align="left" valign="top">
      <a href="Documentation/Documentation.html#/en/overview">Manual</a><br>
      <a href="https://github.com/MrMybal/CyPTChat">Repository</a><br><br>
      <sub>README</sub><br>
      <a href="README.md">English</a> · <a href="README.fr.md">Français</a>
    </td>
    <td width="400" align="center" valign="middle"><strong>CyPTChat</strong><br><sub>C++20 collaborative messaging</sub></td>
    <td width="300" align="right" valign="top">
      <p><sub>Library license</sub><br><a href="LICENSE"><strong>MIT</strong></a></p>
      <p><sub>Version</sub><br><a href="VERSION.md"><strong>0.1.0</strong></a><br><strong>IN DEVELOPMENT</strong></p>
    </td>
  </tr>
</table>

<h1 align="center">CyPTChat</h1>

A modular C++20 collaborative messaging library for CyLink: signed guild/channel events, delegated permissions, encrypted private messages, SQLite WAL, P2P/shared-folder replication and concrete CyPSend/CyRTC adapters.

> **IN DEVELOPMENT · 0.1.0**
>
> Source library in development. Read the [security contract and current limitations](VERSION.md) before integration.

## About CyPTChat

Use the engine in a native application, service or WebView without adopting a UI framework, capture device or network stack. The application owns its identity keystore, backend, dispatcher and worker lifetime. CyPTChat supplies event authorization, persistence, synchronization, actual attachment transfers and RTC session orchestration.

The three primary modules remain `Core`, `Sync` and `FrontendBridge`. Optional `Attachments` and `RTC` targets contain the concrete adapters. Core and the UI bridge both build without CyTransport, CyPSend or CyRTC. Embedded C entry points are privately prefixed so an application can link its own SQLite, Monocypher or MD4C.

## Features

- **Signed events:** Ed25519 author signatures, HLC display ordering, immutable create/edit/delete/reaction actions and terminal deletion tombstones.
- **Certified RBAC:** guild-owner-signed decisions bind each action to a chained control revision and monotonic decision order. Changing a message timestamp cannot restore revoked rights. Offline proposals remain pending until confirmed.
- **Private channels:** XChaCha20-Poly1305 bodies, sealed recipient keys and automatic key rotation/redistribution after a loss of view rights. Authorization reads use immutable published snapshots.
- **Replication:** real CyTransport streams, sparse state vectors, indexed metadata reconciliation, weighted realtime/viewport/background work, live tail repair after queue pressure and opt-in reconnects.
- **Shared folders:** writer-owned bounded segments, unsigned proposal/authority receipt round trips, checksums, idempotency and interrupted-write recovery.
- **Files and calls:** actual CyPSend transfers with authorized source discovery, automatic failover, verified block resume across sources/restarts, manual pause/resume with durable pause intent, automatic startup after fresh authorization/source readiness, cache relays and signed BLAKE3 references; actual CyRTC sessions with separate voice/camera/screen tracks, room-bound datagrams, glare resolution and revocation enforcement.
- **UI:** reactive callbacks, local JSON-RPC batches, stable `(HLC, messageId)` pagination, indexed attachment lookup and a CommonMark/GFM AST with mentions. No automatic HTML execution.

---

## Installation

CMake 3.24+ and a C++20 compiler are required. With installed dependencies in `CMAKE_PREFIX_PATH`:

```cmake
find_package(CyPTChat 0.1 CONFIG REQUIRED COMPONENTS Core FrontendBridge)
target_link_libraries(MyApp PRIVATE CyPTChat::Core CyPTChat::FrontendBridge)
```

Request `Sync`, `Attachments` or `RTC` only when needed. `CyPTChat::CyPTChat` aggregates the requested/available components. A Core-only package does not resolve network/media dependencies.

Open [Documentation/Documentation.html](Documentation/Documentation.html#/en/overview) from your local checkout for the searchable English/French manual. Keep its complete `DocData` directory alongside it. Reading requires no Node.js or web server.

Start with the [Core-only quickstart](Documentation/Documentation.html#/en/quickstart), continue with the [two-peer tutorial](Documentation/Documentation.html#/en/tutorial), or open [troubleshooting](Documentation/Documentation.html#/en/troubleshooting) for an existing integration. The CyDoc 0.2.0 reader includes guided previous/next links, section-aware search and accessible module/authorization/recovery diagrams.

## Source, build and required libraries

```sh
git clone https://github.com/MrMybal/CyPTChat.git
cd CyPTChat
```

For the default full build, provide sibling checkouts of [CyTransport](https://github.com/MrMybal/CyTransport), [CyPSend](https://github.com/MrMybal/CyPSend) and [CyRTC](https://github.com/MrMybal/CyRTC), or their installed CMake packages. Python 3 is used by the source verification tools.

```sh
cmake -S . -B build/release -G "Visual Studio 17 2022" -A x64
cmake --build build/release --config Release
ctest --test-dir build/release -C Release --output-on-failure
cmake --install build/release --config Release --prefix build/install
```

Existing parent targets are reused. Otherwise the local `CYPTCHAT_CYTRANSPORT_SOURCE_DIR`, `CYPTCHAT_CYPSEND_SOURCE_DIR` and `CYPTCHAT_CYRTC_SOURCE_DIR` checkouts are used; absent/empty paths fall back to `find_package(... CONFIG REQUIRED)`. Defaults point to sibling folders named `CyTransport`, `CyPSend` and `CyRTC`, independently of the checkout location. Configuration never downloads dependencies.

| Option | Default | Purpose |
| --- | --- | --- |
| `CYPTCHAT_BUILD_SYNC` | ON | Transport and shared-folder replication |
| `CYPTCHAT_BUILD_FRONTEND_BRIDGE` | ON | UI facade; depends on Core only |
| `CYPTCHAT_BUILD_ATTACHMENTS` | ON | Concrete provider; requires CyPSend Core/Blake3 and CyTransport |
| `CYPTCHAT_BUILD_RTC` | ON | Concrete provider; requires CyRTC Core and CyTransport |
| `CYPTCHAT_WITH_CYLINK_MEDIA` | ON | Default for both adapter options; explicit adapter options take precedence |
| `CYPTCHAT_BUILD_TESTS`, `CYPTCHAT_BUILD_EXAMPLES` | Top-level ON | Integration/Core tests and standalone demo |
| `CYPTCHAT_INSTALL` | ON | Headers, component exports, archives and notices |
| `CYPTCHAT_INSTALL_DOCUMENTATION` | ON | Prebuilt offline manual under `share/CyPTChat/Documentation` |
| `CYPTCHAT_WARNINGS_AS_ERRORS` | OFF | Strict diagnostics for library sources |

For Core alone, set Sync, FrontendBridge, Attachments and RTC to OFF. For a local UI, leave FrontendBridge ON and disable the other three optional modules. See [module builds](docs/Integration.md).

`tools\build.cmd` builds/tests with MSVC/Ninja; `tools\build-clang.cmd` uses clang-cl. Windows x64 is tested with both toolchains. Android ARM64 is cross-compiled; device runtime and Linux/macOS native execution still require target validation.

## Security and host integration

Pin each guild owner's Ed25519 public key independently. The owner engine certifies decisions in its persistent order; other engines submit author-signed proposals through transport, files or an optional custom authorization callback. HLC timestamps never grant rights. This supports P2P topology without a mandatory server process; confirmation still requires the logical guild authority. Keep proposals visibly pending while it is offline.

Attach `CyPSendProvider`/`CyRtcProvider` to a host backend and to the UI facade when desired. The adapters implement the transfers and sessions; applications select devices/codecs, render frames and run worker `pump()` calls. `CyRtcProviderOptions::configureSession` can attach host-owned CyRTC Audio/Video pipelines before negotiation. No hidden application loop or UI thread is imposed.

---

## License

CyPTChat is [MIT](LICENSE). Keep the complete [third-party notices](third_party/licenses) and the notices of the optional dependency packages you distribute.

| Library · source | License · terms | Use / scope |
| --- | --- | --- |
| [SQLite 3.54.1](https://sqlite.org/) | [Public domain](third_party/licenses/sqlite.txt) | Core persistence; vendored |
| [Monocypher 4.0.2](https://monocypher.org/) | [BSD-2-Clause OR CC0-1.0](third_party/licenses/monocypher.md) | Core signatures and encryption; vendored |
| [nlohmann/json 3.11.3](https://github.com/nlohmann/json) | [MIT](third_party/licenses/json.txt) | Serialization; vendored |
| [MD4C 0.5.2](https://github.com/mity/md4c) | [MIT](third_party/licenses/md4c.md) | Markdown parsing; vendored |
| [CyTransport](https://github.com/MrMybal/CyTransport) | [MIT](third_party/licenses/CyTransport.txt) | Optional networking, Attachments and RTC |
| [CyPSend](https://github.com/MrMybal/CyPSend) | [MIT](third_party/licenses/CyPSend.txt), with its BLAKE3 notice | Optional Attachments Core/Blake3 |
| [CyRTC](https://github.com/MrMybal/CyRTC) | [MIT](third_party/licenses/CyRTC.txt) | Optional RTC Core; devices/codecs selected by the host |
| [CyDoc 0.2.0](https://github.com/MrMybal/CyDoc) | [MIT and reader notices](Documentation/DocData/notices) | Offline manual only; no C++ runtime dependency |

## References and links

- [English manual](Documentation/Documentation.html#/en/overview) · [French manual](Documentation/Documentation.html#/fr/overview)
- [Architecture and authority model](docs/Architecture.md)
- [Wire formats](docs/Protocol.md)
- [Application integration](docs/Integration.md)
- [Licenses](docs/Licensing.md)
- [Source repository](https://github.com/MrMybal/CyPTChat)
- [Issue tracker](https://github.com/MrMybal/CyPTChat/issues)
