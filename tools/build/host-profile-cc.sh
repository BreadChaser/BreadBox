#!/bin/bash
# The cc of BB_HOST_PROFILE=folders_on (tools/build/host-tests.sh): the real compiler with BB_NEW_GAME_FOLDERS=1, the
# folder layout's shipping profile. A suite that already chooses the flag itself (its run script names it, so
# host-tests.sh sets BB_PROFILE_OWN_FLAG; or the command line has it) builds exactly as it does without the profile.
# A command that compiles a source whose folder code calls into another file gets that file too, unless it has it
# (the table below: the dependencies the flag adds, nothing else).
# The real compiler must not be this wrapper (it would exec itself for ever).
[ "$(readlink -f -- "$BB_PROFILE_REAL_CC")" != "$(readlink -f -- "$0")" ] || { echo "host-profile-cc.sh: BB_PROFILE_REAL_CC is this wrapper" >&2; exit 2; }
[ -n "${BB_PROFILE_OWN_FLAG:-}" ] && exec "$BB_PROFILE_REAL_CC" "$@"
for arg; do
	case $arg in -DBB_NEW_GAME_FOLDERS|-DBB_NEW_GAME_FOLDERS=*) exec "$BB_PROFILE_REAL_CC" "$@" ;; esac
	# A test source of a suite whose own scripts choose the flag (a suite another one runs, as system-conformance
	# runs gba-identity's build): built as that suite means it.
	case $arg in */tests/*/*.c) grep -qs BB_NEW_GAME_FOLDERS "${arg%/*}"/*.sh && exec "$BB_PROFILE_REAL_CC" "$@" ;; esac
done
# Only a link (no -c, -S, -E) gets a file; the trigger may be the source or its object (built apart).
for arg; do
	case $arg in -c|-S|-E|-M|-MM) exec "$BB_PROFILE_REAL_CC" -DBB_NEW_GAME_FOLDERS=1 "$@" ;; esac
done
# needs: "<source compiled> <file its folder code needs>", paths from the repository root (BB_PROFILE_ROOT).
needs=(
	"app/ui/postcard_files.c app/services/bb_postcard_scan.c"
	"app/ui/postcard_files.c app/services/bb_paths.c"
	"app/ui/doodle_model.c app/services/bb_paths.c"
	# PlayStation: per-game settings, card, postcard and Continue paths route through the session's folder
	"systems/ps1/gamecfg.c systems/ps1/ps1_folder_calls.c"
	"systems/ps1/ps1_folder_calls.c systems/ps1/ps1_progress_paths.c"
	"systems/ps1/cards.c systems/ps1/ps1_progress_paths.c"
	"systems/ps1/savestates.c systems/ps1/ps1_progress_paths.c"
	"tests/postcard_open_fast/check_ps1.c systems/ps1/ps1_progress_paths.c"
	"systems/ps1/ps1_settings_ui.c tests/common/ps1_profile_fakes.c"
	"tests/postcard_open_fast/check_ps1_autosave.c systems/ps1/ps1_progress_paths.c"
	"systems/ps1/ps1_progress_paths.c app/services/bb_paths.c"
	"systems/ps1/ps1_progress_paths.c app/ui/history.c"
	"systems/ps1/ps1_progress_paths.c app/ui/safefile.c"
)
# A file added for a rule can need another (gamecfg.c -> ps1_folder_calls.c -> ps1_progress_paths.c -> bb_paths.c):
# the table is read again until nothing more is added.
# The .c files the link's own sources #include (quoted includes, followed through every level), by file name.
included=$(python3 -I - "$@" <<'PY'
import os, re, sys
dirs = [a[2:] for a in sys.argv[1:] if a.startswith('-I') and len(a) > 2]
todo = [a for a in sys.argv[1:] if a.endswith(('.c', '.h', '.inc')) and os.path.isfile(a)]
seen, names = set(), set()
while todo:
    f = os.path.realpath(todo.pop())
    if f in seen:
        continue
    seen.add(f)
    for inc in re.findall(r'^\s*#\s*include\s+"([^"]+)"', open(f, errors='replace').read(), re.M):
        for d in [os.path.dirname(f)] + dirs:
            p = os.path.join(d, inc)
            if os.path.isfile(p):
                names.add(os.path.basename(p))
                todo.append(p)
                break
print(' '.join(sorted(n for n in names if n.endswith('.c'))))
PY
)
extra=()
added=1
while [ -n "$added" ]; do
	added=""
	for rule in "${needs[@]}"; do
		read -r have want <<<"$rule"
		stem=${have##*/}; stem=${stem%.c} wstem=${want##*/}; wstem=${wstem%.c}
		found="" present=""
		for arg in "$@" "${extra[@]}"; do
			case ${arg##*/} in "$stem.c"|"$stem.o") found=1 ;; esac
			case ${arg##*/} in "$wstem.c"|"$wstem.o") present=1 ;; esac
		done
		# a source that #includes the file, at any depth (tests/app/host/check.c includes gamecfg.c), counts as having it
		case " $included " in *" $stem.c "*) found=1 ;; esac
		case " $included " in *" $wstem.c "*) present=1 ;; esac
		[ -n "$found" ] && [ -z "$present" ] && extra+=("$BB_PROFILE_ROOT/$want") && added=1
	done
done
[ -n "${BB_PROFILE_DEBUG:-}" ] && echo "profile-cc extra: ${extra[*]##*/} included: $included" >&2
exec "$BB_PROFILE_REAL_CC" -DBB_NEW_GAME_FOLDERS=1 "$@" "${extra[@]}"
