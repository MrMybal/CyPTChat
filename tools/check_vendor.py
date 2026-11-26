"""Verify committed vendored sources offline against their provenance manifest."""
import hashlib
import json
import pathlib

root = pathlib.Path(__file__).resolve().parents[1] / 'third_party'
entries = json.loads((root / 'manifest.json').read_text())
for entry in entries:
    path = root / entry['path']
    actual = hashlib.sha256(path.read_bytes()).hexdigest()
    if actual != entry['sha256']:
        raise SystemExit('Checksum mismatch: ' + entry['path'])
print('Verified', len(entries), 'vendored source/notice hashes.')
