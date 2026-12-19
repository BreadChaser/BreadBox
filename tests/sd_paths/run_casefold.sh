#!/usr/bin/env bash
# Run a host suite with case-insensitive, case-preserving scratch folders like
# the 3DS SD card. This models name lookup, not FAT timestamps or 8.3 aliases.
#   tests/sd_paths/run_casefold.sh bash tests/gba_identity/run.sh
# Requires Linux 6.13+ with tmpfs casefold, user and mount namespaces and chattr.
ulimit -c 0
set -euo pipefail
skip() { echo "casefold: $* (skipped)" >&2; exit 77; }
if [[ ${BB_CASEFOLD_INNER:-} != 1 ]]; then
	for tool in unshare mount chattr setpriv; do
		command -v "$tool" >/dev/null || skip "missing $tool"
	done
	base=$(mktemp -d "${TMPDIR:-${XDG_RUNTIME_DIR:-$HOME}}/bb-casefold.XXXXXXXX")
	trap 'rmdir "$base"' EXIT
	# A denied namespace must not turn a failing test inside it into a skip.
	unshare -rm true 2>/dev/null || skip "user or mount namespaces unavailable"
	unshare -rm env BB_CASEFOLD_INNER=1 BB_CASEFOLD_BASE="$base" bash "$0" "$@"
	exit 0
fi
base=$BB_CASEFOLD_BASE
unset BB_CASEFOLD_INNER BB_CASEFOLD_BASE
mount -t tmpfs -o casefold,size=2g tmpfs "$base" 2>/dev/null || skip "tmpfs casefold unavailable (needs Linux 6.13+)"
export TMPDIR=$base/card
mkdir "$TMPDIR"
chattr +F "$TMPDIR" 2>/dev/null || skip "cannot enable casefold on the scratch folder"
mkdir "$TMPDIR/Saves"
[[ -d $TMPDIR/saves ]] || skip "saves and Saves are distinct here"
rmdir "$TMPDIR/Saves"
echo "casefold: TMPDIR=$TMPDIR (case-insensitive, case-preserving)"
# Drop namespace capabilities so the tests' read-only files still refuse writes.
status=0
setpriv --bounding-set=-all --no-new-privs -- "$@" || status=$?
# Only an unavailable filesystem can skip this optional check.
if ((status == 77)); then echo "casefold: test returned 77 after setup" >&2; exit 1; fi
exit "$status"
