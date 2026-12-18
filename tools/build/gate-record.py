#!/usr/bin/env python3
"""Structured local CI receipts. Account-local files are not attestations."""
import datetime
import fcntl
import hashlib
import json
import os
import re
from pathlib import Path
import subprocess
import sys

SCHEMA = 2
COMMAND = ['tools/build/container.sh', 'bash', 'tools/build/ci.sh', 'all']
CONTAINER_COMMAND = COMMAND[1:]
PHASES = ['toolchain', 'gates', 'build', 'layout', 'host-tests', 'host-tests-loose']
# A layout-only receipt (merge-to-trunk.sh --rebased): a fresh link and the layout stage of one tree, relying on
# the full receipt of the commit series it was rebased from. Kept in a ledger of its own.
LAYOUT_COMMAND = ['tools/build/container.sh', 'bash', 'tools/build/ci.sh', 'layout-only']
LAYOUT_CONTAINER_COMMAND = LAYOUT_COMMAND[1:]
LAYOUT_LEDGER = '.layout-gate.jsonl'


def git(*args):
    return subprocess.check_output(['git', *args], text=True).strip()


def digest(data):
    return hashlib.sha256(data).hexdigest()


def stamp():
    return datetime.datetime.now(datetime.timezone.utc).isoformat(timespec='microseconds')


def snapshot():
    return git('rev-parse', 'HEAD'), git('rev-parse', 'HEAD^{tree}'), git('status', '--porcelain')


def collect(out, sha):
    phases = (out / 'ci-phases.jsonl').read_text().splitlines()
    if phases != PHASES:
        raise ValueError('incomplete CI phases')
    host = json.loads((out / 'host-tests/summary.json').read_text())
    suites = subprocess.check_output(['bash', 'tools/build/host-tests.sh', '--list'], text=True).splitlines()
    for run in (host, json.loads((out / 'host-tests-loose/summary.json').read_text())):
        if (not suites or run['suites'] != suites or not run['complete'] or
                run['passed'] != len(suites) or run['failed'] != 0 or run['skipped'] != 0):
            raise ValueError('incomplete host suites')
    epoch = int(git('log', '-1', '--format=%ct', sha))
    info = (out / 'BUILD-INFO.txt').read_text().splitlines()
    if info[:2] != ['commit ' + sha, 'SOURCE_DATE_EPOCH ' + str(epoch)]:
        raise ValueError('build source identity mismatch')
    artifacts = {}
    for name in ('BreadBox.elf', 'BreadBox.cxi', 'identity.txt'):
        data = (out / name).read_bytes()
        if not data:
            raise ValueError('empty build artifact: ' + name)
        artifacts[name] = digest(data)
    sums = dict((name, value) for value, name in
                (line.split() for line in (out / 'SHA256SUMS').read_text().splitlines()))
    if any(sums[name] != artifacts[name] for name in ('BreadBox.elf', 'BreadBox.cxi')):
        raise ValueError('artifact digest mismatch')
    return dict(host={key: host[key] for key in ('passed', 'failed', 'skipped')},
                layout='passed', phases=phases, epoch=epoch, artifacts=artifacts)


def validate(record, sha):
    if record.get('schema') != SCHEMA or record.get('authority') != 'ci':
        raise ValueError('no authoritative current-format receipt')
    if record.get('sha') != sha or record.get('result') != 'green':
        raise ValueError('latest receipt is not green')
    if record.get('command') not in (COMMAND, CONTAINER_COMMAND):
        raise ValueError('unexpected CI command')
    if record.get('tree') != git('rev-parse', sha + '^{tree}'):
        raise ValueError('tree does not match commit')
    lock = subprocess.check_output(['git', 'show', sha + ':tools/build/toolchain.lock'])
    if record.get('toolchain') != digest(lock):
        raise ValueError('toolchain lock does not match commit')
    start = datetime.datetime.fromisoformat(record['started'])
    end = datetime.datetime.fromisoformat(record['finished'])
    if start.tzinfo is None or end.tzinfo is None or end < start:
        raise ValueError('invalid receipt times')
    if record['epoch'] != int(git('log', '-1', '--format=%ct', sha)):
        raise ValueError('source epoch does not match commit')
    host = record['host']
    script = subprocess.check_output(['git', 'show', sha + ':tools/build/host-tests.sh'], text=True)
    expected = re.findall(r'^run\s+(\S+)', script, re.M)
    if (not expected or any(type(host[k]) is not int for k in ('passed', 'failed', 'skipped')) or
            host['passed'] != len(expected) or host['failed'] != 0 or host['skipped'] != 0):
        raise ValueError('host suites did not all pass')
    if record['layout'] != 'passed' or record['phases'] != PHASES:
        raise ValueError('required phases did not all pass')
    for name in ('BreadBox.elf', 'BreadBox.cxi', 'identity.txt'):
        value = record['artifacts'][name]
        if len(value) != 64 or any(c not in '0123456789abcdef' for c in value):
            raise ValueError('invalid artifact digest')


