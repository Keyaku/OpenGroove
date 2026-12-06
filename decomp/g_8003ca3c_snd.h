/*
 * g_8003ca3c_snd.h - hardware registers, globals, structs and cross-range
 * prototypes shared by the g_8003ca3c_*.c files (range 0x8003ca3c-0x80043160).
 *
 * Contents of the range: the XA music driver (game code), crt0, and the Sony
 * PSX SDK sound stack: libspu (low level), libsnd (sequencer + voice manager).
 * Names after "libspu"/"libsnd" in comments are inferred from behaviour, not
 * from debug symbols (the only string in the block is "SPU:T/O [%s]\n").
 */
#ifndef G_8003CA3C_SND_H
#define G_8003CA3C_SND_H

#include "types.h"

/* ---------------------------------------------------------------- SPU hw */
#define SPU_BASE            0x1f801c00u
#define SPU_VOICE_REG(v, o) MEM16(SPU_BASE + (v) * 0x10 + (o)) /* o: 0 volL 2 volR 4 pitch 6 start 8 adsr1 a adsr2 c envx e repeat */
#define SPU_MAIN_VOL_L      MEM16(0x1f801d80)
#define SPU_MAIN_VOL_R      MEM16(0x1f801d82)
#define SPU_REVERB_VOL_L    MEM16(0x1f801d84)
#define SPU_REVERB_VOL_R    MEM16(0x1f801d86)
#define SPU_KON_LO          MEM16(0x1f801d88)
#define SPU_KON_HI          MEM16(0x1f801d8a)
#define SPU_KOFF_LO         MEM16(0x1f801d8c)
#define SPU_KOFF_HI         MEM16(0x1f801d8e)
#define SPU_PMON_LO         MEM16(0x1f801d90)
#define SPU_PMON_HI         MEM16(0x1f801d92)
#define SPU_NON_LO          MEM16(0x1f801d94)
#define SPU_NON_HI          MEM16(0x1f801d96)
#define SPU_EON_LO          MEM16(0x1f801d98)
#define SPU_EON_HI          MEM16(0x1f801d9a)
#define SPU_REVERB_WORK     MEM16(0x1f801da2)
#define SPU_TRANSFER_ADDR   MEM16(0x1f801da6)
#define SPU_TRANSFER_FIFO   MEM16(0x1f801da8)
#define SPU_CNT             MEM16(0x1f801daa)
#define SPU_TRANSFER_CTRL   MEM16(0x1f801dac)
#define SPU_STAT            MEM16(0x1f801dae)
#define SPU_CD_VOL_L        MEM16(0x1f801db0)
#define SPU_CD_VOL_R        MEM16(0x1f801db2)
#define SPU_EXT_VOL_L       MEM16(0x1f801db4)
#define SPU_EXT_VOL_R       MEM16(0x1f801db6)
#define SPU_REVERB_REG(i)   MEM16(0x1f801dc0 + (i) * 2) /* 32 reverb parameter registers */
#define SPU_DELAY_CTRL      MEM32(0x1f801014)           /* SPU access timing (COM_DELAY) */
#define DPCR                MEM32(0x1f8010f0)
#define DMA4_MADR           MEM32(0x1f8010c0)
#define DMA4_BCR            MEM32(0x1f8010c4)
#define DMA4_CHCR           MEM32(0x1f8010c8)

/* SPUCNT bits */
#define SPUCNT_CD_ON        0x0001
#define SPUCNT_EXT_ON       0x0002
#define SPUCNT_CD_REVERB    0x0004
#define SPUCNT_EXT_REVERB   0x0008
#define SPUCNT_XFER_MASK    0x0030
#define SPUCNT_XFER_DMAW    0x0020
#define SPUCNT_XFER_DMAR    0x0030
#define SPUCNT_REVERB_ON    0x0080
#define SPUCNT_ENABLE_MUTE  0xc000

/* SPU DMA/event wait budget (loop count before "SPU:T/O") */
#define SPU_WAIT_LIMIT      0xf00

