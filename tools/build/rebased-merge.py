#!/usr/bin/env python3
"""The rules of merge-to-trunk.sh --rebased: merge a branch that was only rebased since its full gate.

  rebased-merge.py check BRANCH [PREVIOUS]   prints the previously gated head the merge relies on, or refuses
  rebased-merge.py previous BRANCH           prints the newest earlier head of BRANCH with a green full gate
  rebased-merge.py record HEAD BRANCH PREVIOUS   notes a merged head as pending its full gate
  rebased-merge.py settle                    drops pending merges that a green full gate of trunk now covers

A branch head without a full-gate receipt may merge only when all of these hold:
  (a) a previous head of the branch (PREVIOUS, else the newest one in the branch's reflog with a receipt) has
      an authoritative green full-gate receipt;
  (b) the new head is that series rebased onto trunk: the same number of commits, none a merge, and every
      commit's change identical line for line (file names, removed and added lines; context may differ);
  (c) the new head has a green layout-only receipt (trunk-gate.sh --layout-only PREVIOUS) relying on PREVIOUS;
  (d) trunk is not waiting on a red full gate, and at most two merges are already pending a full gate.
Pending merges live in .trunk-pending.jsonl (ignored) in the checkout that merges.
"""
import datetime
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

PENDING = Path(os.environ.get('TRUNK_PENDING_FILE', '.trunk-pending.jsonl'))
MAX_PENDING = 3   # the first fast merge plus at most two further ones before trunk's full gate is back


def git(*args, check=True):
    result = subprocess.run(['git', *args], capture_output=True, text=True)
    if check and result.returncode:
        raise ValueError(f'git {" ".join(args)}: {result.stderr.strip()}')
    return result.stdout.strip()


def gate(*args):
    """trunk-gate.sh's answer: (ok, output)."""
    result = subprocess.run(['bash', 'tools/build/trunk-gate.sh', *args], capture_output=True, text=True)
    return result.returncode == 0, (result.stdout + result.stderr).strip()


def status(sha):
    ok, output = gate('--status', sha)
    return output.splitlines()[-1] if ok and output else 'none'


def ancestor(a, b):
    return subprocess.run(['git', 'merge-base', '--is-ancestor', a, b]).returncode == 0


def change(commit):
    """A commit's change without context and line numbers: what (b) compares."""
    diff = git('diff', '-U0', '--no-color', '--binary', '--no-ext-diff', commit + '^', commit)
    kept = [line for line in diff.splitlines() if not line.startswith(('index ', '@@'))]
    return hashlib.sha256('\n'.join(kept).encode()).hexdigest()


def series(tip):
    commits = git('rev-list', '--reverse', 'HEAD..' + tip).split()
    if git('rev-list', '--merges', 'HEAD..' + tip):
        raise ValueError(f'{tip[:12]} contains a merge commit; only a linear rebase can merge without a full gate')
    return commits


def previous_head(branch, head, given):
    if given:
        return git('rev-parse', '--verify', given + '^{commit}')
    for sha in git('reflog', 'show', '--format=%H', 'refs/heads/' + branch).split():
        if sha != head and status(sha) == 'green':
            return sha
    raise ValueError(f'no earlier head of {branch} in its reflog has a green full-gate receipt; give it explicitly')


def pending():
    if not PENDING.exists():
        return []
    return [json.loads(line) for line in PENDING.read_text().splitlines() if line.strip()]


def unsettled():
    """Pending merges not yet covered by a green full gate of trunk (or of a later pending head)."""
    entries = pending()
    greens = [entry['sha'] for entry in entries if status(entry['sha']) == 'green']
    head = git('rev-parse', 'HEAD')
    if status(head) == 'green':
        greens.append(head)
    return [entry for entry in entries if not any(ancestor(entry['sha'], green) for green in greens)]


def settle():
    left = unsettled()
    if PENDING.exists():
        PENDING.write_text(''.join(json.dumps(entry) + '\n' for entry in left))
    return left


def check(branch, given=None):
    head = git('rev-parse', '--verify', 'refs/heads/' + branch + '^{commit}')
    if not ancestor('HEAD', head):
        raise ValueError(f'{branch} is not a fast-forward of trunk; rebase it first')
    previous = previous_head(branch, head, given)
    ok, output = gate('--check-for-merge', previous)
    if not ok:
        raise ValueError(f'(a) the earlier head {previous[:12]} has no authoritative green full-gate receipt: {output}')
    old, new = series(previous), series(head)
    if not new or len(old) != len(new):
        raise ValueError(f'(b) {head[:12]} has {len(new)} commits on trunk, the gated series {previous[:12]} has {len(old)}')
    for before, after in zip(old, new):
        if change(before) != change(after):
            raise ValueError(f'(b) commit {after[:12]} does not make the same change as the gated {before[:12]}')
    ok, output = gate('--check-layout', head, previous)
    if not ok:
        raise ValueError(f'(c) {output}')
    left = settle()
    red = [entry for entry in left if status(entry['sha']) == 'red']
    if red:
        listing = '\n'.join(f'  {entry["sha"][:12]} {entry["branch"]} (gated as {entry["relies_on"][:12]})'
                            for entry in left)
        raise ValueError('(d) trunk\'s full gate came back red; only a fully gated fix or revert may merge. '
                         f'Merged without a full gate since the last green trunk:\n{listing}')
    if len(left) >= MAX_PENDING:
        raise ValueError(f'(d) {len(left)} merges already wait for trunk\'s full gate; wait for it')
    return previous


def record(head, branch, previous):
    entry = dict(sha=git('rev-parse', head), branch=branch, relies_on=git('rev-parse', previous),
                 merged=datetime.datetime.now(datetime.timezone.utc).isoformat(timespec='seconds'))
    with PENDING.open('a') as file:
        file.write(json.dumps(entry) + '\n')
    print(f'rebased-merge: trunk {entry["sha"][:12]} is pending its full gate '
          f'({len(unsettled())} merge(s) since the last green trunk)')


def main(argv):
    if len(argv) in (3, 4) and argv[1] == 'check':
        print(check(argv[2], argv[3] if len(argv) == 4 else None))
    elif len(argv) == 3 and argv[1] == 'previous':
        print(previous_head(argv[2], git('rev-parse', '--verify', 'refs/heads/' + argv[2] + '^{commit}'), None))
    elif len(argv) == 5 and argv[1] == 'record':
        record(*argv[2:])
    elif argv[1:] == ['settle']:
        settle()
    else:
        sys.exit(__doc__.split('\n\n')[0])
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main(sys.argv))
    except ValueError as error:
        print('rebased-merge: ' + str(error), file=sys.stderr)
        sys.exit(1)
