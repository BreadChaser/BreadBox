"""Apply only the approved relocations to the original 538-path recording."""
from pathlib import Path
import sys

ROOT = "sdmc:/3ds/BreadBox/"
MOVED = {
    "dir.logos": "Cache", "dir.m3u": "Cache", "dir.recordings": "Dev", "dir.bench": "Dev",
    "file.library-index": "Cache", "file.library-txt": "Cache",
    "file.log": "Logs", "file.log.n": "Logs", "file.logo": "Cache", "file.logo.tmp": "Cache",
    "file.update.dev-part": "Dev", "file.rc5-probe": "Dev", "file.sd-bench": "Dev",
    "file.cdtime": "Dev", "file.vram": "Dev", "file.audio-dspout": "Dev",
    "file.audio-core": "Dev", "file.audio-played": "Dev", "file.bench-txt": "Dev",
    "file.bench-tsv": "Dev", "file.bench-md": "Dev", "file.bench-png": "Dev", "file.gb3d-skip": "Dev",
    "file.lut-shader": "Dev", "file.lut-probe": "Dev", "file.index-gpu0": "Dev", "file.index-error-gpu": "Dev",
}
for line in Path(sys.argv[1]).read_text().splitlines():
    label, path = line.split("\t")
    if label in MOVED or label.startswith(("file.notice", "ps1.multi.m3u")) or label.endswith(".recordings"):
        folder = MOVED.get(label, "Logs" if label.startswith("file.notice") else
                          "Dev" if label.endswith(".recordings") else "Cache")
        path = ROOT + folder + "/" + path[len(ROOT):]
    elif label.startswith("gba.cache.") or label == "dir.cache":
        path = path.replace(ROOT + "cache", ROOT + "Cache", 1)
    elif label in ("file.shelf-boxes", "file.shelf-grain"):
        path = path.replace(ROOT + "cache/", ROOT + "Cache/shelf/", 1)
    elif label == "file.last-picture":
        path = path.replace(ROOT + "saves/", ROOT + "Cache/", 1)
    elif label.startswith(("file.shelf-pack", "file.spine-logo")):
        path = path.replace(ROOT + "covers/", ROOT + "Cache/shelf/", 1)
    elif label.startswith(("file.covers-state", "file.covers-thumbs", "file.covers-download")):
        path = path.replace(ROOT + "covers/", ROOT + "Cache/covers/", 1)
    if label == "dir.logos":
        print(f"dir.data\t{ROOT}Cache/Data")
        for state in ("current", "previous", "new", "retired"):
            print(f"dir.data.{state}\t{ROOT}Cache/Data/{state}")
        print(f"file.data.state\t{ROOT}Cache/Data/state.txt")
        print(f"file.data.download\t{ROOT}Cache/Data/download.tmp")
    print(f"{label}\t{path}")