/* -------------------------------------------------------- libspu globals */
#define spu_trans_addr      MEM16(0x80059cf8)  /* transfer start in 8-byte units, mirrors SPU_TRANSFER_ADDR */
#define spu_trans_mode      MEM32(0x80059cfc)  /* 0 = DMA, 1 = programmed I/O (_spu_transMode) */
#define spu_state_d00       MEM32(0x80059d00)  /* cleared by _spu_init, no reader in range */
#define spu_mem_mode        MEM32(0x80059d04)  /* 2 (_spu_mem_mode) */
#define spu_mem_shift       MEM32(0x80059d08)  /* 3 (_spu_mem_mode_plus): SPU RAM address >> 3 */
#define spu_mem_unit        MEM32(0x80059d0c)  /* 8 (_spu_mem_mode_unit) */
#define spu_mem_unit_mask   MEM32(0x80059d10)  /* 7 (_spu_mem_mode_unitM) */
#define spu_flag_d14        MEM32(0x80059d14)  /* (arg != 1); role not established */
#define spu_xfer_callback   MEM32(0x80059d18)  /* user "transfer finished" callback, 0 = deliver event */
#define spu_irq_callback    MEM32(0x80059d1c)  /* cleared by _spu_init, no reader in range */
#define SPU_SILENT_BLOCK    0x80059d20u        /* 16-byte ADPCM block uploaded to SPU RAM 0x1000 */
#define spu_xfer_is_read    MEM32(0x80059d30)  /* 1 after _spu_t mode 0, 0 after mode 1 */
#define spu_dma_madr        MEM32(0x80059d34)
#define spu_dma_blocks      MEM32(0x80059d38)
#define spu_dma_event       MEM32(0x80059d48)  /* event handle, class 0xf0000009 spec 0x20 */
#define spu_key_status      MEM32(0x80059d4c)  /* _spu_keystat: bit v = voice v last keyed on */
#define spu_state_d50       MEM32(0x80059d50)
#define spu_reverb_on       MEM32(0x80059d54)
#define spu_reverb_force    MEM32(0x80059d58)  /* 1 = reverb allowed even if work area is allocated */
#define spu_reverb_work     MEM32(0x80059d5c)  /* current reverb work area start (8-byte units) */
#define spu_reverb_mode     MEM32(0x80059d64)  /* 0..9 */
#define spu_reverb_depth_l  MEM16(0x80059d68)
#define spu_reverb_depth_r  MEM16(0x80059d6a)
#define spu_reverb_delay    MEM32(0x80059d6c)
#define spu_reverb_feedback MEM32(0x80059d70)
#define spu_key_shadow      MEM32(0x80059d74)
#define spu_shadow_dirty    MEM32(0x80059d78)
#define SPU_SAMPLE_NOTE_SHADOW(v) MEM16(0x80059d7c + (v) * 2) /* 24 x u16, center<<8|shift */
#define spu_env             MEM32(0x80059dac)  /* bit0 = write through the RAM shadow regs */
#define spu_cb_installed    MEM32(0x80059db0)
#define spu_memlist_count   MEM32(0x80059dc0)
#define spu_memlist_aux     MEM32(0x80059dc4)
#define spu_memlist         MEM32(0x80059dc8)  /* pointer to {u32 addr|flags, u32 size} pairs */
#define SPU_REVERB_AREA_TBL 0x80059dd0u        /* 10 x u32: work area start per reverb mode */
#define SPU_ZERO_BUF        0x80059e00u        /* zero-filled source for clearing the reverb area */
#define SPU_REG_SHADOW      0x80097950u        /* u16 shadow of SPU regs from SPU_BASE */
#define SPU_KEY_SHADOW(i)   MEM16(0x80097ad8 + (i) * 2) /* [0..1] KON lo/hi [2..3] KOFF lo/hi, 10 entries */

