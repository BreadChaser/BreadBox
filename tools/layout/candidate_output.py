"""Explicit output files for an unqualified layout candidate."""
from pathlib import Path
import json

ROOT = Path(__file__).resolve().parents[2]


def write(path, records):
    """Write draft records outside the checkout and keep the normal inputs intact."""
    path = Path(path).resolve()
    if path.is_relative_to(ROOT):
        raise ValueError('candidate records must be written outside the checkout')
    with path.open('x') as output:
        json.dump(records, output, indent=2)
        output.write('\n')
