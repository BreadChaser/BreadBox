# State replay check

A PS1 save state must continue exactly like the game that made it. `check.py`
runs each scene's state for N frames, then the same frames with a save and a
load before each of 20 points, and once more from a state loaded in a fresh
process; every frame after each point must match the uninterrupted run
(picture, sound, guest RAM, VRAM, CPU cycle and the whole serialized state).

    bash tools/state-replay/build.sh <out>        # ARM simulator core, runner, runner-app
    python3 tools/state-replay/check.py scenes.json --runner <out>/runner-app \
        --qemu qemu-arm --options options.ini --out <dir>

`runner-app` saves and loads through the app's own path (`systems/ps1/statefile.c`,
`state_ext.c`) and applies the app’s disc timing overrides. `runner` calls the
core directly. `scenes.json` lists
`{"name", "cue", "state", "keys"?}`; games and states are not in the repository.
`NO_STATE_EXT=1` runs `runner-app` without `state_ext.c`.