/* ----------------------------------------------------------- libsnd seq */
#define SNDSEQ_STRIDE       0xb0
typedef struct SsSeq {
	u32 cur;            /* 0x00 read pointer into the event stream */
	u32 start;          /* 0x04 first event */
	u32 next;           /* 0x08 restart reference, reset on loop/end */
	u32 loop_start;     /* 0x0c loop point (used when flag 0x400) */
	u32 end_marker;     /* 0x10 loop-end sentinel, compared with cur - 1 + 1 */
	u8  audible;        /* 0x14 1 = playing, 0 after pause */
	u8  b15;            /* 0x15 */
	u8  status;         /* 0x16 running status (0x90,0xb0,0xc0,0xe0,0xff) */
	u8  channel;        /* 0x17 */
	u8  b18, b19, b1a, b1b, b1c, b1d, b1e, b1f; /* 0x18..0x1f cleared on stop */
	s8  loop_limit;     /* 0x20 0 = infinite */
	u8  loop_count;     /* 0x21 */
	s8  next_access;    /* 0x22 chained sequence (-1 none) */
	s8  next_seq;       /* 0x23 */
	u8  b24[3];         /* 0x24 */
	u8  chan_pan[16];   /* 0x27 init 0x40 */
	u8  chan_prog[16];  /* 0x37 init i */
	u8  pad47;          /* 0x47 */
	s16 fade_target;    /* 0x48 */
	s16 fade_done;      /* 0x4a */
	u8  pad4c[2];       /* 0x4c */
	s16 ramp_rate;      /* 0x4e tempo ramp rate */
	s16 tempo_base;     /* 0x50 */
	s16 tick_skip;      /* 0x52 */
	s16 tick_step;      /* 0x54 ticks (x10 units) consumed per call */
	s16 tick_step_init; /* 0x56 */
	u16 vol_l;          /* 0x58 */
	u16 vol_r;          /* 0x5a */
	u16 vol_l_cache;    /* 0x5c */
	u16 vol_r_cache;    /* 0x5e */
	s16 chan_vol[16];   /* 0x60 init 0x7f */
	u32 pad80;          /* 0x80 */
	u32 delta_init;     /* 0x84 */
	u32 time_acc;       /* 0x88 summed delta*10 */
	u32 tempo_init;     /* 0x8c */
	u32 delta_rem;      /* 0x90 */
	u32 tempo;          /* 0x94 */
	u32 flags;          /* 0x98 */
	u32 fade_total;     /* 0x9c */
	u32 fade_pos;       /* 0xa0 */
	u32 pada4;          /* 0xa4 */
	u32 ramp_remain;    /* 0xa8 */
	u32 ramp_target;    /* 0xac */
} SsSeq;

#define SEQF_PLAY       0x001
#define SEQF_PAUSE_REQ  0x002
#define SEQF_STOP_REQ   0x004
#define SEQF_RESUME_REQ 0x008
#define SEQF_FADE_A     0x010
#define SEQF_FADE_B     0x020
#define SEQF_RAMP_A     0x040
#define SEQF_RAMP_B     0x080
#define SEQF_ONESHOT    0x100
#define SEQF_ENDED      0x200
#define SEQF_HAS_LOOP   0x400

#define snd_cb_note_on   MEM32(0x80097af0)
#define snd_cb_prog_chg  MEM32(0x80097af4)
#define snd_cb_pitch_bend MEM32(0x80097af8)
#define snd_cb_meta      MEM32(0x80097afc)
#define snd_cb_control   MEM32(0x80097b00)
#define snd_busy         MEMS32(0x80097b84)
#define snd_active_mask  MEM32(0x80097b88)
#define snd_tick_rate    MEM32(0x80097b8c)
#define snd_score(a)     MEM32(0x80097b90 + (a) * 4) /* -> SsSeq[n_seq] */
#define snd_slot_tbl     0x80097c10u                 /* 32 x 0x40, cleared by snd_init */
#define snd_n_access     MEMS16(0x80098410)
#define snd_n_seq        MEMS16(0x80098412)
#define SEQ(a, s)        (((SsSeq *)(uintptr_t)snd_score(a)) + (s))

