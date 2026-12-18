#!/usr/bin/env bash
# Fast-forward trunk to a branch, but only a branch whose head passed the trunk gate.
#
#   tools/build/merge-to-trunk.sh <branch>                       run from the main checkout, on a clean trunk
#   tools/build/merge-to-trunk.sh --rebased <branch> [previous]  a gated branch that was only rebased since
#
# Refuses unless: the current branch is trunk and clean, the branch exists, trunk is an ancestor of
# the branch (a fast-forward; rebase the branch first otherwise), the branch head has a green
# line from tools/build/trunk-gate.sh, and its declared gap-room draws keep trunk above the fail floors.
# Then it runs `git merge --ff-only`. It does not delete the branch or its worktree.
#
# --rebased replaces the head's full-gate receipt by the rules of
# tools/build/rebased-merge.py: an earlier head of the branch (previous, else found in its reflog) passed the
# full gate, the head is that same series rebased with every change identical, the head has a green
# layout-only receipt (trunk-gate.sh --layout-only <previous>) relying on it, trunk's last full gate is not
# red and at most two merges already wait for one. After the merge it runs the program $BB_FULL_GATE_QUEUE
# with the new trunk commit (required: it queues a full gate of trunk) and notes trunk as pending it.
#
# TRUNK_BRANCH overrides the trunk name.
set -euo pipefail
cd "$(dirname "$0")/../.."
trunk=${TRUNK_BRANCH:-trunk}
rebased=0
if [[ ${1:-} == --rebased ]]; then rebased=1; shift; fi
[[ $# -eq 1 || ( $rebased == 1 && $# -eq 2 ) ]] || { echo "usage: merge-to-trunk.sh <branch> | --rebased <branch> [previous]" >&2; exit 2; }
branch=$1
previous=${2:-}
trunk_head=$(git rev-parse HEAD)
refuse() { echo "merge-to-trunk: $*" >&2; exit 1; }

[[ $(git rev-parse --abbrev-ref HEAD) == "$trunk" ]] || refuse "not on $trunk"
[[ -z $(git status --porcelain) ]] || refuse "$trunk is not clean"
[[ $branch != "$trunk" ]] || refuse "the branch is $trunk itself"
head=$(git rev-parse --verify --quiet "refs/heads/$branch^{commit}") || refuse "no branch $branch"
git merge-base --is-ancestor "$trunk" "$head" || refuse "$branch is not a fast-forward of $trunk; rebase it first (and gate it again)"
if [[ $rebased == 1 ]]; then
	[[ -n ${BB_FULL_GATE_QUEUE:-} ]] || refuse "--rebased needs BB_FULL_GATE_QUEUE: the command that queues a full gate of the new trunk"
	previous=$(python3 tools/build/rebased-merge.py check "$branch" ${previous:+"$previous"}) || refuse "$branch cannot merge on its earlier gate"
else
	bash tools/build/trunk-gate.sh --check-for-merge "$head" || refuse "$branch head $head has no authoritative green trunk-gate receipt"
fi
# The gap budget as committed on the branch: base room minus every declared draw must stay above the fail floors.
python3 tools/layout/gap_budget.py merge-check "$head" || refuse "$branch would take the alignment-gap room under a fail floor"
[[ $(git rev-parse HEAD) == "$trunk_head" && $(git symbolic-ref --short HEAD) == "$trunk" && -z $(git status --porcelain) ]] || refuse "trunk changed during receipt check"
git merge --ff-only "$head"
echo "merge-to-trunk: $trunk is now at $(git rev-parse --short HEAD)"
if [[ $rebased == 1 ]]; then
	python3 tools/build/rebased-merge.py record "$head" "$branch" "$previous"
	"$BB_FULL_GATE_QUEUE" "$head" || { echo "merge-to-trunk: $trunk moved to $head but queuing its full gate FAILED; queue it by hand before any further merge" >&2; exit 3; }
else
	python3 tools/build/rebased-merge.py settle   # a fully gated head covers every merge before it
fi
