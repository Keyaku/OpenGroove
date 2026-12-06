"""A harness that runs a menu overlay's draw functions in the MIPS emulator and returns the GPU packets they build
(tools/stage/emu_floor.py machinery; EXE helpers stubbed except libgte math, SetSprt-style setters recorded).  Structure only.

make(entry, ...) builds the memory (battle RAM for the EXE's data + the overlay image at 0x8009cca8, BSS zeroed, material
descriptors prefilled with sentinels clut = 0x100 + k, tpage = k so a sprite's clut gives material k and palette row);
run(mem, entry) executes a function and returns the packets; dump(mem, packets) prints the SPRTs.  See
tools/overlay/adver_menu_layout.py for the main menu, which uses it.  Limit the sentinel table to the overlay's real
material count (ADVER 9 at 0x800ae314, SELECT 36 at 0x800a4eec): more overwrites the state tables after it.
"""
import os
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path.insert(0, os.path.join(ROOT, 'tools', 'stage'))
import emu_floor as E  # noqa: E402
ram=open(os.path.join(ROOT,'proprietary/re/SCES01313_battle_ram.bin'),'rb').read()
ram=ram+bytes(max(0,0x200000-len(ram)))
ovl=open(os.path.join(ROOT,'proprietary/re/overlays/ADVER.bin'),'rb').read()   # replace A.ovl (and the BSS end passed to make) for another overlay
BASE=0x8009cca8
def make(entry,cursor=0,lang=0,state=1,sub=0,steps=1,init=None):
	mem=E.Mem(); mem.load_image(0x80000000,ram); mem.load_image(BASE,ovl)
	for a in range(BASE+len(ovl),0x801a4700): mem.wb(a,0)
	for a in range(0x801a44c0,0x801a4600): mem.wb(a,0)
	mem.wb(0x80061498,lang); mem.w(0x801a44fc,cursor,2); mem.wb(0x801a44f8,0); mem.wb(0x801a44da,state); mem.w(0x801a44dc,sub,2); mem.w(0x801a44de,2,2)
	mem.w(0x80056d9c,0x800c0000,4)
	for k in range(9):
		mem.w(0x800ae314+0x30*k+0x14,0x100+k,2); mem.w(0x800ae314+0x30*k+0x16,k,2)
	if init: init(mem)
	return mem
TRACE=[]
RA=[]
def run(mem,entry,maxins=3_000_000,args=(0,)):
	cpu=E.RealCpu(mem); cpu.pc=entry; cpu.r[29]=E.STACK_TOP; cpu.r[31]=E.RETURN_SENTINEL
	for i,a in enumerate(args): cpu.r[4+i]=a
	n=0; end=BASE+len(ovl); prims=[]
	MATH=((0x8001dfac,0x8001e0c0),(0x8004a700,0x8004a900),(0x8004b140,0x8004b800),(0x8004bbb0,0x8004bd00),(0x8004c5b0,0x8004c740))
	while cpu.pc!=E.RETURN_SENTINEL and n<maxins:
		if cpu.pc in E.SETPOLY:
			ln,code=E.SETPOLY[cpu.pc]; prims.append((cpu.r[4],code)); RA.append(hex(cpu.r[31])); mem.wb(cpu.r[4]+3,ln); mem.wb(cpu.r[4]+7,code); cpu.pc=cpu.r[31]; continue
		if 0x80010000<=cpu.pc<BASE:
			if not any(lo<=cpu.pc<hi for lo,hi in MATH):
				TRACE.append((hex(cpu.pc),[cpu.r[4],cpu.r[5],cpu.r[6],cpu.r[7]],len(prims),mem.rb(0x80068458),mem.rb(0x8006845a)))
				cpu.r[2]=0; cpu.pc=cpu.r[31]; continue
		elif not (BASE<=cpu.pc<0x801a5000): print('left',hex(cpu.pc)); break
		cpu.step(); n+=1
	return prims,n
def s16(v): return v-65536 if v>=32768 else v
def dump(mem,prims):
	for a,c in prims:
		if c==0x64:
			print('SPRT x%d y%d uv(%d,%d) wh(%d,%d) clut %#x'%(s16(mem.r(a+8,2)),s16(mem.r(a+10,2)),mem.rb(a+12),mem.rb(a+13),mem.r(a+16,2),mem.r(a+18,2),mem.r(a+14,2)))
		else: print('prim',hex(c),hex(a))
