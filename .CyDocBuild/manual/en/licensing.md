---
id: licensing
title: Licenses and distribution
description: Keep the library's and optional components' license notices with your distribution.
section: Reference
order: 130
revision: 2
previous: api
next: ""
---

## Library and components {#components}

CyPTChat's original code is MIT, copyright 2026 Cyberalien. Keep its full LICENSE with redistributed sources/binaries. The application using it chooses its own license subject to all incorporated components' terms.

| Component | License | Scope |
| --- | --- | --- |
| SQLite 3.54.1 | Public domain / blessing | Vendored persistence |
| Monocypher 4.0.2 | BSD-2-Clause OR CC0-1.0 | Vendored cryptography |
| nlohmann/json 3.11.3 | MIT | Vendored serialization |
| MD4C 0.5.2 | MIT | Vendored Markdown parser |
| CyTransport | MIT | Optional networking |
| CyPSend Core/Blake3 | MIT plus its BLAKE3 notice | Optional file transfers |
| CyRTC Core | MIT | Optional real-time sessions |
| CyDoc 0.2.0, PrismJS, Marked | MIT | This offline manual only |

## What to distribute {#distribution}

Keep the full notices under `third_party/licenses` and those installed by selected CyLink packages, including any additional backends/codecs your application enables. CMake installs the library notices under `share/CyPTChat`; optional packages supply their own notices and exports. The source manifest identifies pinned vendored versions.

If distributing this manual, copy `Documentation.html`, `DocAI.md` and the complete `DocData` folder, including `DocData/notices` and the generated bundle notices. The manual has no C++ runtime dependency and needs no Node.js on the reader's machine. Its generation workspace is not part of the installed manual.
