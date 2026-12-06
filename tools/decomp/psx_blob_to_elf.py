#!/usr/bin/env python3
"""Wrap a raw code blob as a MIPS32 little-endian ELF at a load address, so REA's Ghidra lane opens it.

usage: psx_blob_to_elf.py blob.bin out.elf LOAD [ENTRY] [--skip N] [--pad-to SIZE] [--auto-funcs] [--func ADDR ...]

LOAD and ENTRY are hex or decimal (ENTRY defaults to LOAD).  --skip drops N leading bytes of the blob
(e.g. a container header) and shifts nothing: LOAD is the address of the first kept byte.
Same ELF flags as psx_exe_to_elf.py (EF_MIPS_ARCH_32R2, o32, .MIPS.abiflags 32-bit GPR/CPR1, no CPR2,
double FP ABI) so the Ghidra MIPS lane admits it.  Structure only: reads the blob the caller names,
writes the ELF where told; never commit the output.
"""
import argparse
import struct


def find_funcs(body, addr):
	"""Candidate function entries: `addiu sp,sp,-N` prologues and in-blob `jal` targets (word aligned)."""
	out = set()
	end = addr + len(body)
	for o in range(0, len(body) - 3, 4):
		w = struct.unpack_from('<I', body, o)[0]
		if (w & 0xffff8000) == 0x27bd8000 and (w & 3) == 0:
			out.add(addr + o)
		elif (w >> 26) == 3:
			t = 0x80000000 | ((w & 0x3ffffff) << 2)
			if addr <= t < end:
				out.add(t)
	# data words that point at the instruction after a `jr ra` + delay slot (function tables, e.g. the mode/page dispatch tables)
	for o in range(0, len(body) - 3, 4):
		t = struct.unpack_from('<I', body, o)[0]
		if addr + 8 <= t < end and (t & 3) == 0 and struct.unpack_from('<I', body, t - addr - 8)[0] == 0x03e00008:
			out.add(t)
	return sorted(out)


def build(body, addr, pc, funcs=()):
	eh, ph, nph = 52, 32, 2
	abi_off, shstr_off, sh_off, code_off = 0x100, 0x200, 0x300, 0x1000
	symtab = b'\0' * 16
	strtab = b'\0'
	for f in funcs:
		nm = ('f_%08x' % f).encode() + b'\0'
		symtab += struct.pack('<IIIBBH', len(strtab), f, 0, 0x12, 0, 1)
		strtab += nm
	sym_off = (code_off + len(body) + 0x100 + 3) & ~3
	str_off = sym_off + len(symtab)
	abi = struct.pack('<HBBBBBBIIII', 0, 32, 2, 1, 1, 0, 1, 0, 0, 0, 0)
	shstr = b'\0.text\0.MIPS.abiflags\0.shstrtab\0.symtab\0.strtab\0'

	def sh(name, typ, flags, a, off, sz, align, ent=0):
		return struct.pack('<IIIIIIIIII', name, typ, flags, a, off, sz, 0, 0, align, ent)

	shdrs = (b'\0' * 40
		+ sh(1, 1, 6, addr, code_off, len(body), 4)
		+ sh(7, 0x7000002a, 2, 0, abi_off, len(abi), 8, 24)
		+ sh(21, 3, 0, 0, shstr_off, len(shstr), 1)
		+ (struct.pack('<IIIIIIIIII', 31, 2, 0, 0, sym_off, len(symtab), 5, 1, 4, 16)
		+ struct.pack('<IIIIIIIIII', 39, 3, 0, 0, str_off, len(strtab), 0, 0, 1, 0) if funcs else b''))
	elf = bytearray(b'\x7fELF\x01\x01\x01' + b'\0' * 9)
	elf += struct.pack('<HHIIIIIHHHHHH', 2, 8, 1, pc, eh, sh_off, 0x70001001, eh, ph, nph, 40, 6 if funcs else 4, 3)
	elf += struct.pack('<IIIIIIII', 1, code_off, addr, addr, len(body), len(body), 7, 0x1000)
	elf += struct.pack('<IIIIIIII', 0x70000003, abi_off, 0, 0, len(abi), len(abi), 4, 8)
	extra = ((sym_off, symtab), (str_off, strtab)) if funcs else ()
	for off, blob in ((abi_off, abi), (shstr_off, shstr), (sh_off, shdrs), (code_off, body)) + extra:
		elf += b'\0' * (off - len(elf)) + blob
	return bytes(elf)


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument('blob')
	ap.add_argument('out')
	ap.add_argument('load', type=lambda s: int(s, 0))
	ap.add_argument('entry', nargs='?', type=lambda s: int(s, 0))
	ap.add_argument('--skip', type=lambda s: int(s, 0), default=0)
	ap.add_argument('--pad-to', type=lambda s: int(s, 0), default=0)
	ap.add_argument('--auto-funcs', action='store_true')
	ap.add_argument('--func', type=lambda s: int(s, 0), action='append', default=[])
	a = ap.parse_args()
	body = open(a.blob, 'rb').read()[a.skip:]
	if a.pad_to > len(body):
		body += b'\0' * (a.pad_to - len(body))
	pc = a.entry if a.entry is not None else a.load
	funcs = set(a.func)
	if a.auto_funcs:
		funcs |= set(find_funcs(body, a.load))
	funcs.add(pc)
	open(a.out, 'wb').write(build(body, a.load, pc, sorted(funcs)))
	print('entry %#x load %#x size %#x funcs %d' % (pc, a.load, len(body), len(funcs)))


main()