/* ------------------------------------------------------------ libsnd vm */
#define SVM_VOICES      24
#define SVM_VOICE_BASE  0x80098428u
typedef struct SvmVoice {
	u16 vag;        /* 0x00 SPU sample index, 0xff = none (noise) */
	u16 w02;        /* 0x02 0x18 at init, 0 on key on */
	u16 keyon_cnt;  /* 0x04 10 after a noise key on, 0 after key off */
	u16 envx;       /* 0x06 SPU envelope shadow (0 = idle) */
	u16 w08;        /* 0x08 */
	u8  b0a;        /* 0x0a 0x40 at init */
	u8  pad0b;
	u16 w0c;        /* 0x0c */
	u16 note;       /* 0x0e */
	u16 seq_id;     /* 0x10 access|seq<<8, 0x21 = none */
	u16 prog_slot;  /* 0x12 */
	u16 prog;       /* 0x14 */
	u16 tone;       /* 0x16 */
	u16 vab;        /* 0x18 */
	u8  pad1a[3];   /* 0x1a */
	u8  state;      /* 0x1d 0 free, 1 used, 2 newest */
	u16 hook_a;     /* 0x1e nonzero: call svm_hook_a(voice) every flush */
	u16 w20, w22, w24, w26; /* 0x20..0x26 */
	u8  pad28[2];   /* 0x28 */
	u16 hook_b;     /* 0x2a nonzero: call svm_hook_b(voice) every flush */
	u16 w2c, w2e, w30, w32; /* 0x2c..0x32 */
	u8  pad34[2];   /* 0x34 */
} SvmVoice;
#define SVM_VOICE(v)    (((SvmVoice *)(uintptr_t)SVM_VOICE_BASE)[v])

/* Per-voice register shadow, 0x10 bytes, from 0x80098958. */
typedef struct SvmShadow {
	u16 vol_l, vol_r, pitch, addr, adsr1, adsr2, pad[2];
} SvmShadow;
#define SVM_SHADOW(v)   (((SvmShadow *)(uintptr_t)0x80098958u)[v])
#define SVM_DIRTY(v)    MEM8(0x80098938 + (v)) /* 1 vol, 4 pitch, 8 addr, 0x10 adsr */
#define SVMD_VOL    0x01
#define SVMD_PITCH  0x04
#define SVMD_ADDR   0x08
#define SVMD_ADSR   0x10

#define svm_mono         MEM16(0x80098c08)
#define svm_c0a          MEM16(0x80098c0a)
#define svm_prog_tbl     MEM32(0x80098c0c)  /* VAB program table: 16-byte ProgAtr x128 */
#define svm_vab_hdr      MEM32(0x80098c14)
#define svm_tone_tbl     MEM32(0x80098c18)  /* 32-byte ToneAtr, 16 per program */
#define svm_nvoice       ((s8)MEM8(0x80098c1c))
#define svm_prog_tones   MEM8(0x80098c20)
#define svm_note         MEM8(0x80098c22)
#define svm_fine         MEM8(0x80098c23)
#define svm_voll         MEM8(0x80098c24)
#define svm_balance      MEM8(0x80098c25)
#define svm_prog_no      ((s8)MEM8(0x80098c27))
#define svm_prog_mvol    MEM8(0x80098c2a)
#define svm_prog_mpan    MEM8(0x80098c2b)
#define svm_tone_no      ((s8)MEM8(0x80098c2c))
#define svm_tone_vol     MEM8(0x80098c2d)
#define svm_tone_pan     MEM8(0x80098c2e)
#define svm_tone_prior   MEM8(0x80098c2f)
#define svm_tone_center  MEM8(0x80098c30)
#define svm_tone_shift   MEM8(0x80098c31)
#define svm_tone_mode    MEM8(0x80098c32)
#define svm_seq_id       MEM16(0x80098c34)
#define svm_vag          MEMS16(0x80098c36)
#define svm_cur_voice    MEM16(0x80098c38)
#define SVM_VAB_LOADED(v) MEM8(0x80098c40 + (v))
#define svm_c50          MEM8(0x80098c50)
#define svm_c98          MEM32(0x80098c98)
#define svm_release_bias MEMS16(0x80098bc0)
#define svm_hist_cursor  MEM32(0x80098adc)
#define SVM_HIST(i)      MEM32(0x80098ae0 + (i) * 4) /* 16 snapshots of "voice idle" masks */
#define svm_hook_a_fn    MEM32(0x80098ad8)
#define svm_hook_b_fn    MEM32(0x80098950)
#define svm_okon1        MEM16(0x80098418)
#define svm_okon2        MEM16(0x8009841a)
#define svm_orev1        MEM16(0x8009841c)
#define svm_orev2        MEM16(0x8009841e)
#define svm_onos1        MEM16(0x80098420)
#define svm_onos2        MEM16(0x80098422)
#define svm_okof1        MEM16(0x80098b20)
#define svm_okof2        MEM16(0x80098b22)
#define SVM_REVERB_ATTR  0x80098b28u        /* SpuReverbAttr scratch */
#define svm_vib_slot     0x80098ce8u        /* SpuInitMalloc table, 32 entries */

