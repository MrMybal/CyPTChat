# Documentation generation

Sources are in `manual/en` and `manual/fr`. Both editions are required and use identical page and anchor IDs. This workspace is separate from the exported reader.

Use Node.js 22+ and a [CyDoc 0.2.0 checkout](https://github.com/MrMybal/CyDoc), with its own dependencies installed. `cydoc.lock.json` pins commit `9837f815cdaa67e3206f68e15d04f4700f040dbf`:

```sh
node .CyDocBuild/build.mjs ../CyDoc
```

The script extracts the pinned Git source into ignored `.cache/`, reuses the checkout's installed dependencies and compiles the reader there. It does not change the external CyDoc checkout. It runs CyDoc build/check and copies the reader dependency notices. The only optional reader is `graph`; static diagrams need no module. It exports `Documentation/Documentation.html`, `DocAI.md` and `DocData/`. Ship that complete directory. Generation is independent of CMake; readers need no Node.js. CMake installs the prebuilt output when `CYPTCHAT_INSTALL_DOCUMENTATION=ON`.

Run `node .CyDocBuild/verify.mjs` after generation for local link/translation, reading-path, search, offline bootstrap and DOM interaction checks. These checks do not take control of the desktop, invoke GitHub Actions or establish native browser/device rendering compatibility.

Edit source Markdown rather than generated bundles. Increase each English page's `revision` and update the matching French `sourceRevision` after translation. Keep diagnostics, screenshots and generation logs under ignored `internal/` or the project `build/` directory, outside the human manual.

Keep all existing page IDs, explicit section anchors, code-line anchors and help routes stable. Navigation uses the public `previous`/`next` metadata independently of the sidebar tree; empty `next` ends a route. `compatibility.json` records the previously published page/anchor contract and is checked by the verifier; do not remove entries to silence a broken link. Keep assistant-specific guidance in `DocAI.md`, outside public page sources and search.
