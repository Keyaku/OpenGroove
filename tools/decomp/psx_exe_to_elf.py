#!/usr/bin/env python3
"""Wrap a PS-X EXE as a MIPS32 little-endian ELF so REA's Ghidra lane will open it.

usage: psx_exe_to_elf.py SCES_013.13 out.elf

The ELF carries only the EXE's text image at its load address (0x80010000 for
this game; entry from the EXE header). REA's Ghidra MIPS lane admits only
EF_MIPS_ARCH_32R2 + o32 + an inspected .MIPS.abiflags record with 32-bit
GPR/CPR1, no CPR2 and a double/FPXX FP ABI, so the flags below are chosen to
pass that gate, not to describe the R3000 (it has no FPU and is MIPS I; a
32R2 superset decodes its code the same). Structure only: reads the EXE the
caller names, writes the ELF where told; never commit the output.
"""
import struct
import sys


def main():
	src, dst = sys.argv[1], sys.argv[2]
	d = open(src, 'rb').read()
	if d[:8] != b'PS-X EXE':
		sys.exit('not a PS-X EXE')
	pc, _gp, addr, size = struct.unpack_from('<IIII', d, 0x10)
	body = d[0x800:0x800 + size]

	eh, ph, nph = 52, 32, 2
	abi_off, shstr_off, sh_off, code_off = 0x100, 0x200, 0x300, 0x1000
	# version, isa_level 32, isa_rev 2, gpr_size 1 (32-bit), cpr1_size 1, cpr2_size 0, fp_abi 1 (double)
	abi = struct.pack('<HBBBBBBIIII', 0, 32, 2, 1, 1, 0, 1, 0, 0, 0, 0)
	shstr = b'\0.text\0.MIPS.abiflags\0.shstrtab\0'

	def sh(name, typ, flags, a, off, sz, align, ent=0):
		return struct.pack('<IIIIIIIIII', name, typ, flags, a, off, sz, 0, 0, align, ent)

	shdrs = (b'\0' * 40
		+ sh(1, 1, 6, addr, code_off, len(body), 4)
		+ sh(7, 0x7000002a, 2, 0, abi_off, len(abi), 8, 24)
		+ sh(21, 3, 0, 0, shstr_off, len(shstr), 1))
	elf = bytearray(b'\x7fELF\x01\x01\x01' + b'\0' * 9)
	elf += struct.pack('<HHIIIIIHHHHHH', 2, 8, 1, pc, eh, sh_off, 0x70001001, eh, ph, nph, 40, 4, 3)
	elf += struct.pack('<IIIIIIII', 1, code_off, addr, addr, len(body), len(body), 7, 0x1000)
	elf += struct.pack('<IIIIIIII', 0x70000003, abi_off, 0, 0, len(abi), len(abi), 4, 8)
	for off, blob in ((abi_off, abi), (shstr_off, shstr), (sh_off, shdrs), (code_off, body)):
		elf += b'\0' * (off - len(elf)) + blob
	open(dst, 'wb').write(elf)
	print('entry %#x load %#x size %#x' % (pc, addr, len(body)))


main()
