"""Namespace embedded C entry points without modifying any upstream source file."""
from pathlib import Path
import re
import sys

root=Path(__file__).resolve().parents[1]
sources=[root/'third_party/sqlite/sqlite3.h',root/'third_party/monocypher/monocypher.h',root/'third_party/monocypher/optional/monocypher-ed25519.h']
names={'md_parse','entity_lookup','sqlite3_version','sqlite3_temp_directory','sqlite3_data_directory'}
for path in sources:
    names.update(re.findall(r'\b((?:sqlite3_|crypto_)[A-Za-z0-9_]+)\s*\(',path.read_text(encoding='utf-8')))
text='#pragma once\n/* Generated private C symbol prefixes. Do not install or expose to consumers. */\n'
text+=''.join('#define '+name+' cyptchat_private_'+name+'\n' for name in sorted(names))
target=root/'src/Vendor/PrivateSymbols.h'
if '--check' in sys.argv:
    if not target.exists() or target.read_text()!=text: raise SystemExit('Regenerate src/Vendor/PrivateSymbols.h')
else:
    target.parent.mkdir(parents=True,exist_ok=True)
    target.write_text(text)
print('Verified private symbol map:',len(names),'entries')