def ledgers(name='.trunk-gate.jsonl', variable='TRUNK_GATE_LEDGER'):
    if variable in os.environ:
        return [Path(os.environ[variable])]
    return [Path(line[9:]) / name for line in
            git('worktree', 'list', '--porcelain').splitlines() if line.startswith('worktree ')]


def latest(sha, paths):
    """The newest record for sha across ledgers (by finish time, then ledger order), or None."""
    candidates = []
    for path in paths:
        if not path.exists():
            continue
        newest = None
        for line in path.read_text().splitlines():
            try:
                record = json.loads(line)
                if record.get('sha') == sha:
                    # Legacy records have only date. They can supersede older records,
                    # but cannot authorize a new merge.
                    date = datetime.datetime.fromisoformat(record.get('finished', record.get('date', '')))
                    if date.tzinfo is None:
                        raise ValueError('receipt has no UTC offset')
                    newest = (date, len(candidates), record)
            except (ValueError, AttributeError):
                raise ValueError('malformed ledger: ' + str(path))
        if newest is not None:
            candidates.append(newest)
    return max(candidates, key=lambda row: (row[0], row[1]))[2] if candidates else None


def status(sha):
    """green (an authoritative green receipt), red (the newest receipt failed or is invalid) or none."""
    record = latest(sha, ledgers())
    if record is None:
        return 'none'
    try:
        validate(record, sha)
    except (ValueError, KeyError, TypeError):
        return 'red'
    return 'green'


def check_layout(sha, relies_on):
    """The newest layout-only receipt of sha must be green, for this tree and toolchain, relying on relies_on."""
    record = latest(sha, ledgers(LAYOUT_LEDGER, 'TRUNK_LAYOUT_LEDGER'))
    if record is None:
        raise ValueError('no layout-only receipt for ' + sha)
    if record.get('schema') != SCHEMA or record.get('authority') != 'layout-only' or record.get('result') != 'green':
        raise ValueError('the newest layout-only receipt of ' + sha + ' is not green')
    if record.get('relies_on') != relies_on:
        raise ValueError(f'the layout-only receipt relies on {record.get("relies_on")}, not {relies_on}')
    if record.get('command') not in (LAYOUT_COMMAND, LAYOUT_CONTAINER_COMMAND):
        raise ValueError('unexpected layout-only command')
    if record.get('tree') != git('rev-parse', sha + '^{tree}'):
        raise ValueError('layout-only receipt tree does not match commit')
    lock = subprocess.check_output(['git', 'show', sha + ':tools/build/toolchain.lock'])
    if record.get('toolchain') != digest(lock) or record.get('epoch') != int(git('log', '-1', '--format=%ct', sha)):
        raise ValueError('layout-only receipt toolchain or source epoch does not match commit')
    if record.get('phases') != ['layout-only'] or len(record.get('elf', '')) != 64:
        raise ValueError('layout-only receipt is incomplete')
    print('trunk-gate: ' + sha + ' has a green layout-only receipt relying on ' + relies_on)


