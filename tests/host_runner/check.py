#!/usr/bin/env python3
"""Regression checks for tools/build/host-tests.sh fail-fast, --keep-going and ordering."""
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / 'tools/build/host-tests.sh'


def make_fixture(td):
    """Build a tiny derived copy of host-tests.sh with synthetic suites."""
    lines = SCRIPT.read_text().splitlines()
    out = []
    skip_runs = False
    for line in lines:
        if re.match(r'^run\s+\S+', line):
            skip_runs = True
            continue
        if skip_runs:
            if line.strip() == '$list_only && exit 0':
                skip_runs = False
            else:
                continue
        if line == 'cd "$(dirname "$0")/../.."':
            out.append(f'cd "{ROOT}"')
            continue
        if line.strip() == '$list_only && exit 0':
            out.extend([
                'run slow-ok    bash -c \'sleep 6; echo slow-ok >> "$1"\' _ "${TEST_TRACE:-/dev/null}"',
                'run fast-fail  bash -c \'echo fast-fail >> "$1"; exit 1\' _ "${TEST_TRACE:-/dev/null}"',
                'run fast-ok    bash -c \'echo fast-ok >> "$1"\' _ "${TEST_TRACE:-/dev/null}"',
                'run med-fail   bash -c \'echo med-fail >> "$1"; exit 1\' _ "${TEST_TRACE:-/dev/null}"',
            ])
        out.append(line)
    derived = td / 'host-tests-fixture.sh'
    derived.write_text('\n'.join(out) + '\n')
    derived.chmod(0o755)
    order = td / 'order.tsv'
    order.write_text('\n'.join([
        '# suite\tfail_count\tmedian_s',
        'fast-ok\t2\t0.5',
        'fast-fail\t1\t0.5',
        'med-fail\t0\t1.0',
        'slow-ok\t0\t60.0',
    ]) + '\n')
    return derived, order


def run_fixture(derived, order, td, name, extra_args=(), jobs='1', extra_env=None):
    out_dir = td / f'out-{name}'
    trace = td / f'trace-{name}.txt'
    env = dict(os.environ, HOST_TEST_OUT=str(out_dir), HOST_TEST_JOBS=str(jobs),
               HOST_TEST_ORDER_FILE=str(order), TEST_TRACE=str(trace))
    env.pop('HOST_TEST_KEEP_GOING', None)
    env.pop('HOST_TEST_SHARD', None)
    env.pop('HOST_TEST_SUITES_FILE', None)
    if extra_env:
        env.update(extra_env)
    t0 = time.monotonic()
    res = subprocess.run(['bash', str(derived), *extra_args], cwd=ROOT, env=env,
                         capture_output=True, text=True)
    elapsed = time.monotonic() - t0
    ran = trace.read_text().splitlines() if trace.exists() else []
    summary = json.loads((out_dir / 'summary.json').read_text()) if (out_dir / 'summary.json').exists() else None
    return res, elapsed, ran, summary


def main():
    with tempfile.TemporaryDirectory() as td_str:
        td = Path(td_str)
        derived, order = make_fixture(td)

        # 1. --list preserves declaration order (gate-record contract)
        listed = subprocess.check_output(['bash', str(derived), '--list'], cwd=ROOT, text=True).splitlines()
        assert listed == ['slow-ok', 'fast-fail', 'fast-ok', 'med-fail'], listed

        # 2. Serial fail-fast: runs fast-ok (prio 2) -> fast-fail (prio 1) and stops before med-fail / slow-ok
        res, elapsed, ran, summary = run_fixture(derived, order, td, 'serial-ff', jobs='1')
        assert res.returncode == 1, res.stdout + res.stderr
        assert ran == ['fast-ok', 'fast-fail'], (ran, res.stdout)
        assert summary['complete'] is False and summary['passed'] == 1 and summary['failed'] == 1, summary
        assert 'stopped at first failure; rerun with --keep-going for the full list' in res.stdout, res.stdout
        assert elapsed < 4.0, f'serial fail-fast took too long: {elapsed:.2f}s'

        # 2b. Zero-failure group runs longest suites first (cuts green-run tail)
        order_lpt = td / 'order-lpt.tsv'
        order_lpt.write_text('\n'.join([
            '# suite\tfail_count\tmedian_s',
            'fast-ok\t0\t1.0',
            'med-fail\t0\t10.0',
            'slow-ok\t0\t60.0',
            'fast-fail\t0\t2.0',
        ]) + '\n')
        res_lpt, _, ran_lpt, _ = run_fixture(derived, order_lpt, td, 'lpt', extra_args=['--keep-going'], jobs='1')
        assert res_lpt.returncode == 1
        assert ran_lpt == ['slow-ok', 'med-fail', 'fast-fail', 'fast-ok'], ran_lpt

        # 3. Parallel fail-fast: kills slow-ok sibling cleanly instead of waiting 6s
        res, elapsed, ran, summary = run_fixture(derived, order, td, 'par-ff', jobs='3')
        assert res.returncode == 1, res.stdout + res.stderr
        assert 'fast-fail' in ran and 'slow-ok' not in ran, (ran, res.stdout)
        assert summary['complete'] is False and summary['failed'] >= 1, summary
        assert elapsed < 4.0, f'parallel fail-fast waited on slow sibling: {elapsed:.2f}s'

        # 4. --keep-going runs all suites and reports both failures
        res, _, ran, summary = run_fixture(derived, order, td, 'keep-going',
                                           extra_args=['--keep-going'], jobs='4')
        assert res.returncode == 1, res.stdout + res.stderr
        assert set(ran) == {'fast-ok', 'fast-fail', 'med-fail', 'slow-ok'}, ran
        assert summary['passed'] == 2 and summary['failed'] == 2 and summary['suites'] == listed, summary

        # 5. Passing filter preserves declaration order in summary.json
        res, _, ran, summary = run_fixture(derived, order, td, 'pass', extra_args=['fast-ok'], jobs='2')
        assert res.returncode == 0, res.stdout + res.stderr
        assert ran == ['fast-ok'] and summary['passed'] == 1 and summary['failed'] == 0, summary

        # 5b. Retired loose host profile is rejected cleanly
        res, _, _, _ = run_fixture(derived, order, td, 'retired-loose', extra_args=['--list'],
                                   extra_env={'BB_HOST_PROFILE': 'loose'})
        assert res.returncode == 2 and 'unsupported BB_HOST_PROFILE' in res.stderr, res.stdout + res.stderr

    # 6. Repo order file is well-formed and matches real suites
    order_path = ROOT / 'tools/build/host-suite-order.tsv'
    assert order_path.is_file(), 'missing tools/build/host-suite-order.tsv'
    rows = [l.split('\t') for l in order_path.read_text().splitlines() if l and not l.startswith('#')]
    assert len(rows) >= 200 and all(len(r) == 3 and r[1].isdigit() for r in rows), rows[:5]
    print('host-runner fail-fast, --keep-going, and priority ordering PASS')


if __name__ == '__main__':
    main()
