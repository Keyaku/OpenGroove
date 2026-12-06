/*
 * psx.h - shared declarations for the reconstructed Bust a Groove (EU,
 * SCES_013.13) sources in decomp/.
 *
 * The files here are READABLE RECONSTRUCTIONS of the EXE's functions, not
 * byte-exact decompiler output.  Every function carries its EXE address in
 * a comment so it can be checked against the binary.  Globals are addressed
 * by their EXE virtual address through the accessor macros below, because
 * the original keeps all state at fixed addresses; named wrappers live in
 * the per-subsystem files.
 *
 * Check a file with:  cc -std=c11 -fsyntax-only -Idecomp decomp/<file>.c
 */
#ifndef PSX_H
#define PSX_H

#include <stdint.h>

typedef uint8_t  u8;
typedef int8_t   s8;
typedef uint16_t u16;
typedef int16_t  s16;
typedef uint32_t u32;
typedef int32_t  s32;

/* Fixed-address access.  The PS1 is 32-bit; on a host these only serve to
 * document intent, so they go through a pointer-sized cast. */
#define MEM8(a)   (*(volatile u8  *)(uintptr_t)(a))
#define MEM16(a)  (*(volatile u16 *)(uintptr_t)(a))
#define MEM32(a)  (*(volatile u32 *)(uintptr_t)(a))
#define MEMS16(a) (*(volatile s16 *)(uintptr_t)(a))
#define MEMS32(a) (*(volatile s32 *)(uintptr_t)(a))

/* GTE (COP2) access, as the decompiler spells it. */
void setCopReg(int cop, u32 reg, u32 value);
u32  getCopReg(int cop, u32 reg);
void setCopControlWord(int cop, u32 reg, u32 value);
u32  getCopControlWord(int cop, u32 reg);
void copFunction(int cop, u32 command);

/* BIOS entry points (A0/B0/C0 call tables) and the exception syscall. */
void syscall(int code);

#endif /* PSX_H */
