"""Refresh pinned permissive sources; never run automatically from CMake."""
import hashlib
import io
import json
import pathlib
import urllib.request
import zipfile
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1] / 'third_party'
ROOT.mkdir(exist_ok=True)
manifest = []

def fetch(url, path, license):
    data = urllib.request.urlopen(url, timeout=60).read()
    target = ROOT / path
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(data)
    manifest.append(dict(path=path, url=url, license=license,
                         sha256=hashlib.sha256(data).hexdigest()))

base = 'https://raw.githubusercontent.com/LoupVaillant/Monocypher/4.0.2/'
for name in ['monocypher.c', 'monocypher.h', 'optional/monocypher-ed25519.c', 'optional/monocypher-ed25519.h']:
    fetch(base + 'src/' + name, 'monocypher/' + name, 'BSD-2-Clause OR CC0-1.0')
fetch(base + 'LICENCE.md', 'licenses/monocypher.md', 'BSD-2-Clause OR CC0-1.0')
fetch('https://raw.githubusercontent.com/nlohmann/json/v3.11.3/single_include/nlohmann/json.hpp',
      'nlohmann/json.hpp', 'MIT')
fetch('https://raw.githubusercontent.com/nlohmann/json/v3.11.3/LICENSE.MIT', 'licenses/json.txt', 'MIT')
for name in ['md4c.c', 'md4c.h', 'entity.c', 'entity.h']:
    fetch('https://raw.githubusercontent.com/mity/md4c/release-0.5.2/src/' + name, 'md4c/' + name, 'MIT')
fetch('https://raw.githubusercontent.com/mity/md4c/release-0.5.2/LICENSE.md', 'licenses/md4c.md', 'MIT')
url = 'https://sqlite.org/2026/sqlite-amalgamation-3540100.zip'
archive = urllib.request.urlopen(url, timeout=60).read()
with zipfile.ZipFile(io.BytesIO(archive)) as z:
    for name in ['sqlite3.c', 'sqlite3.h']:
        data = z.read('sqlite-amalgamation-3540100/' + name)
        target = ROOT / 'sqlite' / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        manifest.append(dict(path='sqlite/' + name, url=url, license='blessing',
                             sha256=hashlib.sha256(data).hexdigest()))
(ROOT / 'licenses/sqlite.txt').write_text('SQLite is in the public domain.\nhttps://sqlite.org/copyright.html\nSee the blessing at the beginning of sqlite3.c.\n')
(ROOT / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
print('Vendored', len(manifest), 'files.')
subprocess.run([sys.executable,str(pathlib.Path(__file__).with_name('generate_private_symbols.py'))],check=True)
