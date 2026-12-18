#!/usr/bin/env python3
"""Fetch pinned MIT-licensed test data from the author's repository; execute nothing."""
import hashlib
import json
from pathlib import Path
import sys
import urllib.request


def fetch(manifest, destination):
    spec = json.loads(Path(manifest).read_text())
    dest = Path(destination)
    dest.mkdir(parents=True, exist_ok=False)
    for entry in spec['files']:
        # Fixed basenames avoid archive extraction and paths supplied by downloads.
        name = entry['path'].replace('/', '-')
        if name in ('.', '..') or '\\' in name:
            raise ValueError('Invalid basename')
        url = spec['base'] + entry['path']
        with urllib.request.urlopen(url, timeout=30) as response:
            data = response.read(8*1024*1024+1)
        if len(data) > 8*1024*1024 or hashlib.sha256(data).hexdigest() != entry['sha256']:
            raise ValueError('Hash or size mismatch: '+name)
        (dest/name).write_bytes(data)


if __name__ == '__main__':
    fetch(*sys.argv[1:])
