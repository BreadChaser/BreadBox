"""Build a one-cartridge cheat database from generated inputs. GPL-2.0-or-later."""
import hashlib
import json
import pathlib
import shutil
import subprocess
import sys
import zlib

rom, fixture, out = map(pathlib.Path, sys.argv[1:])
data = rom.read_bytes()
system = "Nintendo - Nintendo Entertainment System"
cht = fixture / "cht" / system
dat = fixture / "metadat" / "no-intro"
cht.mkdir(parents=True)
dat.mkdir(parents=True)

name = "BreadBox Cheat Probe (USA)"
revision = name + " (Rev 1)"
(cht / (name + " (Game Genie).cht")).write_text(
    'cheat0_desc = "Patch"\ncheat0_code = "SZAAAP"\n'
    'cheat1_desc = "Extra"\ncheat1_code = "0010:55"\n'
    'cheat2_desc = "Invalid address"\ncheat2_code = "4000:55"\n'
    'cheat3_desc = "Missing compare flag"\ncheat3_code = "SZAAAPPP"\n', encoding="utf-8")


def game(title, roms):
    rows = [f' rom ( name "{title}{suffix}" size {len(content)} crc {zlib.crc32(content):08X} '
            f'sha1 {hashlib.sha1(content).hexdigest()} )\n'
            for suffix, content in roms]
    return f'game (\n name "{title}"\n' + ''.join(rows) + ')\n'


(dat / (system + ".dat")).write_text(
    game(name, [(".nes", data), (".unh", data[16:])]) +
    game(revision, [(".unh", data[16:] + b"1")]), encoding="utf-8")
root = pathlib.Path(__file__).resolve().parents[2]
shutil.copyfile(rom, fixture / "probe.nes")
catalogue = fixture / "catalogue.json"
record = {"name": name, "image": "probe.nes", "header": data[:16].hex(), "timing": "auto",
          "payload_sha256": hashlib.sha256(data[16:]).hexdigest()}
catalogue.write_text(json.dumps([record]), encoding="utf-8")
command = [sys.executable, "-I", root / "tools/cheats/pack.py", "--nes-only", fixture, out,
           "--nes-headers", catalogue]
report = subprocess.check_output(command, text=True)
assert "1 keys, 2 entries" in report, report

for wrong in ({"payload_sha256": "0" * 64}, {"timing": "pal"}, {"name": revision}):
    catalogue.write_text(json.dumps([dict(record, **wrong)]), encoding="utf-8")
    result = subprocess.run(command, capture_output=True, text=True)
    assert result.returncode and "NES catalogue:" in result.stderr, result
