#!/usr/bin/env bash
# tools/build/hooks-link.sh [OUT]: link this tree with each test-hook patch applied (UI fixture builds,
# -DBB_UI_FIXTURES; the last patch also with Game Boy on), then restore the tree and check that the shipping
# build is the same executable again. A patch that no longer applies or links fails the run: the hooks keep
# all their code and data in the gap pool, so a change that would break the test packages is caught before
# it lands. The patches are not part of this repository: BB_TEST_HOOKS names a directory of <name>.patch files
# (applied in name order). Without it the step is skipped with one line.
# Usage (after make, in the pinned container): [BB_TEST_HOOKS=DIR] bash tools/build/hooks-link.sh [OUT]
set -euo pipefail
cd "$(dirname "$0")/../.."
if [[ -z ${BB_TEST_HOOKS:-} ]]; then
	echo 'hooks-link: skipped (BB_TEST_HOOKS is not set: no test-hook patches to link)'
	exit 0
fi
[[ -d $BB_TEST_HOOKS ]] || { echo "hooks-link: BB_TEST_HOOKS=$BB_TEST_HOOKS is not a directory" >&2; exit 2; }
patches=("$BB_TEST_HOOKS"/*.patch)
[[ -f ${patches[0]} ]] || { echo "hooks-link: no .patch files in $BB_TEST_HOOKS" >&2; exit 2; }
out=${1:-artifacts/hooks-link}
jobs=${BB_BUILD_JOBS:-3}
# BB_HOOKS_DEFS: the build profile's own definitions, kept in every link here (the folder layout: -DBB_NEW_GAME_FOLDERS=1).
defs=${BB_HOOKS_DEFS:-}
elf=build/3ds/BreadBox.elf
mkdir -p "$out"
[[ -f $elf ]] || { echo "hooks-link: $elf missing (run make)" >&2; exit 2; }
[[ -z $(git status --porcelain) ]] || { echo 'hooks-link: the tree is not clean' >&2; exit 2; }
python3 -I tools/build/elf-identity.py "$elf" > "$out/default.identity"
status=0
last=$(( ${#patches[@]} - 1 ))
for index in "${!patches[@]}"; do
	patch=${patches[$index]}
	name=$(basename "$patch" .patch)
	if ! git apply "$patch" 2> "$out/$name-apply.log"; then
		echo "hooks-link: FAIL $name no longer applies to this tree: rebase the hook branch onto it and" \
			"refresh the patch" >&2
		head -5 "$out/$name-apply.log" >&2
		status=1
		continue
	fi
	kinds=(off)
	(( index == last )) && kinds+=(gb)
	for kind in "${kinds[@]}"; do
		gb=0
		[[ $kind == gb ]] && gb=1
		if BB_GAP_TEST_HOOKS_GB="$gb" make -j"$jobs" EXTRA_DEFS="-DBB_UI_FIXTURES${defs:+ $defs}" BB_EXPERIMENTAL_GB="$gb" > "$out/$name-$kind.log" 2>&1; then
			echo "hooks-link: $name ($kind) links"
			# the measured gap room of this link (docs/building.md: a floor changes only with all six links measured)
			grep -a '^Menu layout gaps: ' "$out/$name-$kind.log" | tail -n 1 | sed 's/^/hooks-link:   /' || true
		else
			echo "hooks-link: FAIL $name ($kind) no longer links with this tree (the hooks or this change must move" \
				"code or data to the gap pool; docs/building.md \"When the link says a window is full\"):" >&2
			grep -a -A14 'menu layout:\|ld: .*\(error\|ASSERT\|backwards\)' "$out/$name-$kind.log" | head -24 >&2 ||
				tail -15 "$out/$name-$kind.log" >&2
			status=1
		fi
	done
	git apply -R "$patch"
	[[ -z $(git status --porcelain) ]] || { echo "hooks-link: the tree did not come back after $name" >&2; exit 1; }
done
if [[ -n $defs ]]; then restore=(EXTRA_DEFS="$defs"); else restore=(); fi
make -j"$jobs" "${restore[@]}" > "$out/build-default.log" 2>&1 || { tail -20 "$out/build-default.log" >&2; exit 1; }
python3 -I tools/build/elf-identity.py "$elf" > "$out/default-again.identity"
cmp -s "$out/default.identity" "$out/default-again.identity" ||
	{ echo 'hooks-link: the shipping rebuild after the hook builds is not the same executable' >&2; exit 1; }
echo 'hooks-link: shipping build restored (same executable)'
exit $status
