import sys,os
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import libretro_host as L, cheat_audit as C
core=L.Core(sys.argv[1],sys.argv[2],C.OPTIONS); core.load(sys.argv[3]); route=C.schedule_from(sys.argv[4])
for frames in map(int,sys.argv[6].split(',')):
    core.run(frames-core.frames,route); core.ppm(sys.argv[5]%frames)
