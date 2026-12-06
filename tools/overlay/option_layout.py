#!/usr/bin/env python3
"""The option screen's pages by running ADVER.DBI's own page handlers in the MIPS emulator (tools/overlay/overlay_draw_emu.py).

usage: option_layout.py   (from the repo root; reads proprietary/re/overlays/ADVER.bin and the battle RAM)

state(page, cursor, **{address: value}) returns the normalised packets of one page: ('S', x, y, u, v, w, h, clut, r, g, b) sprites,
('L', r, g, b, ((x0, y0), (x1, y1))) lines and ('Q', r, g, b, xy[4], uv[4], clut, tpage) textured quads, in creation order (the
ordering table is LIFO within a slot: draw the list reversed).  The material descriptors are 13 records at 0x800ae7fc with
sentinels clut = 0x100 + k, tpage = k, so a clut word reads k = (clut - 0x100) & 0x3f and palette row = (clut - 0x100) >> 6.
Pages: 0 menu (cursor 0x801a4528), 1 SOUND (0x801a452a), 2 GAME (0x801a452c), 3 MEMORY CARD (0x801a452e); handlers 0x800a3898,
0x800a5618, 0x800a877c, 0x800a9ef0.  Edit copies: 0x801a4538 difficulty, 0x801a453a prompts, 0x801a4548 alt song, 0x801a454c volume,
0x801a454e test music, 0x801a4550 master scale.  Structure only: rectangles, no art.
"""
import sys
import os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import overlay_draw_emu as O
E=O.E
ENT=[0x800a3898,0x800a5618,0x800a877c,0x800a9ef0]
CUR=[0x801a4528,0x801a452a,0x801a452c,0x801a452e]
def norm(mem,prims):
    out=[]
    for a,c in prims:
        if c==0x64:
            out.append(('S',O.s16(mem.r(a+8,2)),O.s16(mem.r(a+10,2)),mem.rb(a+12),mem.rb(a+13),mem.r(a+16,2),mem.r(a+18,2),mem.r(a+14,2),mem.rb(a+4),mem.rb(a+5),mem.rb(a+6)))
        elif c==0x40:
            out.append(('L',mem.rb(a+4),mem.rb(a+5),mem.rb(a+6),tuple((O.s16(mem.r(a+8+4*i,2)),O.s16(mem.r(a+10+4*i,2))) for i in range(2))))
        elif c==0x2c:
            out.append(('Q',mem.rb(a+4),mem.rb(a+5),mem.rb(a+6),tuple((O.s16(mem.r(a+8+8*i,2)),O.s16(mem.r(a+10+8*i,2))) for i in range(4)),tuple((mem.rb(a+12+8*i),mem.rb(a+13+8*i)) for i in range(4)),mem.r(a+14,2),mem.r(a+22,2)))
        else: out.append(('?',c))
    return out
def state(page,cursor=0,**w):
    mem=E.Mem(); mem.load_image(0x80000000,O.ram); mem.load_image(O.BASE,O.ovl)
    for a in range(O.BASE+len(O.ovl),0x801a4700): mem.wb(a,0)
    for a in range(0x801a4500,0x801a4600): mem.wb(a,0)
    mem.wb(0x80061498,0); mem.w(0x801a4508,page,2); mem.w(CUR[page],cursor,2)
    for k in range(13):
        mem.w(0x800ae7fc+0x30*k+0x14,0x100+k,2); mem.w(0x800ae7fc+0x30*k+0x16,k,2)
    for addr,v in w.items(): mem.w(int(addr,16),v,2)
    mem.w(0x80056d9c,0x800c0000,4)
    prims,n=O.run(mem,ENT[page])
    return norm(mem,prims)
if __name__=='__main__':
    for pg in range(4):
        print('page', pg, len(state(pg)), 'packets')
    base=state(1)
    for name,kw in [('cur1',dict(cursor=1)),('alt',{'0x801a4548':1}),('mono',{'0x801a454a':1}),('vol64',{'0x801a454c':64}),('vol127',{'0x801a454c':127}),('scale',{'0x801a4550':0x800})]:
        cur=kw.pop('cursor',0)
        s=state(1,cur,**kw)
        print(name,len(s),'diff:')
        for i,(a,b) in enumerate(zip(base,s)):
            if a!=b: print('  ',i,a,'->',b)
        if len(s)!=len(base): print('  len',len(base),len(s))
