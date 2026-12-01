#!/bin/bash
# one swarm job: ./audit_job.sh GAME_DIR_NAME ROUTE CHECKPOINT "KEY|KEY" [survey frames]   (job folder holds core.so bios/ db.bbc routes/ games/)
set -u
game="$1"; route="$2"; ck="$3"; keys="$4"; survey="${5:-}"
mkdir -p out
cue=$(ls "${GAMES:-games}/$game"/*.cue | head -1)
if [ -n "$survey" ]; then
  python3 shot.py core.so bios "$cue" "routes/$route" "out/$game-%d.ppm" "$survey"
fi
python3 cheat_audit.py --core core.so --bios-dir bios --disc "$cue" --route "routes/$route" --checkpoint "$ck" \
  --db db.bbc --keys "$keys" --out "out/$game.jsonl" --jobs "${JOBS:-6}" --window 60 ${EXTRA:-} 2> "out/$game.log"
