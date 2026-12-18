#!/usr/bin/env python3
"""BreadBox host conformance cartridges. SPDX-License-Identifier: CC0-1.0.
Written for this repository; no external/commercial content. Produces mapper-0
workloads plus mapper-4 IRQ workloads. Standard NES reset/vector/MMIO only.
Usage: make-rom.py OUT.nes [basic|oam-dma|sprite-dmc|mmc3-irq|mmc3-sprite-only|frame-irq|cheat-probe|mmc3-bg-only|mmc3-bg-high|mmc3-sprite-low|mmc3-same-table|mmc3-midframe-off|mapper-N|four-screen|frame-irq-off|cheat-probe-uxrom]
"""
import pathlib,sys
workload=sys.argv[2] if len(sys.argv)>2 else "basic"
# mapper-N: the basic program in every 8 KiB of a 128 KiB cartridge with 128 KiB CHR, header says mapper N
any_mapper=int(workload[7:]) if workload.startswith("mapper-") else None
if any_mapper is not None:workload="basic"
four_screen=workload=="four-screen" # four name tables and CHR RAM
if four_screen:workload="basic"
frame_irq_mode=0x40 if workload=="frame-irq-off" else 0 # $4017: 0x40 keeps the APU frame IRQ off
if workload=="frame-irq-off":workload="frame-irq"
uxrom=workload=="cheat-probe-uxrom" # the cheat probe on UxROM, with the second 16 KiB bank switched in at $8000
if uxrom:workload="cheat-probe"
# name: ($2000 value, $2001 value); bit 3 of $2000 puts sprites at $1000, bit 4 the background
MMC3_SETUPS={"mmc3-irq":(0x08,0x18),"mmc3-sprite-only":(0x08,0x10),"mmc3-bg-only":(0x08,0x08),
 "mmc3-bg-high":(0x10,0x08),"mmc3-sprite-low":(0x10,0x10),"mmc3-same-table":(0x18,0x18),
 "mmc3-midframe-off":(0x08,0x10)}
mmc3_workload=workload in MMC3_SETUPS
banked=mmc3_workload or workload=="cheat-probe" or any_mapper is not None # 32 KiB PRG, code in the fixed last bank
base=0xC000 if workload=="cheat-probe" else 0xE000 if banked else 0x8000
code=bytearray();labels={};fixups=[]
def emit(*b):code.extend(b)
def label(n):labels[n]=base+len(code)
def branch(op,n):emit(op,0);fixups.append((len(code)-1,n,True))
def jump(n):emit(0x4c,0,0);fixups.append((len(code)-2,n,False))
label('reset')
emit(0x78,0xd8,0xa2,0xff,0x9a,0xe8) # SEI CLD LDX #$ff TXS INX
emit(0x8e,0x00,0x20,0x8e,0x01,0x20) # disable NMI/rendering
label('wait1');emit(0x2c,0x02,0x20);branch(0x10,'wait1')
label('wait2');emit(0x2c,0x02,0x20);branch(0x10,'wait2')
emit(0xa9,0x3f,0x8d,0x06,0x20,0xa9,0x00,0x8d,0x06,0x20) # PPUADDR=$3f00
emit(0xa9,0x21,0x8d,0x07,0x20) # universal background blue
emit(0xa9,0x00,0x8d,0x05,0x20,0x8d,0x05,0x20) # scroll=(0,0)
if workload == "sprite-dmc":
 # Fill OAM with 64 visible sprites, then DMA the page. The 6502 loop keeps
 # the fixture small while exercising sprite evaluation and fetches each frame.
 emit(0xa2,0x00) # LDX #0
 label('oam_loop')
 emit(0xa9,0x10,0x9d,0x00,0x02,0xe8) # Y=16
 emit(0xa9,0x01,0x9d,0x00,0x02,0xe8) # tile=1
 emit(0xa9,0x00,0x9d,0x00,0x02,0xe8) # attributes=0
 emit(0x8a,0x9d,0x00,0x02,0xe8) # X position
 emit(0xd0,0xe7) # BNE oam_loop (from end of branch)
 emit(0xa9,0x02,0x8d,0x14,0x40) # OAM DMA from $0200
 # Loop a short DMC sample from $C000 continuously.
 for addr,value in ((0x4010,0x4f),(0x4012,0x00),(0x4013,0x0f),(0x4015,0x10)):
  emit(0xa9,value,0x8d,addr&255,addr>>8)
 emit(0xa9,0x18,0x8d,0x01,0x20) # background + sprites
elif workload in ("basic", "oam-dma"):
 if four_screen:
  # distinct data in the upper name tables ($2800 and $2c00) and in CHR RAM
  for hi,value in ((0x28,0x61),(0x2c,0x42),(0x00,0x5a)):
   emit(0xa9,hi,0x8d,0x06,0x20,0xa9,0x00,0x8d,0x06,0x20,0xa9,value,0x8d,0x07,0x20,0x8d,0x07,0x20)
 emit(0xa9,0x08,0x8d,0x01,0x20) # enable background
elif workload == "cheat-probe":
 # Each vblank: SRAM[1] = RAM $10, SRAM[2] = PRG byte at $8100 (0x11), SRAM[0] counts.
 # Raw RAM and Game Genie cheats change what lands in SRAM.
 emit(0xa9,0x08,0x8d,0x01,0x20) # enable background
 label('loop');emit(0x2c,0x02,0x20);branch(0x10,'loop')
 if uxrom:emit(0xa9,1,0x8d,0x00,0x82) # bank 1 at $8000 (the ROM byte at $8200 is 1: no bus conflict)
 emit(0xa5,0x10,0x8d,0x01,0x60) # LDA $10; STA $6001
 emit(0xad,0x00,0x81,0x8d,0x02,0x60) # LDA $8100; STA $6002
 emit(0xad,0x03,0x60,0x8d,0x04,0x60) # LDA $6003; STA $6004
 emit(0xee,0x00,0x60) # INC $6000
 jump('loop')
 label('irq');emit(0x40)
