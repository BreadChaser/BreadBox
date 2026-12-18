#!/usr/bin/env bash
# Every confirm dialog call site has a class in tests/ui_confirm/classes.txt (N ordinary, D destructive).
#
# Ordinary dialogs and pages have no dead time (a release latch only); a destructive one (Reset, Start over, Lose the
# progress, Restore, Put back, a save question, ...) makes A wait UI_GUARD_DESTRUCTIVE_TICKS. The class is the call
# site's choice (ui_confirm_destructive*, ui_confirm, ui_confirm_pick_n*, bb_pause_confirm are D; every other entry
# point is N; every call counts, the same title twice is two lines), so a dialog added without thinking is N, and a new call site fails here until it is listed with its class.
#   bash tests/ui_confirm/check.sh --update     rewrites the table: review the diff, the class column is the review
set -euo pipefail
cd "$(dirname "$0")/../.."
table=tests/ui_confirm/classes.txt
fns='ui_confirm_destructive_action|ui_confirm_destructive|ui_confirm_action|ui_confirm_choice|ui_confirm_notice|ui_confirm_page|ui_confirm_ok|ui_confirm_pick_update|ui_confirm_pick_exit|ui_confirm_pick_n_page|ui_confirm_pick_n|ui_confirm_pick|ui_confirm|bb_pause_confirm'
sites() {
  grep -rnE --include='*.c' --include='*.inc' "\b($fns)[[:space:]]*\(" app platform systems --exclude-dir=core |
    awk -v fns="$fns" '
      { file = $0; sub(/:.*/, "", file); line = $0; sub(/^[^:]*:[0-9]+:/, "", line) }
      line ~ /^[[:space:]]*(static[[:space:]]+|PSX3D_COLD[[:space:]]+|BB_MENU_CODE[[:space:]]+)*(bool|void|int|u32)[[:space:]]+[A-Za-z_][A-Za-z0-9_]*[[:space:]]*\(/ { next }   # a definition
      line ~ /^[[:space:]]*(\/\/|\/\*|\*|#)/ { next }                                                                                  # a comment or a macro
      { rest = line
        while (match(rest, "(^|[^A-Za-z0-9_])(" fns ")[[:space:]]*\\(")) {
          call = substr(rest, RSTART, RLENGTH); sub(/^[^A-Za-z0-9_]/, "", call); fn = call; sub(/[[:space:]]*\($/, "", fn)
          arg = substr(rest, RSTART + RLENGTH); sub(/[,)].*$/, "", arg); gsub(/^[[:space:]]+|[[:space:]]+$/, "", arg)
          cls = (fn ~ /^(ui_confirm_destructive|ui_confirm_destructive_action|ui_confirm|ui_confirm_pick_n(_page)?|bb_pause_confirm)$/) ? "D" : "N"
          print cls " " file " " fn " " arg
          rest = substr(rest, RSTART + RLENGTH) } }' |
    LC_ALL=C sort
}
if [[ ${1:-} == --update ]]; then sites > "$table"; echo "$(wc -l < "$table") call sites written"; exit 0; fi
tmp=${TMPDIR:-/tmp}/ui-confirm-sites.$$
sites > "$tmp"
if ! diff -u "$table" "$tmp"; then
  echo "ui-confirm: a call site is not listed (or its class changed): add it to tests/ui_confirm/classes.txt with its class (N or D)"
  unlink "$tmp"; exit 1
fi
# The two-press questions inside a board (a postcard Replace or Toss: the first press asks, the same button again
# confirms) are not dialog calls: each place that raises one must arm the shared guard (ui_guard_arm) in the next
# lines, and no other file may raise one (a new board has to join this list on purpose).
inline='(^|[^[:alnum:]_])confirm[[:space:]]*=[[:space:]]*true|confirm_replace[[:space:]]*=[[:space:]]*true|confirm_delete[[:space:]]*=[[:space:]]*true'
others=$(grep -rlE --include='*.c' --include='*.inc' "$inline" app platform systems --exclude-dir=core | LC_ALL=C sort | tr '\n' ' ')
if [[ $others != "app/ui/bb_pause.c systems/ps1/savestates.c " ]]; then
  echo "ui-confirm: files that raise an inline two-press question changed ($others): each must arm ui_guard_arm and be listed in this check"; unlink "$tmp"; exit 1
fi
for f in app/ui/bb_pause.c systems/ps1/savestates.c; do
  awk -v f="$f" -v pat="$inline" '
    { line[NR] = $0 }
    END { bad = 0
      for (i = 1; i <= NR; i++) if (line[i] ~ pat) {
        ok = 0; for (j = i; j <= i + 3 && j <= NR; j++) if (line[j] ~ /ui_guard_arm\(/) ok = 1
        if (!ok) { printf "ui-confirm: %s:%d raises a question without ui_guard_arm\n", f, i; bad = 1 } }
      exit bad }' "$f" || { unlink "$tmp"; exit 1; }
done
echo "Confirm dialogs: $(wc -l < "$table") call sites, $(grep -c '^D ' "$table") destructive (A waits 560 ms), the rest ordinary (no dead time) PASS"
unlink "$tmp"