/* ----------------------------------------------------- SDK attribute structs */
/* libspu SpuVoiceAttr (0x40 bytes), offsets read from spu_set_voice_attr */
typedef struct SpuVoiceAttr {
	u32 voice;        /* 0x00 bit mask of voices */
	u32 mask;         /* 0x04 which fields are valid; 0 = all */
	s16 vol_l, vol_r; /* 0x08 */
	s16 volmode_l, volmode_r; /* 0x0c */
	s16 volx_l, volx_r; /* 0x10 */
	u16 pitch;        /* 0x14 */
	u16 note;         /* 0x16 hi=note lo=fine */
	u16 sample_note;  /* 0x18 hi=center lo=shift */
	s16 envx;         /* 0x1a */
	u32 addr;         /* 0x1c SPU RAM byte address */
	u32 loop_addr;    /* 0x20 */
	s32 a_mode;       /* 0x24 */
	s32 s_mode;       /* 0x28 */
	s32 r_mode;       /* 0x2c */
	u16 ar, dr, sr, rr, sl; /* 0x30..0x38 */
	u16 adsr1, adsr2; /* 0x3a 0x3c */
} SpuVoiceAttr;

#define SPU_VOICE_VOLL      0x00001
#define SPU_VOICE_VOLR      0x00002
#define SPU_VOICE_VOLMODEL  0x00004
#define SPU_VOICE_VOLMODER  0x00008
#define SPU_VOICE_PITCH     0x00010
#define SPU_VOICE_NOTE      0x00020
#define SPU_VOICE_SAMPLE_NOTE 0x00040
#define SPU_VOICE_WDSA      0x00080
#define SPU_VOICE_ADSR_AMODE 0x00100
#define SPU_VOICE_ADSR_SMODE 0x00200
#define SPU_VOICE_ADSR_RMODE 0x00400
#define SPU_VOICE_ADSR_AR   0x00800
#define SPU_VOICE_ADSR_DR   0x01000
#define SPU_VOICE_ADSR_SR   0x02000
#define SPU_VOICE_ADSR_RR   0x04000
#define SPU_VOICE_ADSR_SL   0x08000
#define SPU_VOICE_LSAX      0x10000
#define SPU_VOICE_ADSR_ADSR1 0x20000
#define SPU_VOICE_ADSR_ADSR2 0x40000

/* libspu SpuCommonAttr (0x28 bytes) */
typedef struct SpuCommonAttr {
	u32 mask;               /* 0x00 */
	s16 mvol_l, mvol_r;     /* 0x04 */
	s16 mvolmode_l, mvolmode_r; /* 0x08 */
	s16 mvolx_l, mvolx_r;   /* 0x0c */
	s16 cd_vol_l, cd_vol_r; /* 0x10 */
	u32 cd_reverb;          /* 0x14 */
	u32 cd_mix;             /* 0x18 */
	s16 ext_vol_l, ext_vol_r; /* 0x1c */
	u32 ext_reverb;         /* 0x20 */
	u32 ext_mix;            /* 0x24 */
} SpuCommonAttr;

/* libspu SpuReverbAttr (0x14 bytes) */
typedef struct SpuReverbAttr {
	u32 mask;               /* 0x00: 1 mode, 2 depthL, 4 depthR, 8 delay, 0x10 feedback */
	u32 mode;               /* 0x04: 0..9, | 0x100 = also clear the work area */
	s16 depth_l, depth_r;   /* 0x08 */
	u32 delay;              /* 0x0c */
	u32 feedback;           /* 0x10 */
} SpuReverbAttr;

