#!/usr/bin/env python3
"""Run test ROMs in Mesen2's source-built headless Lua test runner."""
import json
import hashlib
import os
import pathlib
import re
import subprocess
import sys
import time
from rom_sets import selected
from screen_results import classify_screen, read_screen_text

if len(sys.argv) != 4:
    raise SystemExit("usage: run_reference.py MESEN_BIN ROM_ROOT RESULT.jsonl")
mesen, root, result = map(pathlib.Path, sys.argv[1:])
max_frames = int(os.environ.get("NES_MAX_FRAMES", "6000"))
roms = selected(root)
if not roms:
    raise SystemExit("selected test ROMs were not found")
result.parent.mkdir(parents=True, exist_ok=True)

def lua_string(value):
    return json.dumps(str(value))

def make_lua(image_path, result_path):
    return f'''local image_path={lua_string(image_path)}
local result_path={lua_string(result_path)}
local max_frames={max_frames}
local frame=0
local reset_at=0
local reset_sent=false
local finished=false
local function read_status()
  local status=emu.read(0x6000,emu.memType.nesDebug)
  local signature=emu.read(0x6001,emu.memType.nesDebug)==0xde and
    emu.read(0x6002,emu.memType.nesDebug)==0xb0 and
    emu.read(0x6003,emu.memType.nesDebug)==0x61
  local message={{}}
  if signature then
    for i=0,95 do
      local c=emu.read(0x6004+i,emu.memType.nesDebug)
      if c==0 then break end
      message[#message+1]=(c>=32 and c<=126) and string.char(c) or " "
    end
  end
  return status,signature,table.concat(message)
end
local function finish()
  if finished then return end
  finished=true
  local status,signature,message=read_status()
  local size=emu.getScreenSize()
  local pixels=emu.getScreenBuffer()
  local image=io.open(image_path,"wb")
  if image then
    image:write("P6\\n"..size.width.." "..size.height.."\\n255\\n")
    for i=1,#pixels do
      local p=pixels[i]
      image:write(string.char((p>>16)&255,(p>>8)&255,p&255))
    end
    image:close()
  end
  local out=io.open(result_path,"w")
  if out then
    out:write(string.format("%d\\t%d\\t%d\\t%s\\n",signature and 1 or 0,status,frame,message))
    out:close()
  end
  emu.exit(0)
end
emu.addEventCallback(function()
  if finished then return end
  frame=frame+1
  local status,signature=read_status()
  if signature and status==0x81 and not reset_sent then
    if reset_at==0 then reset_at=frame+8 elseif frame>=reset_at then
      reset_sent=true
      emu.reset()
    end
  elseif signature and status<0x80 then
    finish()
  elseif frame>=max_frames then
    finish()
  end
end,emu.eventType.endFrame)
'''

with result.open("w") as out:
    for rom in roms:
        relative = rom.relative_to(root).as_posix()
        key = re.sub(r"[^A-Za-z0-9_.-]", "_", relative)
        lua_path = result.parent / (key + ".lua")
        data_path = result.parent / (key + ".ref")
        image_path = result.parent / (key + ".ppm")
        lua_path.write_text(make_lua(image_path, data_path))
        start = time.monotonic()
        try:
            env = dict(os.environ, SDL_VIDEODRIVER="dummy")
            run = subprocess.run(
                [mesen, "--testRunner", lua_path, rom], capture_output=True,
                text=True, timeout=180, check=False, env=env
            )
            record = {"rom": relative, "exit": run.returncode}
            if data_path.exists():
                fields = data_path.read_text().split("\t", 3)
                record.update(signature=fields[0] == "1", status=int(fields[1]),
                              frames=int(fields[2]), result=fields[3].strip())
                if record["signature"] and record["status"] < 0x80:
                    record["verdict"] = "pass" if record["status"] == 0 else "fail"
                else:
                    record["verdict"] = "no-status"
            record["screen_text"] = read_screen_text(image_path)
            if record["verdict"] == "no-status":
                record["verdict"] = classify_screen(record["screen_text"], relative)
            if image_path.exists():
                record["image_sha256"] = hashlib.sha256(image_path.read_bytes()).hexdigest()
            else:
                record.update(verdict="reference-no-result", stderr=run.stderr[-1000:])
        except subprocess.TimeoutExpired:
            record = {"rom": relative, "verdict": "timeout"}
        record["elapsed_s"] = round(time.monotonic() - start, 3)
        out.write(json.dumps(record, sort_keys=True) + "\n")
        out.flush()
        print(f"{record['verdict']:20} {relative} {record.get('status','-')} {record['elapsed_s']}s", flush=True)