def check(sha, for_merge=False):
    record = latest(sha, ledgers())
    if record is None:
        raise ValueError('no receipt for ' + sha)
    if (not for_merge and set(record) == {'sha', 'tree', 'date', 'result'} and
            record['result'] == 'green' and record['tree'] == git('rev-parse', sha + '^{tree}') and
            subprocess.run(['git', 'merge-base', '--is-ancestor', sha, 'refs/heads/trunk'],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0):
        print('trunk-gate: historical green receipt for already-merged ' + sha)
        return
    validate(record, sha)
    print('trunk-gate: ' + sha + ' has an authoritative green receipt')


def run(inside):
    sha, tree, dirty = snapshot()
    if dirty:
        raise ValueError('the tree is not clean; commit or shelve first')
    stub = os.environ.get('TRUNK_GATE_CI')
    command = (CONTAINER_COMMAND if inside else COMMAND) if stub is None else ['bash', '-c', stub]
    record = dict(schema=SCHEMA, authority='ci' if stub is None else 'test', sha=sha, tree=tree,
                  command=command, toolchain=digest(Path('tools/build/toolchain.lock').read_bytes()),
                  started=stamp(), result='red', epoch=int(git('log', '-1', '--format=%ct', sha)),
                  host=dict(passed=0, failed=0, skipped=0), layout='not-run', phases=[], artifacts={})
    out = Path('artifacts')
    if stub is None:
        # These are generated outputs, never reuse a previous run's success.
        for name in ('ci-phases.jsonl', 'host-tests/summary.json', 'host-tests-loose/summary.json', 'BUILD-INFO.txt', 'SHA256SUMS',
                     'BreadBox.elf', 'BreadBox.cxi', 'identity.txt'):
            (out / name).unlink(missing_ok=True)
    env = dict(os.environ, SOURCE_DATE_EPOCH=git('log', '-1', '--format=%ct', sha), PSX3D_COMMIT=sha)
    try:
        rc = subprocess.run(command, env=env).returncode
        if stub is None:
            if (out / 'ci-phases.jsonl').exists():
                record['phases'] = (out / 'ci-phases.jsonl').read_text().splitlines()
            record['layout'] = 'passed' if 'layout' in record['phases'] else 'not-passed'
            if (out / 'host-tests/summary.json').exists():
                summary = json.loads((out / 'host-tests/summary.json').read_text())
                record['host'] = {key: summary[key] for key in ('passed', 'failed', 'skipped')}
        if snapshot() != (sha, tree, ''):
            raise ValueError('HEAD, tree or cleanliness changed during CI')
        if rc:
            raise ValueError('CI exited ' + str(rc))
        if stub is None:
            record.update(collect(out, sha))
        record['result'] = 'green'
    except (ValueError, OSError, KeyError, TypeError, subprocess.CalledProcessError) as error:
        record['failure'] = str(error)
        print('trunk-gate: ' + str(error), file=sys.stderr)
    record['finished'] = stamp()
    path = Path(os.environ.get('TRUNK_GATE_LEDGER', '.trunk-gate.jsonl'))
    with path.open('a') as ledger:
        fcntl.flock(ledger, fcntl.LOCK_EX)
        ledger.write(json.dumps(record, separators=(',', ':')) + '\n')
        ledger.flush()
        os.fsync(ledger.fileno())
    print('trunk-gate: ' + sha + ' ' + record['authority'] + ' ' + record['result'])
    return 0 if record['result'] == 'green' else 1


def run_layout(relies_on, inside):
    """Run the layout-only stage on this clean tree and append its receipt to the layout ledger."""
    sha, tree, dirty = snapshot()
    if dirty:
        raise ValueError('the tree is not clean; commit or shelve first')
    relies_on = git('rev-parse', '--verify', '--end-of-options', relies_on + '^{commit}')
    command = LAYOUT_CONTAINER_COMMAND if inside else LAYOUT_COMMAND
    record = dict(schema=SCHEMA, authority='layout-only', sha=sha, tree=tree, relies_on=relies_on, command=command,
                  toolchain=digest(Path('tools/build/toolchain.lock').read_bytes()), started=stamp(), result='red',
                  epoch=int(git('log', '-1', '--format=%ct', sha)), phases=[], elf='')
    out = Path('artifacts')
    env = dict(os.environ, SOURCE_DATE_EPOCH=str(record['epoch']), PSX3D_COMMIT=sha)
    try:
        rc = subprocess.run(command, env=env).returncode
        if snapshot() != (sha, tree, ''):
            raise ValueError('HEAD, tree or cleanliness changed during the layout stage')
        if rc:
            raise ValueError('layout-only CI exited ' + str(rc))
        record['phases'] = (out / 'layout-only.jsonl').read_text().splitlines()
        record['elf'] = digest((out / 'BreadBox.elf').read_bytes())
        record['result'] = 'green' if record['phases'] == ['layout-only'] else 'red'
    except (ValueError, OSError) as error:
        record['failure'] = str(error)
        print('trunk-gate: ' + str(error), file=sys.stderr)
    record['finished'] = stamp()
    path = Path(os.environ.get('TRUNK_LAYOUT_LEDGER', LAYOUT_LEDGER))
    with path.open('a') as ledger:
        fcntl.flock(ledger, fcntl.LOCK_EX)
        ledger.write(json.dumps(record, separators=(',', ':')) + '\n')
        ledger.flush()
        os.fsync(ledger.fileno())
    print('trunk-gate: ' + sha + ' layout-only ' + record['result'] + ' (relies on ' + relies_on + ')')
    return 0 if record['result'] == 'green' else 1


def main():
    if len(sys.argv) in (3, 4) and sys.argv[1] == '--layout-only' and sys.argv[3:] in ([], ['--inside-container']):
        return run_layout(sys.argv[2], len(sys.argv) == 4)
    if len(sys.argv) == 4 and sys.argv[1] == '--check-layout':
        sha = git('rev-parse', '--verify', '--end-of-options', sys.argv[2] + '^{commit}')
        check_layout(sha, git('rev-parse', '--verify', '--end-of-options', sys.argv[3] + '^{commit}'))
        return 0
    if len(sys.argv) == 3 and sys.argv[1] == '--status':
        print(status(git('rev-parse', '--verify', '--end-of-options', sys.argv[2] + '^{commit}')))
        return 0
    if len(sys.argv) == 3 and sys.argv[1] in ('--check', '--check-for-merge'):
        sha = git('rev-parse', '--verify', '--end-of-options', sys.argv[2] + '^{commit}')
        check(sha, sys.argv[1] == '--check-for-merge')
        return 0
    if sys.argv[1:] not in ([], ['--inside-container']):
        raise ValueError('usage: trunk-gate.sh [--check COMMIT | --check-for-merge COMMIT | --status COMMIT | '
                         '--layout-only RELIES_ON [--inside-container] | --check-layout COMMIT RELIES_ON | --inside-container]')
    return run(bool(sys.argv[1:]))


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (ValueError, OSError, KeyError, TypeError, subprocess.CalledProcessError) as error:
        print('trunk-gate: ' + str(error), file=sys.stderr)
        sys.exit(1)