/* Reverb preset: a register mask plus the 32 reverb registers (0x44 bytes) */
typedef struct SpuReverbPreset {
	u32 mask;
	s16 reg[32];
} SpuReverbPreset;
#define SPU_REVERB_PRESET_TBL 0x8005a380u /* 10 presets */

/* ------------------------------------------- music driver (game) globals */
#define xa_getloc_result(i) MEM8(0x80097a90 + (i)) /* CdlGetlocL result */
#define xa_fade_total   MEM8(0x80097a98)
#define xa_fade_left    MEM8(0x80097a99)
#define xa_music_volume MEM8(0x80097a9a)  /* base CdMix level 0..255 (per stage) */
#define xa_cur_volume   MEM8(0x80097a9b)
#define XA_LOC_TBL      0x80097aa0u       /* CdlLOC (4 bytes) per XA file */
#define xa_flags        MEM16(0x80097ab4) /* bit0 stop at end (no loop), bit1 fading */
#define xa_position     MEMS32(0x80097ab8)
#define xa_channel      MEMS16(0x80097abc)
#define music_clock     MEMS32(0x80097ac0) /* vblank counter, +1 per tick */
#define xa_mono         MEM8(0x800615cc)
#define XA_SONG_LEN(c)  MEMS32(0x80059c40 + (c) * 4) /* seconds */

/* ---------------------------------------------------- cross-range externs */
/* libcd (neighbour range): 45d4c/45fbc are CdControl-family, 46108 is CdMix. */
extern int  fn_80045d4c(int command, void *param, void *result);
extern int  fn_80045fbc(int command, void *param, void *result);
extern int  fn_80046108(void *cdl_atv);
extern void fn_8003c8d4(int channel, int flag);          /* music opener (range f) */
/* libapi (neighbour range) */
extern void fn_80044f70(void);                           /* ResetCallback */
extern u32  fn_80044fa0(int irq, void (*cb)(void));      /* InterruptCallback */
extern u32  fn_80044fd0(int dma, void (*cb)(void));      /* DMACallback */
extern u32  fn_80045000(void (*cb)(void));               /* VSyncCallback */
extern int  fn_80045a04(void);                           /* GetVideoMode: 0 NTSC, 1 PAL */
extern void fn_80050260(const char *fmt, ...);           /* printf */
extern void fn_80050b80(u32 addr, u32 size);             /* InitHeap */
extern void fn_80050be0(u32 cls, u32 spec);              /* DeliverEvent */
extern u32  fn_80050bf0(u32 cls, u32 spec, u32 mode, void (*fn)(void)); /* OpenEvent */
extern int  fn_80050c00(u32 ev);                         /* WaitEvent */
extern int  fn_80050c20(u32 ev);                         /* EnableEvent */
extern void fn_80050c60(void);                           /* EnterCriticalSection */
extern void fn_80050c70(void);                           /* ExitCriticalSection */
extern void fn_80050d00(u32 spec, u32 target, u32 mode); /* SetRCnt */
extern void fn_80050e38(u32 spec);                       /* root counter op, role not known */
extern void fn_8001d964(void);                           /* game main */
/* libsnd (range h) */
extern void fn_80043230(int on, u32 pitch);              /* normal key on */
extern void fn_80043700(int id, u32 l, u32 r, int flag); /* set sequence volume */
extern void fn_80043c84(int id, void *l, void *r);       /* get sequence volume */
extern void fn_80043d78(int id);                         /* silence sequence voices */
extern int  fn_80043e30(int vab, int prog);              /* select vab+program */