elif workload == "frame-irq":
 # APU frame counter IRQ, acknowledged through $4015 in the handler; the
 # handler also counts into battery SRAM. Used for state-resume checks.
 for addr,value in ((0x4017,frame_irq_mode),(0x4015,0x01),(0x4000,0xbf),(0x4002,0x80),(0x4003,0xf8)):
  emit(0xa9,value,0x8d,addr&255,addr>>8)
 emit(0x58) # CLI
 label('loop');jump('loop')
 label('irq')
 emit(0x48,0xad,0x15,0x40) # save A; read $4015 (acknowledges frame IRQ)
 emit(0xee,0x00,0x60) # count IRQ
 emit(0x68,0x40) # restore A; RTI
elif mmc3_workload:
 # Mapper 4's last PRG bank stays mapped at $e000. A zero latch requests
 # one IRQ per qualifying A12 edge while rendering uses opposite CHR halves.
 ctrl,mask=MMC3_SETUPS[workload]
 emit(0xa9,ctrl,0x8d,0x00,0x20) # pattern table selection
 emit(0xa9,mask,0x8d,0x01,0x20) # rendering layers
 for addr,value in ((0xa001,0x80),(0xc000,7),(0xc001,0),(0xe001,0)):
  emit(0xa9,value,0x8d,addr&255,addr>>8)
 for addr,value in ((0x4017,0x40),(0x4015,1),(0x4000,0xbf),(0x4002,0x80),(0x4003,0xf8)):
  emit(0xa9,value,0x8d,addr&255,addr>>8)
 emit(0xa9,0x00,0x8d,0x00,0x60) # count from zero (SRAM is on since $a001)
 emit(0x58) # CLI
 if workload=="mmc3-midframe-off":
  # every frame: sprites on after vblank, off again about 110 lines later
  label('loop');emit(0x2c,0x02,0x20);branch(0x10,'loop')
  emit(0xa9,0x10,0x8d,0x01,0x20)
  emit(0xa2,10);label('outer');emit(0xa0,0);label('inner');emit(0x88);branch(0xd0,'inner');emit(0xca);branch(0xd0,'outer')
  emit(0xa9,0x00,0x8d,0x01,0x20)
  label('wait_end');emit(0x2c,0x02,0x20);branch(0x30,'wait_end') # until vblank is over
  jump('loop')
 else:
  label('loop');jump('loop')
 label('irq')
 emit(0x48,0xa9,0x00,0x8d,0x00,0xe0) # save A; acknowledge and disable
 emit(0xee,0x00,0x60) # one host-visible count per MMC3 IRQ
 emit(0xa9,0x00,0x8d,0x01,0xe0) # re-enable IRQ
 emit(0x68,0x40) # restore A; RTI
else:
 raise SystemExit(f"unknown workload: {workload}")
if not mmc3_workload and workload not in ("frame-irq","cheat-probe"):
 # Audible pulse 1: master enable, constant volume, duty, timer.
 for addr,value in ((0x4015,0x11 if workload == "sprite-dmc" else 1),
                    (0x4000,0xbf),(0x4002,0x80),(0x4003,0xf8)):
  emit(0xa9,value,0x8d,addr&255,addr>>8)
 label('loop')
 if workload == "oam-dma":
  emit(0xa9,0x02,0x8d,0x14,0x40) # consecutive OAM DMAs cross the frame boundary
 else:
  emit(0x2c,0x02,0x20);branch(0x10,'loop')
 emit(0xee,0x00,0x60) # INC battery SRAM[$6000]
 jump('loop')
 label('irq');emit(0x40) # RTI
for off,name,relative in fixups:
 address=labels[name]
 if relative:
  delta=(base+off+1);delta=address-delta;assert -128<=delta<=127;code[off]=delta&255
 else:code[off:off+2]=address.to_bytes(2,'little')
if any_mapper is not None:
 prg=bytearray([0xea])*131072
 for chunk in range(0,131072,8192):prg[chunk:chunk+len(code)]=code
 mapper=any_mapper
 vectors=[(chunk+8192-6) for chunk in range(0,131072,8192)]
elif banked:
 prg=bytearray([0xea])*32768
 prg[base-0x8000:base-0x8000+len(code)]=code # the fixed last bank of a 32 KiB cartridge
 mapper=(2 if uxrom else 1) if workload=="cheat-probe" else 4
 if workload=="cheat-probe":prg[0x100]=0x11 # MMC1 keeps SRAM on
 if uxrom:prg[0x4100]=0x33;prg[0x200]=1
else:
 prg=bytearray(code+bytes(16384-len(code)))
 mapper=1 # MMC1 keeps its save RAM on, so the battery counter runs
if any_mapper is None:vectors=[len(prg)-6]
for vector_base in vectors:
 for offset,name in ((vector_base,'irq'),(vector_base+2,'reset'),(vector_base+4,'irq')):
  prg[offset:offset+2]=labels[name].to_bytes(2,'little')
flags6=((mapper&15)<<4)|2|(8 if four_screen else 0) # battery-backed RAM for all host fixtures
header=b'NES\x1a'+bytes([len(prg)//16384,16 if any_mapper is not None else 0 if four_screen else 1,flags6,mapper&0xf0])+bytes(8)
chr_data=bytearray(131072 if any_mapper is not None else 0 if four_screen else 8192)
if workload == "sprite-dmc":
 for tile in range(64):
  chr_data[tile*16:tile*16+8]=bytes([0xff])*8
pathlib.Path(sys.argv[1]).write_bytes(header+prg+chr_data)
