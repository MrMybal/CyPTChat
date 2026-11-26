# Documentation generation

Sources are in `manual/en` and `manual/fr`. Both editions are required and use identical page and anchor IDs. This workspace is separate from the exported reader.

Use Node.js 22+ and a built [CyDoc 0.1.0 checkout](https://github.com/MrMybal/CyDoc), with its own dependencies installed:

```sh
node .CyDocBuild/build.mjs ../CyDoc
```

The script runs CyDoc build/check and copies the reader dependency notices. It exports `Documentation/Documentation.html`, `DocAI.md` and `DocData/`. Ship that complete directory. Generation is independent of CMake; readers need no Node.js. CMake installs the prebuilt output when `CYPTCHAT_INSTALL_DOCUMENTATION=ON`.

Edit source Markdown rather than generated bundles. Increase each English page's `revision` and update the matching French `sourceRevision` after translation. Keep diagnostics, screenshots and generation logs under ignored `internal/` or the project `build/` directory, outside the human manual.
