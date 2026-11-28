import { mkdir, copyFile } from 'node:fs/promises';
import { join } from 'node:path';
import { workspace, prepareToolchain, run } from './toolchain.mjs';

// Generation uses a built CyDoc checkout; the C++ build and installed manual need no Node.js.
const tool = process.argv[2] || process.env.CYDOC_ROOT;
if (!tool) throw new Error('Usage: node .CyDocBuild/build.mjs <CyDoc-checkout-with-dependencies>');
const root = await prepareToolchain(tool);
for (const command of ['build', 'check']) {
  run(process.execPath, [join(root, 'tools/cli.mjs'), command, join(workspace, 'cydoc.config.json')], { cwd: workspace });
}
const notices = join(workspace, '../Documentation/DocData/notices');
await mkdir(notices, { recursive: true });
for (const [source, name] of [
  ['LICENSE', 'CyDoc.txt'],
  ['node_modules/prismjs/LICENSE', 'PrismJS.txt'],
  ['node_modules/marked/LICENSE.md', 'Marked.md']
]) await copyFile(join(root, source), join(notices, name));