/* ------------------------------------------------ own functions, by file */
/* libspu */
void   spu_set_common_attr(const SpuCommonAttr *a);
u32    spu_init_hw(int flag);
void   spu_write_by_io(const u16 *src, u32 size);
void   spu_dma_done_callback(void);
void   spu_dma_read_start(u32 madr, u16 tsa, s32 blocks);
u32    spu_xfer_op(int op, u32 a, u32 b);
u32    spu_write(u32 src, u32 size);
u32    spu_read(u32 dst, u32 size);
void   spu_set_rxx(int idx, u32 v, int scale);
u32    spu_set_rxx_addr(int idx, u32 addr);
void   spu_dma_timing_write(void);
void   spu_dma_timing_read(void);
void   spu_delay(void);
void   spu_get_all_keys_status(u8 *st);
void   spu_init_ex(int flag);
#define CALL0(a) (((void (*)(void))(uintptr_t)(a))())
void   spu_install_dma_callback(void);
void   spu_set_dma_callback(void (*cb)(void));
void   snd_init(void);
void   ss_init(void);
void   spu_init(void);
u32    spu_clear_reverb_area(u32 mode);
u32    spu_in_memlist(s32 addr);
u32    spu_set_reverb_depth(const SpuReverbAttr *a);
u32    spu_set_reverb_params(const SpuReverbAttr *a);
void   spu_set_reverb_regs(const SpuReverbPreset *p);
u32    spu_set_reverb(int on);
void   spu_set_voice_attr(const SpuVoiceAttr *a);
u32    spu_set_any_voice(int op, u32 mask, int ri_lo, int ri_hi);
void   spu_set_key(int op, u32 mask);
void   spu_set_noise_voice(u32 op, u32 mask);
void   spu_set_reverb_voice(u32 op, u32 mask);
s32    spu_init_malloc(s32 n, u32 *table);
u32    spu_set_noise_clock(u32 n);
/* libsnd */
void   ss_start(int flag);
void   ss_set_tick_mode(u32 mode);
void   ss_tick(void);
void   ss_vsync_handler(void);
void   ss_half_rate_handler(void);
void   ss_seq_replay(s32 access, s16 seq);
void   ss_seq_play(s32 access, s16 seq);
void   ss_seq_pause(u16 access, s16 seq);
void   ss_seq_stop(u16 access, s16 seq);
void   ss_seq_loop_end(u16 access, s32 seq);
s32    ss_read_delta(s32 access, s16 seq);
u32    ss_next_event(s16 access, s16 seq);
void   ss_seq_advance(s32 access, s16 seq);
void   ss_seq_fade_step(u16 access, s32 seq);
void   ss_seq_tempo_step(s32 access, s16 seq);
/* libsnd vm */
void   svm_init(u8 nvoice);
void   svm_reset_voices(void);
void   svm_flush(void);
void   svm_noise_on(u32 voice);
void   svm_voice_off(void);
void   svm_prepare_keyon(void);
void   svm_clear_release_bias(void);
u32    svm_note2pitch(s32 center, s32 shift, s32 note, s32 fine);
u32    svm_note2pitch2(s16 note, s32 fine, u16 center, u32 shift);
u16    svm_pitch_current(void);
u16    svm_pitch_for(s16 note, s16 fine);
s32    ss_ut_key_on_v(u16 voice, s16 vab, u16 prog, s8 tone, u16 note, u16 fine, s16 voll, s16 volr);
u32    ss_ut_key_off_v(u16 voice);
u32    ss_ut_get_vag_atr(s16 vab, s16 prog, s32 tone, u8 *out);
u32    ss_ut_change_pitch(u16 voice, s16 vab, s16 prog, s16 old_note, u32 old_fine, u16 new_note, u16 new_fine);
u32    ss_ut_get_vol_raw(u16 voice, u16 *l, u16 *r);
u32    ss_ut_get_vol(u16 voice, s16 *l, s16 *r);
u32    ss_ut_set_vol(u16 voice, s16 l, s16 r);
s32    ss_ut_set_reverb_type(u16 type);
void   ss_ut_set_reverb_depth(s16 l, s16 r);
u32    ss_ut_reverb_ctl(s32 op);
void   ss_ut_reverb_on(void);
void   ss_set_mvol(s16 l, s16 r);
void   ss_set_reverb_depth_scaled(s16 l, s16 r);
/* music */
void   xa_music_halt(void);
void   xa_music_seek(s32 file_x8);
void   xa_music_set_volume(u8 vol);
void   xa_music_poll_position(void);
void   xa_music_fade_start(u8 frames);
void   xa_music_tick(s32 poll);

#endif /* G_8003CA3C_SND_H */
