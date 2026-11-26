import { readFile, mkdir, copyFile } from 'node:fs/promises';
import { resolve, dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { spawnSync } from 'node:child_process';

// Generation uses a built CyDoc checkout; the C++ build and installed manual need no Node.js.
const workspace = dirname(fileURLToPath(import.meta.url));
const tool = process.argv[2] || process.env.CYDOC_ROOT;
if (!tool) throw new Error('Usage: node .CyDocBuild/build.mjs <built-CyDoc-checkout>');
const root = resolve(tool);
const metadata = JSON.parse(await readFile(join(root, 'package.json'), 'utf8'));
if (metadata.name !== 'cydoc' || metadata.version !== '0.1.0')
  throw new Error('This manual uses the CyDoc 0.1.0 generation contract');
for (const command of ['build', 'check']) {
  const result = spawnSync(process.execPath, [join(root, 'tools/cli.mjs'), command, join(workspace, 'cydoc.config.json')], { stdio: 'inherit', cwd: workspace });
  if (result.error) throw result.error;
  if (result.status !== 0) process.exit(result.status || 1);
}
const notices = join(workspace, '../Documentation/DocData/notices');
await mkdir(notices, { recursive: true });
for (const [source, name] of [
  ['LICENSE', 'CyDoc.txt'],
  ['node_modules/prismjs/LICENSE', 'PrismJS.txt'],
  ['node_modules/marked/LICENSE.md', 'Marked.md']
]) await copyFile(join(root, source), join(notices, name));
