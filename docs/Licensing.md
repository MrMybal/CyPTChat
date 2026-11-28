# Licensing and provenance

CyPTChat's original code is MIT, copyright 2026 Cyberalien. Keep `LICENSE` with redistributed sources/binaries. The vendored runtime dependencies use permissive licenses only; their files remain unmodified.

| Component | Pinned source | License | Notice |
| --- | --- | --- | --- |
| SQLite | Official `sqlite-amalgamation-3540100.zip`, 3.54.1 | Public domain, SPDX `blessing` | [sqlite.txt](../third_party/licenses/sqlite.txt) and source header |
| Monocypher | Upstream tag 4.0.2, core plus optional Ed25519 | BSD-2-Clause OR CC0-1.0 | [monocypher.md](../third_party/licenses/monocypher.md) |
| nlohmann/json | Upstream tag v3.11.3, single header | MIT | [json.txt](../third_party/licenses/json.txt) |
| MD4C | Upstream release-0.5.2, parser and entity table | MIT | [md4c.md](../third_party/licenses/md4c.md) |
| CyTransport | External checkout/package | MIT | [CyTransport.txt](../third_party/licenses/CyTransport.txt) |
| CyPSend Core/Blake3 | External checkout/package | MIT | [CyPSend.txt](../third_party/licenses/CyPSend.txt) |
| CyRTC Core | External checkout/package | MIT | [CyRTC.txt](../third_party/licenses/CyRTC.txt) |

SQLite states that its deliverable code is [dedicated to the public domain](https://sqlite.org/copyright.html). Monocypher's bundled license offers either BSD-2-Clause or CC0; use BSD-2-Clause when a conventional permissive license is preferred. JSON's complete MIT notice is included. No GPL/LGPL code is bundled or linked by CyPTChat's default module selection.

`third_party/manifest.json` records exact source URLs and SHA-256 hashes. `tools/vendor.py` is an explicit maintenance tool, never invoked by CMake. Run `python tools/check_vendor.py` to verify hashes without network access. Source checkouts or installed packages supplied by an application are separate inputs: audit their revision and enabled features as part of that application. The default CyRTC dependency disables audio/video unless the parent explicitly selected them; CyPSend's optional modules retain their own permissive notices.

Installation places CyPTChat's license, provenance manifest and bundled notices under `share/CyPTChat`. CyLink packages install their own archives, headers and CMake exports in the same prefix when source dependencies are used with `CYPTCHAT_INSTALL=ON`. Keep any additional notices from optional CyPSend/CyRTC/CyTransport backends that your application enables.

Embedded C entry points are mapped by `src/Vendor/PrivateSymbols.h`; upstream files are unchanged. `tools/generate_private_symbols.py --check` verifies the derived map. CyPSend installation retains its BLAKE3 notice under its own share directory.

The prebuilt offline manual uses CyDoc 0.2.0, pinned to commit `9837f815cdaa67e3206f68e15d04f4700f040dbf`, and its MIT reader components PrismJS/Marked. Its full notices are distributed under `Documentation/DocData/notices`, alongside any generated bundle notice. Only the optional graph reader is enabled; static diagrams need no module. These scripts do not link into C++ targets. Generation sources live under `.CyDocBuild`; CMake only copies the completed manual when `CYPTCHAT_INSTALL_DOCUMENTATION` is enabled.
