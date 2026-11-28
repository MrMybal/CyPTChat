import { readFile, mkdir, realpath, symlink, access } from 'node:fs/promises';
import { resolve, dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { spawnSync } from 'node:child_process';

export const workspace = dirname(fileURLToPath(import.meta.url));
export const lock = JSON.parse(await readFile(join(workspace, 'cydoc.lock.json'), 'utf8'));
export const cachedToolchain = join(workspace, '.cache', `cydoc-${lock.commit}`);

export function run(command, args, options = {}) {
  const result = spawnSync(command, args, { stdio: 'inherit', ...options });
  if (result.error) throw result.error;
  if (result.status !== 0) throw new Error(`${command} exited with status ${result.status}`);
  return result;
}

// Build the pinned reader in this application's private workspace. The external checkout,
// including any uncommitted edits, remains untouched; dependencies are reused through a junction.
export async function prepareToolchain(checkout) {
  const root = resolve(checkout);
  const archive = join(workspace, '.cache', `cydoc-${lock.commit}.tar`);
  await mkdir(cachedToolchain, { recursive: true });
  run('git', ['-C', root, '-c', `safe.directory=${root}`, 'archive', '--format=tar',
    `--output=${archive}`, lock.commit, 'package.json', 'tsconfig.json', 'LICENSE', 'src', 'tools', 'web']);
  run('tar', ['-xf', archive, '-C', cachedToolchain]);
  const metadata = JSON.parse(await readFile(join(cachedToolchain, 'package.json'), 'utf8'));
  if (metadata.name !== lock.name || metadata.version !== lock.version)
    throw new Error('The pinned CyDoc source does not match cydoc.lock.json');
  const dependencies = join(root, 'node_modules');
  await access(join(dependencies, 'typescript', 'bin', 'tsc'));
  const target = join(cachedToolchain, 'node_modules');
  try {
    if ((await realpath(target)).toLowerCase() !== (await realpath(dependencies)).toLowerCase())
      throw new Error('The private toolchain already uses another dependency directory');
  } catch (error) {
    if (error.code !== 'ENOENT') throw error;
    await symlink(dependencies, target, process.platform === 'win32' ? 'junction' : 'dir');
  }
  run(process.execPath, [join(dependencies, 'typescript', 'bin', 'tsc'), '-p', join(cachedToolchain, 'tsconfig.json')]);
  return cachedToolchain;
}
