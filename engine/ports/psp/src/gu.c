/* gu.c — the fixed-function pipeline's driver for the PSP's graphics chip (gfx/ff.h), through the SDK's sceGu, and the
 * machine's chip as the engine asks for it (bust_ff_machine_chip). .claude/docs/engine/PSP.md "The graphics chip's driver".
 *
 * The driver owns the chip: the frame buffers in its memory (480 x 272 of 8888 or 5551, rows of 512), one display list
 * that a frame's state changes and vertices go into as the runs arrive, and what it draws from: the engine's index planes
 * where the chip can read them in place, copies where it cannot, and a palette of 256 entries for each row a texture
 * is drawn with. Nothing of SDL's renderer may be open beside it.
 *
 * A frame goes into the rectangle of the screen it is given (bust_ff_frame), its corners scaled; without one, or under
 * BUST_GU_FIT=0 (a frame to compare with the software renderer's, pixel by pixel), it is centred, a pixel a pixel. A frame
 * of the console's colour is drawn in 5551 buffers, dithered by the chip when it asks.
 */
#include <stdlib.h>
#include <string.h>

#include <pspdisplay.h>
#include <pspge.h>
#include <pspgu.h>
#include <pspthreadman.h>
#include <psputils.h>

#include "gfx/ff.h"
#include "gfx/ff_place.h"
#include "gfx/ff_screen.h"
#include "util/sect.h"

enum {
	SCREEN_W = 480, SCREEN_H = 272,
	BUF_W = 512,                          /* a frame buffer's row in the chip's memory */
	FRAME_BYTES = BUF_W * SCREEN_H * 4,   /* an 8888 buffer; a 5551 one is half */
	BUFFERS_BYTES = 3 * FRAME_BYTES,      /* the chip's memory the buffers take: 8888, two frames and a picture; 5551, three
	                                       * frames and two pictures */
	FRAME_SLOTS = 3, PICTURE_SLOTS = 2,
	SCREEN_LINES = 286,                   /* the screen's lines from a blank's start to the next one's (sceDisplayGetCurrentHcount) */
	/* The system's wait, called in the last sixth of a millisecond before a blank, comes back at the blank after it (the
	 * call's own time): the count is watched in the screen's last lines (gfx/ff_screen.h), as many as the sound's thread,
	 * which runs above this one, can take between the look at the line and the call (a millisecond), and for their time
	 * at the most */
	NEAR_LINES = 24, NEAR_US = 1700,
	LIST_BYTES = 1 << 18,                 /* the display list: the commands and the runs' vertices. A round's frame fills
	                                       * 115 KB at the most; one that fills it is run to its end and started again */
	LIST_SPARE = 4096,                    /* kept free for the list's own words (its jumps, its calls, a frame's start) and its end */
	BLOCK_VERTICES = 2048,                /* the vertices' memory is taken from the list a block at a time: two full runs */
	KICK_RUNS = 32,                       /* the chip is given the runs written since the last time every so many runs */
	SEG_WORDS = 4096,                     /* the runs' commands are written into memory taken from the list this much a time */
	RUN_WORDS = 32,                       /* the most a run's state and its vertices' address take */
	KEPT_VERTICES = 4096,                 /* a frame's kept corners (`keep`): past them the layer gives the faces as runs.
	                                       * The chip transforms the meshes, and what is left keeps 2,610 at the most */
	TEX_MAX = 512,                        /* a texture's most texels a side */
	VTYPE = GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
	KEPT_VTYPE = GU_TEXTURE_16BIT | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
	/* the chip's commands the runs are written with (a word each: the command in the high byte, as the library's own
	 * calls write them) */
	CMD_VADDR = 0x01, CMD_PRIM = 0x04, CMD_RET = 0x0b, CMD_BASE = 0x10, CMD_VTYPE = 0x12,
	CMD_TME = 0x1e, CMD_DTE = 0x20, CMD_ABE = 0x21, CMD_ATE = 0x22, CMD_STE = 0x24,   /* texture, dither, blend, alpha test, stencil: on */
	CMD_TBP0 = 0xa0, CMD_TBW0 = 0xa8, CMD_CBP = 0xb0, CMD_CBPH = 0xb1, CMD_TSIZE0 = 0xb8,
	CMD_TMODE = 0xc2, CMD_TPSM = 0xc3, CMD_CLOAD = 0xc4, CMD_CMODE = 0xc5, CMD_TFUNC = 0xc9, CMD_TFLUSH = 0xcb,
	CMD_ATEST = 0xdb, CMD_STEST = 0xdc, CMD_SOP = 0xdd, CMD_BLEND = 0xdf, CMD_SFIX = 0xe0, CMD_DFIX = 0xe1,
	CMD_PMSKC = 0xe8, CMD_PMSKA = 0xe9,
	/* the chip's own transform (gfx/mesh_chip.h): the depth buffer after the frames' and the pictures', a
	 * mesh's corners, and the commands of its draws */
	DEPTH_AT = BUFFERS_BYTES,             /* of 8888 buffers */
	/* of 5551 ones the depth follows the five buffers, and after it there is room for a 2D screen drawn at its own size
	 * (reduce): rows a texture can have too */
	DEPTH16_AT = (FRAME_SLOTS + PICTURE_SLOTS) * (FRAME_BYTES / 2),
	WIDE_AT = DEPTH16_AT + BUF_W * SCREEN_H * 2,
	WIDE_W = 704, WIDE_H = 256,
	WIDE_HALF = 256,                      /* the texel column the right part of it is read from (a texture has 512) */
	WIDE_STRIP = 32,                      /* the screen's columns a strip: one the chip's texel cache holds */
	REDUCE_BYTES = 8192,                  /* more of the list than that takes */
	CMD_CLEAR = 0xd3,
	MESH_VTYPE = GU_TEXTURE_16BIT | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
	JOINT_VTYPE = MESH_VTYPE | GU_WEIGHT_8BIT | GU_WEIGHTS(BUST_FF_JOINTS),   /* bust_ff_jvtx */
	JOINT_WORDS = 1 + BUST_FF_JOINTS * 12,
	MESH_WORDS = 48,                      /* a mesh draw's commands past its state: the view's, the node's, its own (run_room: twice) */
	PRIM_MOST = 65532,                    /* a draw command's corners: a multiple of three */
	LIGHT_ROWS = 11,                      /* of four numbers: gu_mesh_shades */
	NEARER_STEPS = 24,                    /* of depth: a decal before its underlay */
	WORLD_NODE = 1, WORLD_EYE = 2,        /* what the chip's world matrix is */
	FRONT_CLOCKWISE = 1,                  /* CMD_CULL: the faces kept turn clockwise on the screen, as the mesh's do */
	CMD_IADDR = 0x02, CMD_CLIP = 0x1c, CMD_CULL_ON = 0x1d, CMD_ZTE = 0x23, CMD_BONEN = 0x2a, CMD_BONED = 0x2b,
	CMD_WORLDN = 0x3a, CMD_WORLDD = 0x3b, CMD_VIEWN = 0x3c, CMD_VIEWD = 0x3d, CMD_PROJN = 0x3e, CMD_PROJD = 0x3f,
	CMD_VPZ_SCALE = 0x44, CMD_VPZ_CENTRE = 0x47, CMD_USCALE = 0x48, CMD_VSCALE = 0x49, CMD_UOFF = 0x4a, CMD_VOFF = 0x4b,
	CMD_CULL = 0x9b, CMD_ZBP = 0x9e, CMD_ZBW = 0x9f, CMD_MINZ = 0xd6, CMD_MAXZ = 0xd7, CMD_ZMSK = 0xe7,
	TEX_WORDS = 6,                        /* a texture's commands: its mode, its texels' kind, its image, the flush */
	TFUNC_2X = 0x10000                    /* GU_FRAGMENT_2X as the library puts it in the texture function's word */
};

/* A command's word. */
#define CMD(c, arg) ((u32)(c) << 24 | ((u32)(arg) & 0xffffffu))

/* A command whose value is a float: its 24 high bits. */
static inline u32 cmdf(u32 const c, f32 const value)
{
	u32 bits;
	memcpy(&bits, &value, sizeof bits);
	return c << 24 | bits >> 8;
}

/* The states the chip was last given; NONE: unknown (a list just started). */
#define NONE 0xffffffffu
#define STENCIL_REF 0xff   /* the mask bit in the frame's alpha, which is the chip's stencil */

/* What the driver did since it was made (logged at its close). */
typedef struct {
	u32 in_place;    /* textures the chip reads from the engine's own plane */
	u32 copied;      /* textures it reads from a copy (a row that is no multiple of 16 texels, a plane off a 16-byte boundary,
	                  * a direct-colour one) */
	u32 full;        /* times the list was run to its end inside a frame because it was full */
	u32 rewrites;    /* and because memory it may still read from was about to be written (a texture's block, a palette row) */
	u32 masked;      /* runs with the mask bit */
} gu_counts;

/* A vertex as VTYPE has it. */
typedef struct {
	f32 u, v;
	u32 colour;   /* 0xAABBGGRR */
	f32 x, y, z;
} gu_vtx;

/* A kept corner as KEPT_VTYPE has it, its texel a whole number as the mesh gives it: the layer's direct form. */
typedef bust_ff_dvtx gu_kvtx;

/* A palette row as the chip loads it: its entries of 8888 (256, or the 16 a four-bit plane can name), made at the row's
 * first use. */
typedef struct {
	u32 *mem;
	u32 serial;   /* the list that last loaded it */
	bool built;
} gu_row;

typedef struct {
	u8 *plane;         /* what the chip reads: a byte a texel or four bits (indexed), or four bytes, rows of `stride` texels */
	bool own;          /* a copy; else the engine's plane */
	bool direct;
	bool nib;          /* four bits a texel: the engine's plane of that kind (texture.h bust_texture.nib) */
	u16 w, h;
	u16 pw, ph;        /* the size the chip is told: the powers of two that hold it */
	u16 stride;
	u16 const *clut;   /* the engine's rows */
	u32 cmd[TEX_WORDS];   /* the commands that make it the chip's texture */
	u32 rows;
	gu_row *row;
	u32 serial;        /* the list that last drew from it */
} gu_tex;

/* A state made ready (the layer's bust_ff_material): what its run writes, looked up once. */
typedef struct {
	bust_ff_state s;
	u32 flags;       /* state_flags of it */
	gu_tex *x;       /* its texture; NULL: none */
	gu_row *row;     /* its palette row; NULL: a direct plane, or no texture */
	u32 clut[4];     /* the commands that load the row */
	u32 made;        /* the driver's count of texture changes it was made under: another, and it is made again */
} gu_mat;

typedef struct bust_gu {
	u32 *list;
	u8 *vram;           /* the chip's memory, uncached */
	u32 vram_addr;
	/* The buffers, as offsets there, and the screen that shows one of them and takes a finished one at a blank while
	 * the next frame is drawn in another (gfx/ff_screen.h). */
	u32 frame_at[FRAME_SLOTS], picture_slot[PICTURE_SLOTS];
	int frames, pictures;   /* how many of each the depth leaves room for */
	u32 draw;           /* the frame's being drawn */
	u32 last;           /* the last finished frame's: what `read` gives, and the last frame as a texture */
	bust_ff_screen screen;
	u32 picture_at;     /* where the picture that waits for the next show is */
	bool open;          /* the list is being filled */
	bool in_frame;      /* a frame was begun and not shown yet */
	bool picture;       /* a picture waits for the next show */
	bool display_on;
	bool deep;          /* the buffers are 8888; else 5551 (the console's colour) */
	bool dither;        /* the shaded runs are dithered (a 5551 frame's) */
	u32 serial;         /* counts the lists */
	int draws;          /* runs in this list */
	int fw, fh;         /* the frame's size */
	bool unscaled;      /* BUST_GU_FIT=0: a frame centred, a pixel a pixel, whatever the picture's rectangle */
	f32 sx, sy;         /* the frame's pixels to the screen's: the scale, then the place */
	int ox, oy;
	int pw, ph;         /* the frame's rectangle where it is drawn: on the screen, or the whole of the wide buffer */
	int at[4];          /* the frame's rectangle on the screen */
	bool wide;          /* the frame is drawn at its own size in the buffer at WIDE_AT, and shrunk to the screen's at its end */
	bool last_wide;     /* the last finished frame was, and that buffer still holds it */
	f32 last_sx, last_sy;   /* the same of the last finished frame (the last frame as a texture) */
	int last_ox, last_oy;
	gu_tex *tex;        /* by id */
	u32 tex_count;
	u32 st_tex_on, st_texture, st_row, st_tcc, st_alpha, st_blend, st_mask, st_dither, st_vtype;
	u32 st_flags;       /* state_flags of the chip's state, or NONE */
	gu_mat mat[BUST_FF_MATERIALS];
	u32 mat_made;       /* counts the changes to a texture, its texels or a palette: what a ready state holds is of one */
	gu_vtx *block;      /* the list's memory for the next vertices, and how many it still holds */
	int block_left;
	gu_kvtx *kept;      /* the frame's kept corners, in memory of their own (a list ended inside the frame leaves them), */
	void *kept_mem;     /* written uncached as the list is: the chip reads them with no cache to write out */
	int kept_count;
	int kept_asked;     /* the corners the last keep_direct made room for */
	/* The runs' commands: written a word at a time into memory taken from the list (which jumps over it), from `seg` on;
	 * the list is made to call them (seg_close), and the next ones follow where those end. */
	u32 *seg, *cmd, *seg_end;
	int unkicked;       /* runs written since the chip was last given them */
	gu_counts counts;
	s32 nudge[2];       /* BUST_GU_NUDGE=X,Y: every corner moved by so many sixteenths of a pixel */
	bust_ff_places places;   /* a drawing space's whole pixels on the screen (gfx/ff_place.h) */
	/* The chip's own transform: on once memory for a mesh was asked for; a frame then has a depth. */
	bool depth_on;
	bool meshed;        /* a mesh was drawn since the last run of corners: the depth's and the winding's switches are its */
	bool node_new;      /* `node` is not the chip's world matrix yet */
	bool joints_new;    /* the joints' matrices asked for are not the chip's yet */
	s32 const (*joint_m)[3][4];
	u16 const *joint_node;
	int joints;
	bust_ff_view view;  /* the view asked for, and the one the chip has (st_view: whether it has any) */
	bust_ff_view view_set;
	s32 node[3][4];
	u32 st_view, st_world, st_cull, st_zmsk, st_nearer, st_tscale;
	u32 mesh_draws;
	f32 lights[LIGHT_ROWS * 4 + 4];   /* the light pass's numbers: 16 bytes' alignment is found inside */
} bust_gu;

static void state_forget(bust_gu *const g)
{
	g->st_tex_on = g->st_texture = g->st_row = g->st_tcc = g->st_alpha = g->st_blend = g->st_mask = g->st_dither = g->st_vtype = NONE;
	g->st_flags = NONE;
	g->st_view = g->st_world = g->st_cull = g->st_zmsk = g->st_nearer = g->st_tscale = NONE;
	g->meshed = true;
}

/* A state's switches in one word: whether it is textured, how a texel's alpha is taken and tested, the blend, the mask,
 * the dither. Two states of one word differ in their texture and row alone. */
static u32 state_flags(u32 const tex_on, u32 const tcc, u32 const alpha, u32 const blend, u32 const mask, u32 const dither)
{
	return tex_on | (tex_on ? tcc : 0) << 1 | alpha << 2 | blend << 10 | mask << 14 | dither << 15;
}

/* The list draws into the frame's buffer (the library's own idea of it is the first one's). */
static void target(bust_gu const *const g)
{
	sceGuDrawBufferList(g->deep ? GU_PSM_8888 : GU_PSM_5551, (void *)(uintptr_t)(g->wide ? WIDE_AT : g->draw), g->wide ? WIDE_W : BUF_W);
}

static void list_open(bust_gu *const g)
{
	if (g->open) {
		return;
	}
	sceGuStart(GU_DIRECT, g->list);
	target(g);
	g->open = true;
	g->serial++;
	g->draws = 0;
	g->block_left = 0;
	g->unkicked = 0;
	g->seg = g->cmd = g->seg_end = NULL;
	state_forget(g);
}

/* The commands written since the last time are the chip's: they end in a return and the list calls them (the library's
 * call tells the chip of the list's new end). Before anything the library writes into the list itself, so the chip
 * reads both in the order they were made. */
static void seg_close(bust_gu *const g)
{
	g->unkicked = 0;
	if (g->cmd == g->seg) {
		return;
	}
	*g->cmd++ = CMD(CMD_RET, 0);
	sceGuCallList(g->seg);
	g->seg = g->cmd;
}

/* The list run to its end: the chip has read all it was given. */
static void settle(bust_gu *const g)
{
	if (!g->open) {
		return;
	}
	seg_close(g);
	sceGuFinish();
	sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
	g->open = false;
}

/* Before memory the list `serial` may still read from is written. */
static void settle_for(bust_gu *const g, u32 const serial)
{
	if (g->open && g->draws && serial == g->serial) {
		settle(g);
		g->counts.rewrites++;
	}
}

/* Memory the chip reads (free). Whole lines of the processor's cache, 64 bytes each, so that no line of it holds a
 * neighbour's bytes, and dropped from that cache: what is written past the cache is not written over by a line an
 * earlier owner left. Within one 16 MB of addresses: a draw gives the chip an address's top bits once (CMD_BASE), then
 * 24 bits a face. */
static void *chip_alloc(size_t const bytes)
{
	enum { LINE = 64, SPAN_BITS = 24 };
	size_t const size = (bytes + LINE - 1) & ~(size_t)(LINE - 1);
	void *mem = aligned_alloc(LINE, size ? size : LINE);
	if (mem && (uintptr_t)mem >> SPAN_BITS != ((uintptr_t)mem + size - 1) >> SPAN_BITS) {
		void *const other = aligned_alloc(LINE, size);   /* the first still held: this one lies elsewhere */
		free(mem);
		mem = other && (uintptr_t)other >> SPAN_BITS == ((uintptr_t)other + size - 1) >> SPAN_BITS ? other : NULL;
		if (!mem) {
			free(other);
		}
	}
	if (mem) {
		sceKernelDcacheWritebackInvalidateRange(mem, (unsigned)(size ? size : LINE));
	}
	return mem;
}

static u16 pow2_over(u32 const n)
{
	u32 p = 1;
	while (p < n) {
		p <<= 1;
	}
	return (u16)p;
}

static void rows_drop(gu_tex *const x)
{
	for (u32 i = 0; i < x->rows && x->row; i++) {
		free(x->row[i].mem);
	}
	bust_free(x->row);
	x->row = NULL;
	x->rows = 0;
}

static void tex_drop(gu_tex *const x)
{
	if (x->own) {
		free(x->plane);
	}
	rows_drop(x);
	memset(x, 0, sizeof *x);
}

/* x's palette rows are t's, none made for the chip yet. */
static bool rows_of(gu_tex *const x, bust_texture const *const t)
{
	x->clut = t->clut;
	x->rows = t->clut_count;
	x->row = bust_calloc(x->rows ? x->rows : 1, sizeof *x->row);
	return x->row != NULL;
}

/* A direct plane's texels as the chip's 8888, the kind in the alpha the runs test (bust_ff_direct_8888). A plain plane's
 * (texture.h) are the chip's words as they stand: its bytes R, G, B, 255. */
static void direct_copy(gu_tex const *const x, bust_texture const *const t, int const x0, int const y0, int const w, int const h)
{
	for (int y = y0; y < y0 + h; y++) {
		if (t->plain) {
			memcpy((u32 *)(void *)x->plane + (size_t)y * x->stride + (size_t)x0, t->rgba + ((size_t)y * t->w + (size_t)x0) * 4, (size_t)w * 4);
			continue;
		}
		bust_ff_direct_8888(t->rgba + ((size_t)y * t->w + (size_t)x0) * 4, (u32 *)(void *)x->plane + (size_t)y * x->stride + (size_t)x0, (size_t)w);
	}
}

static void index_copy(gu_tex const *const x, bust_texture const *const t, int const x0, int const y0, int const w, int const h)
{
	if (x->nib) {   /* whole rows: both are rows of the same bytes */
		memcpy(x->plane + (size_t)y0 * (x->stride / 2), t->nib + (size_t)y0 * (x->stride / 2), (size_t)h * (x->stride / 2));
		return;
	}
	for (int y = y0; y < y0 + h; y++) {
		memcpy(x->plane + (size_t)y * x->stride + (size_t)x0, t->index + (size_t)y * t->w + (size_t)x0, (size_t)w);
	}
}

/* A texture's commands as the library's sceGuTexMode and sceGuTexImage write them: no mip level, rows as they lie, the
 * texels' kind, level 0's address, row and size (the powers of two as exponents), then the flush. */
static void tex_words(u32 cmd[TEX_WORDS], int const psm, u32 const w, u32 const h, u32 const stride, uintptr_t const plane)
{
	cmd[0] = CMD(CMD_TMODE, 0);
	cmd[1] = CMD(CMD_TPSM, psm);
	cmd[2] = CMD(CMD_TBP0, plane);
	cmd[3] = CMD(CMD_TBW0, ((plane >> 8) & 0xf0000) | stride);
	cmd[4] = CMD(CMD_TSIZE0, (u32)(31 - __builtin_clz(h & 0x3ff)) << 8 | (u32)(31 - __builtin_clz(w & 0x3ff)));
	cmd[5] = CMD(CMD_TFLUSH, 0);
}

/* The rows y0 to y0 + h of x's plane out of the processor's cache: the chip reads the memory itself. */
static void plane_written(gu_tex const *const x, int const y0, int const h)
{
	size_t const row = x->nib ? x->stride / 2 : (size_t)x->stride * (x->direct ? 4 : 1);
	sceKernelDcacheWritebackRange(x->plane + (size_t)y0 * row, (unsigned)((size_t)h * row));
}

static void gu_texture(void *const self, u32 const id, bust_texture const *const t)
{
	bust_gu *const g = self;
	if (id >= g->tex_count) {
		if (!t) {
			return;
		}
		u32 const n = id + 64;
		gu_tex *const grown = bust_realloc(g->tex, (size_t)n * sizeof *grown);
		if (!grown) {
			return;
		}
		memset(grown + g->tex_count, 0, (size_t)(n - g->tex_count) * sizeof *grown);
		g->tex = grown;
		g->tex_count = n;
	}
	gu_tex *const x = &g->tex[id];
	settle_for(g, x->serial);
	if (g->st_texture == id) {
		g->st_texture = g->st_row = NONE;
	}
	g->mat_made++;
	u8 *const texels = t ? t->nib ? t->nib : t->index : NULL;
	if (t && !t->direct && !texels && x->plane && x->own && !x->direct && !x->nib && x->w == t->w && x->h == t->h) {
		/* the renderer gave its plane up to this copy (gu_texture_read): the copy stays, under the rows as they are now */
		rows_drop(x);
		if (!rows_of(x, t)) {
			x->rows = 0;   /* the copy is the only one: it stays, drawn again once a palette notice finds the rows */
		}
		return;
	}
	tex_drop(x);
	if (!t || !t->w || !t->h || (t->direct ? !t->rgba : !texels)) {
		return;
	}
	x->direct = t->direct;
	x->w = (u16)t->w;
	x->h = (u16)t->h;
	x->pw = pow2_over(t->w);
	x->ph = pow2_over(t->h);
	if (t->direct && t->plain && t->w % 4 == 0 && ((uintptr_t)t->rgba & 15) == 0) {
		/* a plain plane's bytes are the chip's words, and its rows are whole runs of 16 bytes: read where it lies */
		x->stride = (u16)t->w;
		x->plane = t->rgba;
		g->counts.in_place++;
	} else if (t->direct) {
		x->stride = x->pw;
		x->plane = chip_alloc((size_t)x->stride * x->h * 4);
		if (!x->plane) {
			return;
		}
		x->own = true;
		direct_copy(x, t, 0, 0, (int)t->w, (int)t->h);
		g->counts.copied++;
	} else {
		/* the chip reads rows of a multiple of 16 bytes from a 16-byte boundary: a four-bit plane's are that already */
		x->nib = t->nib != NULL;
		if ((x->nib || t->w % 16 == 0) && ((uintptr_t)texels & 15) == 0) {
			x->stride = (u16)(x->nib ? bust_texture_nib_row(t->w) * 2 : t->w);
			x->plane = texels;
			g->counts.in_place++;
		} else {
			x->stride = (u16)(x->nib ? bust_texture_nib_row(t->w) * 2 : (t->w + 15) & ~15u);
			x->plane = chip_alloc(x->nib ? (size_t)x->stride / 2 * x->h : (size_t)x->stride * x->h);
			if (!x->plane) {
				return;
			}
			x->own = true;
			index_copy(x, t, 0, 0, (int)t->w, (int)t->h);
			g->counts.copied++;
		}
		if (!rows_of(x, t)) {
			tex_drop(x);
			return;
		}
	}
	tex_words(x->cmd, x->direct ? GU_PSM_8888 : x->nib ? GU_PSM_T4 : GU_PSM_T8, x->pw, x->ph, x->stride, (uintptr_t)x->plane);
	plane_written(x, 0, x->h);
}

static void gu_texels(void *const self, u32 const id, bust_texture const *const t, int const x0, int const y0, int const w, int const h)
{
	bust_gu *const g = self;
	gu_tex *const x = id < g->tex_count ? &g->tex[id] : NULL;
	bool const inside = x0 >= 0 && y0 >= 0 && w > 0 && h > 0 && t && x0 + w <= (int)t->w && y0 + h <= (int)t->h;
	if (!x || !x->plane || !t || t->direct != x->direct || t->w != x->w || t->h != x->h || x->nib != (t->nib != NULL)
		|| (!x->own && x->plane != (t->direct ? t->rgba : t->nib ? t->nib : t->index)) || !inside) {
		gu_texture(self, id, t);   /* another plane than the one known, or a block that is not one rectangle of it */
		return;
	}
	settle_for(g, x->serial);
	g->mat_made++;
	if (x->own && x->direct) {
		direct_copy(x, t, x0, y0, w, h);
	} else if (x->own) {
		index_copy(x, t, x0, y0, w, h);
	}
	plane_written(x, y0, h);
	if (g->st_texture == id) {
		g->st_texture = g->st_row = NONE;   /* set again: the chip keeps texels it has read */
	}
}

/* The driver's own copy of an index plane of bytes, its rows cut back to the texture's width. */
static bool gu_texture_read(void *const self, u32 const id, u8 *const out)
{
	bust_gu const *const g = self;
	gu_tex const *const x = id < g->tex_count ? &g->tex[id] : NULL;
	if (!x || !x->plane || !x->own || x->direct || x->nib) {
		return false;
	}
	for (u32 y = 0; out && y < x->h; y++) {
		memcpy(out + (size_t)y * x->w, x->plane + (size_t)y * x->stride, x->w);
	}
	return true;
}

static void gu_palette(void *const self, u32 const id, bust_texture const *const t, u32 const row)
{
	bust_gu *const g = self;
	gu_tex *const x = id < g->tex_count ? &g->tex[id] : NULL;
	if (!x || !x->plane || !t || x->direct || t->clut_count != x->rows) {
		gu_texture(self, id, t);
		return;
	}
	x->clut = t->clut;
	if (row >= x->rows) {
		return;
	}
	settle_for(g, x->row[row].serial);
	g->mat_made++;
	x->row[row].built = false;
	if (g->st_texture == id && g->st_row == row) {
		g->st_row = NONE;
	}
}

/* The entries of one of x's palette rows that the chip is given: those its texels can name. */
static u32 row_count(gu_tex const *const x) { return x->nib ? 16 : 256; }

/* x's palette row for the chip: an entry's alpha says its kind (bust_ff_row_8888). */
static u32 const *row_entries(bust_gu const *const g, gu_tex const *const x, u32 const row)
{
	gu_row *const r = &x->row[row];
	u32 const entries = row_count(x);
	if (!r->mem) {
		r->mem = chip_alloc(entries * sizeof(u32));
		if (!r->mem) {
			return NULL;
		}
		r->built = false;
	}
	if (!r->built) {
		u32 all[256];
		bust_ff_row_8888(x->clut + (size_t)row * 256, all);
		memcpy(r->mem, all, entries * sizeof(u32));
		sceKernelDcacheWritebackRange(r->mem, entries * sizeof(u32));
		r->built = true;
	}
	r->serial = g->serial;
	return r->mem;
}

/* The chip's state for a run of s, written into the run's commands (RUN_WORDS of room: what changed since the run
 * before, each as the library's own call writes it); false when the run cannot be drawn. */
static bool state_set(bust_gu *const g, bust_ff_state const *const s)
{
	u32 *c = g->cmd;
	u32 const tex_on = s->texture != 0;
	u32 tcc = GU_TCC_RGBA, alpha = 0;
	if (tex_on && s->texture == BUST_GFX_FRAME_TEXTURE) {
		tcc = GU_TCC_RGB;   /* its alpha is the mask bits, not a kind */
		if (g->st_texture != s->texture) {
			tex_words(c, g->deep ? GU_PSM_8888 : GU_PSM_5551, BUF_W, BUF_W, BUF_W, (uintptr_t)(g->vram_addr + g->last));
			c += TEX_WORDS;
			g->st_texture = s->texture;
			g->st_row = NONE;
		}
	} else if (tex_on) {
		gu_tex *const x = s->texture < g->tex_count ? &g->tex[s->texture] : NULL;
		if (!x || !x->plane || (!x->direct && s->row >= x->rows)) {
			return false;
		}
		if (g->st_texture != s->texture) {
			memcpy(c, x->cmd, sizeof x->cmd);
			c += TEX_WORDS;
			g->st_texture = s->texture;
			g->st_row = NONE;
		}
		if (!x->direct && g->st_row != s->row) {
			uintptr_t const entries = (uintptr_t)row_entries(g, x, s->row);
			if (!entries) {
				g->cmd = c;
				return false;
			}
			*c++ = CMD(CMD_CMODE, GU_PSM_8888 | 0xff << 8);   /* 8888 entries, the index as it is */
			*c++ = CMD(CMD_CBP, entries);
			*c++ = CMD(CMD_CBPH, (entries >> 8) & 0xf0000);
			*c++ = CMD(CMD_CLOAD, row_count(x) / 8);
			g->st_row = s->row;
		}
		x->serial = g->serial;
		alpha = s->texels;
	}
	if (g->st_tex_on != tex_on) {
		*c++ = CMD(CMD_TME, tex_on);
		g->st_tex_on = tex_on;
	}
	if (tex_on && g->st_tcc != tcc) {
		*c++ = CMD(CMD_TFUNC, TFUNC_2X | tcc << 8 | GU_TFX_MODULATE);
		g->st_tcc = tcc;
	}
	if (g->st_alpha != alpha) {
		*c++ = CMD(CMD_ATE, alpha != 0);
		if (alpha == BUST_FF_CLEAR) {
			*c++ = CMD(CMD_ATEST, GU_EQUAL | BUST_FF_ALPHA_CLEAR << 8 | 0xff << 16);
		} else if (alpha == BUST_FF_SET) {
			*c++ = CMD(CMD_ATEST, GU_EQUAL | BUST_FF_ALPHA_SET << 8 | 0xff << 16);
		} else if (alpha) {
			*c++ = CMD(CMD_ATEST, GU_GREATER | 0 << 8 | 0xff << 16);
		}
		g->st_alpha = alpha;
	}
	if (g->st_blend != s->blend) {
		*c++ = CMD(CMD_ABE, s->blend != BUST_BLEND_OPAQUE);
		if (s->blend != BUST_BLEND_OPAQUE) {
			/* the run's colour and the frame's, each times a fixed one: half of each, unless the blend says otherwise */
			u32 op = GU_ADD, runs = 0x808080, frames = 0x808080;
			if (s->blend == BUST_BLEND_ADDITIVE) {
				runs = frames = 0xffffff;
			} else if (s->blend == BUST_BLEND_SUBTRACTIVE) {
				op = GU_REVERSE_SUBTRACT;
				runs = frames = 0xffffff;
			} else if (s->blend == BUST_BLEND_QUARTER) {
				runs = 0x404040;
				frames = 0xffffff;
			}
			*c++ = CMD(CMD_BLEND, op << 8 | GU_FIX | GU_FIX << 4);
			*c++ = CMD(CMD_SFIX, runs);
			*c++ = CMD(CMD_DFIX, frames);
		}
		g->st_blend = s->blend;
	}
	if (g->st_mask != (u32)s->mask) {
		*c++ = CMD(CMD_STE, s->mask);
		if (s->mask) {
			/* a pixel a masked run drew is marked, and marked pixels are skipped */
			*c++ = CMD(CMD_STEST, GU_NOTEQUAL | STENCIL_REF << 8 | 0xff << 16);
			*c++ = CMD(CMD_SOP, GU_KEEP | GU_KEEP << 8 | GU_REPLACE << 16);
			*c++ = CMD(CMD_PMSKC, 0);
			*c++ = CMD(CMD_PMSKA, 0);
		} else {
			*c++ = CMD(CMD_PMSKC, 0);
			*c++ = CMD(CMD_PMSKA, 0xff);   /* the marks stay */
		}
		g->st_mask = s->mask;
	}
	u32 const dither = g->dither && s->shaded;
	if (g->st_dither != dither) {
		*c++ = CMD(CMD_DTE, dither);
		g->st_dither = dither;
	}
	g->st_flags = state_flags(tex_on, tcc, alpha, s->blend, s->mask, dither);
	g->cmd = c;
	return true;
}

/* The list's memory for a run's `count` vertices. A block is taken from the list in one go (the library's call tells the
 * chip of the list's new end: a system call), so a run costs none. */
static gu_vtx *vertices(bust_gu *const g, int const count)
{
	if (count > g->block_left) {
		g->block = sceGuGetMemory(BLOCK_VERTICES * (int)sizeof(gu_vtx));
		g->block_left = BLOCK_VERTICES;
		g->unkicked = 0;
	}
	gu_vtx *const o = g->block;
	g->block += count;
	g->block_left -= count;
	return o;
}

/* The words to take from the list for `words` more of the runs' commands and the return after them: none where the
 * memory taken last holds them. */
static int seg_short(bust_gu const *const g, int const words)
{
	if (g->cmd && g->seg_end - g->cmd > words) {
		return 0;
	}
	return words >= SEG_WORDS ? words + 1 : SEG_WORDS;
}

/* The list's room for a run's commands (two a face at most) and `count` vertices of its own. */
static void run_room(bust_gu *const g, int const count, int const faces)
{
	int const words = RUN_WORDS + faces * 2;
	int const block = count > g->block_left ? BLOCK_VERTICES * (int)sizeof(gu_vtx) + 8 : 0;
	int const short_by = seg_short(g, words) * (int)sizeof(u32);
	if (g->open && (block || short_by) && sceGuCheckList() + block + short_by + LIST_SPARE > LIST_BYTES) {
		settle(g);
		g->counts.full++;
	}
	list_open(g);
	int const take = seg_short(g, words);
	if (take) {   /* what is written goes to the chip, and the commands go on in new memory */
		seg_close(g);
		g->seg = g->cmd = sceGuGetMemory(take * (int)sizeof(u32));
		g->seg_end = g->seg + take;
	}
}

/* A run's start: its room, then the chip's state (false: it is not drawn). */
static bool run_start(bust_gu *const g, bust_ff_state const *const s, int const count, int const faces)
{
	run_room(g, count, faces);
	return state_set(g, s);
}

/* The same, and the memory of the run's `count` vertices (NULL: it is not drawn). */
static gu_vtx *run_begin(bust_gu *const g, bust_ff_state const *const s, int const count, int const faces)
{
	if (count < 3 || count > BLOCK_VERTICES || faces < 1 || !run_start(g, s, count, faces)) {
		return NULL;
	}
	return vertices(g, count);
}

/* A run's draws are written: the chip is given the runs every KICK_RUNS-th time. */
static void run_done(bust_gu *const g, bust_ff_state const *const s)
{
	if (++g->unkicked >= KICK_RUNS) {
		seg_close(g);
	}
	g->draws++;
	if (s->mask) {
		g->counts.masked++;
	}
}

/* A run's draws, its vertices written at `first`: a draw command a quad (a fan: the triangles 0 1 2 and 0 2 3) and one
 * for each stretch of triangles. The chip reads a draw's vertices from where the one before ended, so the address is
 * given once. The commands are written into the list as they are, without the library's draw call: that tells the chip
 * of the list's end at every call, which the blocks and run_done do instead. */
/* A run of corners after a mesh's draw: tested, writing no depth, whatever its winding. */
static u32 *unmeshed(bust_gu *const g, u32 *c)
{
	if (!g->depth_on || !g->meshed) {
		return c;
	}
	if (g->st_zmsk != 1) {
		*c++ = CMD(CMD_ZMSK, 1);
		g->st_zmsk = 1;
	}
	if (g->st_cull != 0) {
		*c++ = CMD(CMD_CULL_ON, 0);
		g->st_cull = 0;
	}
	g->meshed = false;
	return c;
}

static void run_draw(bust_gu *const g, bust_ff_state const *const s, gu_vtx const *const first, u8 const *const nverts, int const faces)
{
	u32 *c = unmeshed(g, g->cmd);
	if (g->st_vtype != VTYPE) {
		*c++ = CMD(CMD_VTYPE, VTYPE);
		g->st_vtype = VTYPE;
	}
	*c++ = CMD(CMD_BASE, ((uintptr_t)first >> 8) & 0xf0000);
	*c++ = CMD(CMD_VADDR, (uintptr_t)first);
	for (int i = 0; i < faces;) {
		if (nverts[i] == 4) {
			*c++ = CMD(CMD_PRIM, GU_TRIANGLE_FAN << 16 | 4);
			i++;
			continue;
		}
		int n = 0;
		while (i < faces && nverts[i] == 3) {
			n += 3;
			i++;
		}
		*c++ = CMD(CMD_PRIM, GU_TRIANGLES << 16 | n);
	}
	g->cmd = c;
	run_done(g, s);
}

/* A corner's colour for the chip, 0xffBBGGRR. The chip's texel times colour is texel * (colour + 1) / 128 (Inferred:
 * PPSSPP's GetTextureFunctionOutput), the console's texel * colour / 128: a textured corner's channels (`less`) go one
 * lower, so 128 leaves a texel as it is. */
static inline u32 corner_colour(u32 const rgb, bool const less)
{
	return bust_ff_direct_colour(rgb, less);
}

/* A run: its vertices written once (a texel's place: the texture's own, or the last frame's where its picture was put),
 * then its draws. */
static void gu_run(void *const self, bust_ff_state const *const s, bust_ff_vtx const *const v, int const count, u8 const *const nverts, int const faces)
{
	bust_gu *const g = self;
	gu_vtx *o = run_begin(g, s, count, faces);
	if (!o) {
		return;
	}
	gu_vtx const *const first = o;
	bool const frame = s->texture == BUST_GFX_FRAME_TEXTURE;
	f32 const us = g->last_sx, vs = g->last_sy, uo = (f32)g->last_ox, vo = (f32)g->last_oy;
	f32 const sx = g->sx * (f32)BUST_FF_SUB, sy = g->sy * (f32)BUST_FF_SUB;
	s32 const ox = g->ox * BUST_FF_SUB + g->nudge[0], oy = g->oy * BUST_FF_SUB + g->nudge[1];
	bool const less = s->texture != 0;
	bust_ff_vtx const *c = v;
	for (int i = 0; i < count; i++, o++, c++) {
		if (frame) {
			o->u = c->u * us + uo;
			o->v = c->v * vs + vo;
		} else {
			o->u = c->u;
			o->v = c->v;
		}
		o->colour = corner_colour((u32)c->r | (u32)c->g << 8 | (u32)c->b << 16, less);
		o->x = bust_ff_place(c->x, sx, ox);
		o->y = bust_ff_place(c->y, sy, oy);
		o->z = c->z;
	}
	run_draw(g, s, first, nverts, faces);
}

/* The same of corners on whole pixels of a space the frame's pixels are wx, wy times: a corner's place is read from the
 * tables (gfx/ff_place.h), the one bust_ff_place gives its place in the frame. */
static void gu_run_whole(void *const self, bust_ff_state const *const s, bust_ff_wvtx const *const v, int const count, u8 const *const nverts,
	int const faces, f32 const wx, f32 const wy)
{
	bust_gu *const g = self;
	gu_vtx *o = run_begin(g, s, count, faces);
	if (!o) {
		return;
	}
	gu_vtx const *const first = o;
	bool const frame = s->texture == BUST_GFX_FRAME_TEXTURE;
	f32 const us = g->last_sx, vs = g->last_sy, uo = (f32)g->last_ox, vo = (f32)g->last_oy;
	f32 const sx = g->sx * (f32)BUST_FF_SUB, sy = g->sy * (f32)BUST_FF_SUB;
	s32 const ox = g->ox * BUST_FF_SUB + g->nudge[0], oy = g->oy * BUST_FF_SUB + g->nudge[1];
	bust_ff_places_for(&g->places, wx, wy, sx, sy, ox, oy);
	bust_ff_places const *const table = &g->places;
	bool const less = s->texture != 0;
	bust_ff_wvtx const *c = v;
	for (int i = 0; i < count; i++, o++, c++) {
		f32 const u = (f32)c->u, w = (f32)c->v;
		o->u = frame ? u * us + uo : u;
		o->v = frame ? w * vs + vo : w;
		o->colour = corner_colour(c->rgb, less);
		o->x = bust_ff_places_x(table, c->x);
		o->y = bust_ff_places_y(table, c->y);
		o->z = 0.0f;
	}
	run_draw(g, s, first, nverts, faces);
}

/* Corners kept for the frame: written once in the chip's form, as gu_run_whole writes a run's (a textured face's colour by
 * the corner's own mark), for the faces that name them. */
static int gu_keep(void *const self, bust_ff_wvtx const *const v, int const count, f32 const wx, f32 const wy)
{
	bust_gu *const g = self;
	if (count <= 0 || count > KEPT_VERTICES - g->kept_count) {
		return -1;
	}
	f32 const sx = g->sx * (f32)BUST_FF_SUB, sy = g->sy * (f32)BUST_FF_SUB;
	s32 const ox = g->ox * BUST_FF_SUB + g->nudge[0], oy = g->oy * BUST_FF_SUB + g->nudge[1];
	bust_ff_places_for(&g->places, wx, wy, sx, sy, ox, oy);
	bust_ff_places const *const table = &g->places;
	int const at = g->kept_count;
	gu_kvtx *o = &g->kept[at];
	bust_ff_wvtx const *c = v;
	for (int i = 0; i < count; i++, o++, c++) {
		o->u = c->u;
		o->v = c->v;
		o->colour = corner_colour(c->rgb & 0xffffffu, (c->rgb & BUST_FF_KEPT_TEXTURED) != 0);
		o->x = bust_ff_places_x(table, c->x);
		o->y = bust_ff_places_y(table, c->y);
		o->z = 0.0f;
	}
	g->kept_count += count;
	return at;
}

/* Room for kept corners the caller writes itself, in the chip's form (the layer's direct one), and what it writes them
 * from: the places' table, and a textured face's colour one lower as corner_colour makes it. */
static int gu_keep_direct(void *const self, int const count, f32 const wx, f32 const wy, bust_ff_direct *const out)
{
	bust_gu *const g = self;
	if (count <= 0 || count > KEPT_VERTICES - g->kept_count) {
		return -1;
	}
	f32 const sx = g->sx * (f32)BUST_FF_SUB, sy = g->sy * (f32)BUST_FF_SUB;
	s32 const ox = g->ox * BUST_FF_SUB + g->nudge[0], oy = g->oy * BUST_FF_SUB + g->nudge[1];
	bust_ff_places_for(&g->places, wx, wy, sx, sy, ox, oy);
	int const at = g->kept_count;
	*out = (bust_ff_direct){ .v = &g->kept[at], .places = &g->places, .textured_less = true };
	g->kept_asked = count;
	g->kept_count += count;
	return at;
}

static void gu_keep_trim(void *const self, int const used)
{
	bust_gu *const g = self;
	if (used >= 0 && used <= g->kept_asked) {
		g->kept_count -= g->kept_asked - used;
	}
	g->kept_asked = 0;
}

/* The draws of faces whose corners are kept, the run's state set: a draw a face, the vertices' address given where a
 * face's do not follow the one before's. */
static void kept_draw(bust_gu *const g, bust_ff_state const *const s, int const *const at, u8 const *const nverts, int const faces)
{
	u32 *c = unmeshed(g, g->cmd);
	if (g->st_vtype != KEPT_VTYPE) {
		*c++ = CMD(CMD_VTYPE, KEPT_VTYPE);
		g->st_vtype = KEPT_VTYPE;
	}
	*c++ = CMD(CMD_BASE, ((uintptr_t)g->kept >> 8) & 0xf0000);
	int next = -1;
	for (int i = 0; i < faces; i++) {
		if (at[i] != next) {
			*c++ = CMD(CMD_VADDR, (uintptr_t)&g->kept[at[i]]);
		}
		*c++ = CMD(CMD_PRIM, nverts[i] == 4 ? GU_TRIANGLE_FAN << 16 | 4 : GU_TRIANGLES << 16 | 3);
		next = at[i] + nverts[i];
	}
	g->cmd = c;
	run_done(g, s);
}

static void gu_run_kept(void *const self, bust_ff_state const *const s, int const *const at, u8 const *const nverts, int const faces)
{
	bust_gu *const g = self;
	if (faces < 1 || !run_start(g, s, 0, faces)) {
		return;
	}
	kept_draw(g, s, at, nverts, faces);
}

/* A state made ready under a number: its texture and row found, the row's entries made, its switches in a word. */
static bool gu_material(void *const self, int const slot, bust_ff_state const *const s)
{
	bust_gu *const g = self;
	if (slot < 0 || slot >= BUST_FF_MATERIALS || s->texture == BUST_GFX_FRAME_TEXTURE) {
		return false;
	}
	gu_mat *const m = &g->mat[slot];
	m->made = 0;
	m->s = *s;
	m->x = NULL;
	m->row = NULL;
	u32 alpha = 0;
	if (s->texture) {
		gu_tex *const x = s->texture < g->tex_count ? &g->tex[s->texture] : NULL;
		if (!x || !x->plane || (!x->direct && s->row >= x->rows)) {
			return false;
		}
		m->x = x;
		if (!x->direct) {
			uintptr_t const entries = (uintptr_t)row_entries(g, x, s->row);
			if (!entries) {
				return false;
			}
			m->row = &x->row[s->row];
			m->clut[0] = CMD(CMD_CMODE, GU_PSM_8888 | 0xff << 8);
			m->clut[1] = CMD(CMD_CBP, entries);
			m->clut[2] = CMD(CMD_CBPH, (entries >> 8) & 0xf0000);
			m->clut[3] = CMD(CMD_CLOAD, row_count(x) / 8);
		}
		alpha = s->texels;
	}
	m->flags = state_flags(s->texture != 0, GU_TCC_RGBA, alpha, s->blend, s->mask, g->dither && s->shaded);
	m->made = g->mat_made;
	return true;
}

/* A run of kept faces under a ready state. Where the chip's switches are the state's already (the materials of a
 * dancer differ in their palette row) its texture and row alone are compared and written. */
static void gu_run_material(void *const self, int const slot, int const *const at, u8 const *const nverts, int const faces)
{
	bust_gu *const g = self;
	gu_mat *const m = &g->mat[slot];
	if (faces < 1) {
		return;
	}
	if (m->made != g->mat_made) {   /* a texture changed since: what it holds is looked up again */
		bust_ff_state const s = m->s;
		if (!gu_material(self, slot, &s)) {
			return;
		}
	}
	run_room(g, 0, faces);
	if (g->st_flags != m->flags) {
		if (!state_set(g, &m->s)) {
			return;
		}
	} else if (m->x) {
		u32 *c = g->cmd;
		if (g->st_texture != m->s.texture) {
			memcpy(c, m->x->cmd, sizeof m->x->cmd);
			c += TEX_WORDS;
			g->st_texture = m->s.texture;
			g->st_row = NONE;
		}
		if (m->row && g->st_row != m->s.row) {
			c[0] = m->clut[0]; c[1] = m->clut[1]; c[2] = m->clut[2]; c[3] = m->clut[3];
			c += 4;
			g->st_row = m->s.row;
			m->row->serial = g->serial;
		}
		m->x->serial = g->serial;
		g->cmd = c;
	}
	kept_draw(g, &m->s, at, nverts, faces);
}

/* Memory the chip reads, written through the pointer given (past the processor's cache, as the kept corners are). */
static void *gu_chip_mem(void *const self, size_t const bytes)
{
	bust_gu *const g = self;
	void *const mem = chip_alloc(bytes);
	if (!mem) {
		return NULL;
	}
	g->depth_on = true;
	return (void *)(uintptr_t)((uintptr_t)mem | 0x40000000u);
}

static void gu_chip_mem_free(void *const self, void *const mem)
{
	bust_gu *const g = self;
	settle(g);   /* the list may still name it */
	free((void *)(uintptr_t)((uintptr_t)mem & ~(uintptr_t)0x40000000u));
}

/* The chip drops a face whole when a corner lands outside its drawing space of 4096 pixels a side, whose middle is the
 * screen's: 2048 pixels either way, which is 4.26 widths of the widest frame (the screen's 480) and 7.5 heights of the
 * tallest (272). A corner within these of the frame's middle is inside it. */
static f32 const MESH_REACH_X = 4.0f, MESH_REACH_Y = 7.0f;

static void gu_mesh_view(void *const self, bust_ff_view const *const view)
{
	bust_gu *const g = self;
	g->view = *view;
}

static void gu_mesh_node(void *const self, s32 const m[3][4])
{
	bust_gu *const g = self;
	memcpy(g->node, m, sizeof g->node);
	g->node_new = true;
}

/* The view's commands: the projection that puts a corner at (x, y, z) from the eye on the screen's pixel the view says
 * (the frame's pixel, scaled and placed as the runs' corners are) with the depth bust_ff_depth gives its distance, no
 * view matrix (a node's matrix goes to the eye's space), the faces cut at the nearest depth. The library's viewport is
 * the screen's: x = 240 x' + 240, y = 136 - 136 y'. */
static u32 *view_words(bust_gu *const g, u32 *c)
{
	bust_ff_view const *const v = &g->view;
	if (g->st_view == NONE) {
		*c++ = CMD(CMD_VIEWN, 0);
		for (int i = 0; i < 12; i++) {
			*c++ = cmdf(CMD_VIEWD, i % 4 == 0 ? 1.0f : 0.0f);
		}
		*c++ = cmdf(CMD_VPZ_SCALE, 32767.5f);
		*c++ = CMD(CMD_MINZ, 0);
		*c++ = CMD(CMD_MAXZ, 65535);
		*c++ = CMD(CMD_CLIP, 1);
		*c++ = CMD(CMD_CULL, FRONT_CLOCKWISE);
		*c++ = cmdf(CMD_UOFF, 0.0f);
		*c++ = cmdf(CMD_VOFF, 0.0f);
	} else if (!memcmp(v, &g->view_set, sizeof *v)) {
		return c;
	}
	f32 const hw = (f32)SCREEN_W * 0.5f, hh = (f32)SCREEN_H * 0.5f;
	f32 const px = v->cx * g->sx + (f32)g->ox + (f32)g->nudge[0] * (1.0f / (f32)BUST_FF_SUB);
	f32 const py = v->cy * g->sy + (f32)g->oy + (f32)g->nudge[1] * (1.0f / (f32)BUST_FF_SUB);
	f32 const m[16] = {
		v->kx * g->sx / hw, 0.0f, 0.0f, 0.0f,
		0.0f, -(v->ky * g->sy) / hh, 0.0f, 0.0f,
		(px - hw) / hw, (hh - py) / hh, 1.0f, 1.0f,
		0.0f, 0.0f, -2.0f * BUST_FF_NEAR, 0.0f,
	};
	*c++ = CMD(CMD_PROJN, 0);
	for (int i = 0; i < 16; i++) {
		*c++ = cmdf(CMD_PROJD, m[i]);
	}
	g->view_set = *v;
	g->st_view = 1;
	return c;
}

/* The chip's world matrix: the node's, from the coprocessor's integers ((t + R . p) / 4096), or none for corners given
 * in the eye's space. */
static void gu_mesh_joints(void *const self, s32 const (*const node_m)[3][4], u16 const *const node, int const count)
{
	bust_gu *const g = self;
	g->joint_m = node_m;
	g->joint_node = node;
	g->joints = count < BUST_FF_JOINTS ? count : BUST_FF_JOINTS;
	g->joints_new = true;
}

/* The joints' matrices, as world_words gives a node's: the chip blends a corner between them by its weights. */
static u32 *joint_words(bust_gu *const g, u32 *c)
{
	if (!g->joints_new) {
		return c;
	}
	*c++ = CMD(CMD_BONEN, 0);
	for (int i = 0; i < g->joints; i++) {
		s32 const (*const m)[4] = g->joint_m[g->joint_node[i]];
		for (int col = 0; col < 4; col++) {
			for (int row = 0; row < 3; row++) {
				*c++ = cmdf(CMD_BONED, (f32)m[row][col] * (1.0f / 4096.0f));
			}
		}
	}
	g->joints_new = false;
	return c;
}

static u32 *world_words(bust_gu *const g, u32 *c, bool const eye)
{
	if (eye) {
		if (g->st_world == WORLD_EYE) {
			return c;
		}
		*c++ = CMD(CMD_WORLDN, 0);
		for (int i = 0; i < 12; i++) {
			*c++ = cmdf(CMD_WORLDD, i % 4 == 0 ? 1.0f : 0.0f);
		}
		g->st_world = WORLD_EYE;
		return c;
	}
	if (g->st_world == WORLD_NODE && !g->node_new) {
		return c;
	}
	*c++ = CMD(CMD_WORLDN, 0);
	for (int col = 0; col < 4; col++) {
		for (int row = 0; row < 3; row++) {
			*c++ = cmdf(CMD_WORLDD, (f32)g->node[row][col] * (1.0f / 4096.0f));
		}
	}
	g->st_world = WORLD_NODE;
	g->node_new = false;
	return c;
}

/* A mesh's draw: the run's state, then the view, the node, how the depth and the winding are taken, and the corners as
 * triangles: through their indices, or the three or four given (a quad a fan). */
/* The light pass on the vector unit (model/light.h bust_light_sqr_rgb in single floats, each step cut to the 4096ths
 * the coprocessor's integers hold): a shade's three terms from its normal and the node's light matrix, squared `sqr`
 * times, through the colour matrix with the back colour, times the base colour; then the depth cue takes its share, and
 * the second word goes one lower where l->less. Rows of the numbers at q: the light matrix's three, the colour matrix's
 * three, the back colour, (a term's most x 3, the base's scale), (the cue's share x 3, 0), (255 x 4), (1 or 0 x 3, 0). */
static void gu_mesh_shades(void *const self, bust_ff_lights const *const l, bust_ff_shade const *shade, int count, u32 *words)
{
	bust_gu *const g = self;
	if (count <= 0) {
		return;
	}
	f32 (*const q)[4] = (f32 (*)[4])(((uintptr_t)g->lights + 15) & ~(uintptr_t)15);
	f32 const unit = 1.0f / 4096.0f;
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			q[i][j] = (f32)l->llm[i][j] * unit;
			q[3 + i][j] = (f32)l->lcm[i][j] * unit;
		}
		q[i][3] = q[3 + i][3] = 0.0f;
		q[6][i] = (f32)l->bk[i] * (1.0f / 256.0f);
		q[7][i] = 32767.0f * unit;
		q[8][i] = (f32)l->fade * unit;
		q[9][i] = 255.0f;
		q[10][i] = l->less ? 1.0f : 0.0f;
	}
	/* a byte is read as itself times 0x01010101 / 2: this brings it back to the byte, a hair over so that a whole product
	 * stays whole when cut */
	q[7][3] = 8388608.0f / 8421504.5f * (1.0f + 1.0f / 65536.0f);
	q[6][3] = q[8][3] = q[10][3] = 0.0f;
	q[9][3] = 255.0f;
	int sqr = l->sqr, turns = 0;
	__asm__ volatile (
		".set push\n"
		".set noreorder\n"
		"lv.q C000, 0(%[q])\n"
		"lv.q C010, 16(%[q])\n"
		"lv.q C020, 32(%[q])\n"
		"lv.q C100, 48(%[q])\n"
		"lv.q C110, 64(%[q])\n"
		"lv.q C120, 80(%[q])\n"
		"lv.q C130, 96(%[q])\n"
		"lv.q C400, 112(%[q])\n"
		"lv.q C410, 128(%[q])\n"
		"lv.q C420, 144(%[q])\n"
		"lv.q C430, 160(%[q])\n"
		"lv.q C230, 144(%[q])\n"
		"vzero.q C310\n"
		"1:\n"
		"lv.s S330, 0(%[s])\n"
		"lv.s S331, 4(%[s])\n"
		"lv.s S332, 8(%[s])\n"
		"vs2i.p C030, C330\n"
		"vi2f.q C030, C030, 28\n"
		"vdot.t S200, C000, C030\n"
		"vdot.t S201, C010, C030\n"
		"vdot.t S202, C020, C030\n"
		"vmax.t C200, C200, C310\n"
		"vmin.t C200, C200, C400\n"
		"vf2iz.t C200, C200, 12\n"
		"vi2f.t C200, C200, 12\n"
		"blez %[sqr], 3f\n"
		"move %[t], %[sqr]\n"
		"2:\n"
		"vmul.t C200, C200, C200\n"
		"vmin.t C200, C200, C400\n"
		"vf2iz.t C200, C200, 12\n"
		"addiu %[t], %[t], -1\n"
		"bgtz %[t], 2b\n"
		"vi2f.t C200, C200, 12\n"
		"3:\n"
		"vdot.t S210, C100, C200\n"
		"vdot.t S211, C110, C200\n"
		"vdot.t S212, C120, C200\n"
		"vadd.t C210, C210, C130\n"
		"vmax.t C210, C210, C310\n"
		"vmin.t C210, C210, C400\n"
		"vf2iz.t C210, C210, 12\n"
		"vi2f.t C210, C210, 12\n"
		"vuc2ifs.s C220, S332\n"
		"vi2f.q C220, C220, 23\n"
		"vmul.t C230, C220, C210\n"
		"vscl.t C230, C230, S403\n"
		"vmin.t C230, C230, C420\n"
		"vf2iz.t C230, C230, 0\n"
		"vi2f.t C230, C230, 0\n"
		"vmul.t C220, C230, C410\n"
		"vf2iz.t C220, C220, 0\n"
		"vi2f.t C220, C220, 0\n"
		"vsub.t C230, C230, C220\n"
		"vf2iz.q C220, C230, 23\n"
		"vi2uc.q S333, C220\n"
		"sv.s S333, 0(%[w])\n"
		"vsub.t C230, C230, C430\n"
		"vmax.t C230, C230, C310\n"
		"vf2iz.q C220, C230, 23\n"
		"vi2uc.q S333, C220\n"
		"sv.s S333, 4(%[w])\n"
		"addiu %[n], %[n], -1\n"
		"addiu %[s], %[s], 12\n"
		"bgtz %[n], 1b\n"
		"addiu %[w], %[w], 8\n"
		".set pop\n"
		: [s] "+r" (shade), [w] "+r" (words), [n] "+r" (count), [t] "+r" (turns)
		: [q] "r" (q), [sqr] "r" (sqr)
		: "memory");
}

static void gu_mesh_draw(void *const self, bust_ff_state const *const s, void const *const first, u16 const *const index, int const count,
	u32 const flags)
{
	bust_gu *const g = self;
	bool const joints = (flags & BUST_FF_MESH_JOINTS) != 0;
	if (count < 3 || !g->depth_on || !run_start(g, s, 0, MESH_WORDS + (joints ? JOINT_WORDS : 0))) {
		return;
	}
	u32 *c = view_words(g, g->cmd);
	c = world_words(g, c, joints);   /* a joint's corner is placed by its matrices alone */
	if (joints) {
		c = joint_words(g, c);
	}
	if (s->texture && g->st_tscale != s->texture) {
		gu_tex const *const x = &g->tex[s->texture];
		*c++ = cmdf(CMD_USCALE, 32768.0f / (f32)x->pw);
		*c++ = cmdf(CMD_VSCALE, 32768.0f / (f32)x->ph);
		g->st_tscale = s->texture;
	}
	u32 const cull = (flags & BUST_FF_MESH_CULL) != 0, zmsk = !(flags & BUST_FF_MESH_WRITE), nearer = (flags & BUST_FF_MESH_NEARER) != 0;
	if (g->st_cull != cull) {
		*c++ = CMD(CMD_CULL_ON, cull);
		g->st_cull = cull;
	}
	if (g->st_zmsk != zmsk) {
		*c++ = CMD(CMD_ZMSK, zmsk);
		g->st_zmsk = zmsk;
	}
	if (g->st_nearer != nearer) {
		*c++ = cmdf(CMD_VPZ_CENTRE, 32767.5f - (nearer ? (f32)NEARER_STEPS : 0.0f));
		g->st_nearer = nearer;
	}
	u32 const vtype = (joints ? JOINT_VTYPE : MESH_VTYPE) | (index ? GU_INDEX_16BIT : 0);
	if (g->st_vtype != vtype) {
		*c++ = CMD(CMD_VTYPE, vtype);
		g->st_vtype = vtype;
	}
	*c++ = CMD(CMD_BASE, ((uintptr_t)first >> 8) & 0xf0000);
	*c++ = CMD(CMD_VADDR, (uintptr_t)first);
	if (index) {
		*c++ = CMD(CMD_BASE, ((uintptr_t)index >> 8) & 0xf0000);
		*c++ = CMD(CMD_IADDR, (uintptr_t)index);
		for (int left = count; left > 0; left -= PRIM_MOST) {
			*c++ = CMD(CMD_PRIM, GU_TRIANGLES << 16 | (left > PRIM_MOST ? PRIM_MOST : left));
		}
	} else {
		*c++ = CMD(CMD_PRIM, count == 4 ? GU_TRIANGLE_FAN << 16 | 4 : GU_TRIANGLES << 16 | 3);
	}
	g->cmd = c;
	g->meshed = true;
	g->mesh_draws++;
	run_done(g, s);
}

/* The screen's own calls (gfx/ff_screen.h bust_ff_screen_calls). */
static u32 screen_count(void *const self) { return (u32)sceDisplayGetVcount(); }
static void screen_wait(void *const self) { sceDisplayWaitVblankStart(); }
static int screen_line(void *const self) { return sceDisplayGetCurrentHcount(); }
static u32 screen_micros(void *const self) { return sceKernelGetSystemTimeLow(); }

static void screen_set(void *const self, u32 const buffer)
{
	bust_gu *const g = self;
	if (!g->display_on) {   /* before the buffer is set: turned on, the library sets its own idea of one */
		sceGuDisplay(GU_TRUE);
		g->display_on = true;
	}
	sceDisplaySetFrameBuf((void *)(uintptr_t)(g->vram_addr + buffer), BUF_W, g->deep ? PSP_DISPLAY_PIXEL_FORMAT_8888 : PSP_DISPLAY_PIXEL_FORMAT_5551,
		PSP_DISPLAY_SETBUF_NEXTFRAME);
}

/* The buffers as 8888 or 5551, black: at the start, and when the colour depth changes. An 8888 buffer is 544 KiB and the
 * chip has 2 MiB: two frames and a picture; of 5551, three frames and two pictures. */
static void buffers_set(bust_gu *const g, bool const deep)
{
	settle(g);
	bust_ff_screen_drain(&g->screen);
	g->deep = deep;
	u32 const each = deep ? FRAME_BYTES : FRAME_BYTES / 2;
	g->frames = deep ? 2 : FRAME_SLOTS;
	g->pictures = deep ? 1 : PICTURE_SLOTS;
	for (int i = 0; i < FRAME_SLOTS; i++) {
		g->frame_at[i] = (u32)i * each;
	}
	for (int i = 0; i < PICTURE_SLOTS; i++) {
		g->picture_slot[i] = (u32)(g->frames + (i < g->pictures ? i : 0)) * each;
	}
	memset(g->vram, 0, BUFFERS_BYTES);
	g->draw = g->frame_at[0];
	g->last = g->frame_at[1];
	bust_ff_screen_reset(&g->screen, g->last);
	g->in_frame = g->picture = g->wide = g->last_wide = false;
	sceGuStart(GU_DIRECT, g->list);
	sceGuDrawBuffer(deep ? GU_PSM_8888 : GU_PSM_5551, (void *)(uintptr_t)g->draw, BUF_W);
	sceGuDispBuffer(SCREEN_W, SCREEN_H, (void *)(uintptr_t)g->last, BUF_W);
	sceGuFinish();
	sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
}

/* Where a frame goes on the screen: the rectangle it was given, or centred, a pixel a pixel. */
static void place_of(bust_gu const *const g, bust_ff_frame const *const f, int out[4])
{
	bool const given = !g->unscaled && f->pw > 0 && f->ph > 0;
	out[0] = given ? f->px : (SCREEN_W - f->w) / 2;
	out[1] = given ? f->py : (SCREEN_H - f->h) / 2;
	out[2] = given ? f->pw : f->w;
	out[3] = given ? f->ph : f->h;
}

/* The frame's colour and its place. */
static void frame_set(bust_gu *const g, bust_ff_frame const *const f)
{
	if (f->console == g->deep) {
		buffers_set(g, !f->console);
	}
	g->dither = f->dither && !g->deep;
	g->fw = f->w;
	g->fh = f->h;
	place_of(g, f, g->at);
	g->wide = f->flat && !g->deep && f->w > g->at[2] && f->w <= WIDE_W && f->h == WIDE_H;
	g->last_wide = g->last_wide && !g->wide;
	g->ox = g->wide ? 0 : g->at[0];
	g->oy = g->wide ? 0 : g->at[1];
	g->pw = g->wide ? f->w : g->at[2];
	g->ph = g->wide ? f->h : g->at[3];
	g->sx = (f32)g->pw / (f32)f->w;
	g->sy = (f32)g->ph / (f32)f->h;
	if (!g->in_frame) {   /* a frame begun again without a show stays where it was */
		g->draw = bust_ff_screen_draw(&g->screen, g->frame_at, g->frames, g->last);
	}
	g->in_frame = true;
}

/* The wide buffer all of a colour (0xAABBGGRR), no pixel marked: the library's clear covers the screen's size alone. */
static void wide_clear(u32 const colour)
{
	enum { STRIP = 64, STRIPS = WIDE_W / STRIP };
	gu_vtx *const v = sceGuGetMemory(2 * STRIPS * (int)sizeof *v);
	for (int i = 0; i < STRIPS; i++) {
		v[2 * i] = (gu_vtx){ .colour = colour, .x = (f32)(i * STRIP) };
		v[2 * i + 1] = (gu_vtx){ .colour = colour, .x = (f32)((i + 1) * STRIP), .y = (f32)WIDE_H };
	}
	sceGuSendCommandi(CMD_CLEAR, (GU_COLOR_BUFFER_BIT | GU_STENCIL_BUFFER_BIT) << 8 | 1);
	sceGuDrawArray(GU_SPRITES, VTYPE, 2 * STRIPS, NULL, v);
	sceGuSendCommandi(CMD_CLEAR, 0);
}

/* The frame drawn in the wide buffer put where it goes on the screen, every pixel of it a mix of the two columns (and
 * lines) it lies between: taken one each, a third of a menu's columns would be skipped, and with them the stems of its
 * letters. At the list's end: the switches it turns are set again by the next one's begin and runs. */
static void reduce(bust_gu *const g)
{
	if (g->open && sceGuCheckList() + REDUCE_BYTES > LIST_BYTES) {
		settle(g);
		g->counts.full++;
	}
	list_open(g);
	seg_close(g);
	sceGuDrawBufferList(GU_PSM_5551, (void *)(uintptr_t)g->draw, BUF_W);
	sceGuPixelMask(0);
	sceGuScissor(0, 0, SCREEN_W, SCREEN_H);
	sceGuClearColor(0);
	sceGuClearStencil(0);
	sceGuClear(GU_COLOR_BUFFER_BIT | GU_STENCIL_BUFFER_BIT);
	sceGuDisable(GU_DEPTH_TEST);
	sceGuDisable(GU_ALPHA_TEST);
	sceGuDisable(GU_STENCIL_TEST);
	sceGuDisable(GU_BLEND);
	sceGuDisable(GU_DITHER);
	sceGuEnable(GU_TEXTURE_2D);
	sceGuTexMode(GU_PSM_5551, 0, 0, GU_FALSE);
	sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGB);
	sceGuTexFilter(GU_LINEAR, GU_LINEAR);
	sceGuTexWrap(GU_CLAMP, GU_CLAMP);
	f32 const across = (f32)g->fw / (f32)g->at[2];
	int const strips = (g->at[2] + WIDE_STRIP - 1) / WIDE_STRIP;
	int half = -1;
	for (int i = 0; i < strips; i++) {
		int const x0 = i * WIDE_STRIP, x1 = x0 + WIDE_STRIP < g->at[2] ? x0 + WIDE_STRIP : g->at[2];
		f32 const u0 = (f32)x0 * across, u1 = (f32)x1 * across;
		int const from = u1 < (f32)(BUF_W - 1) ? 0 : WIDE_HALF;
		if (from != half) {
			sceGuTexImage(0, BUF_W, WIDE_H, WIDE_W, (void *)(uintptr_t)(g->vram_addr + WIDE_AT + (u32)from * 2));
			sceGuTexFlush();
			half = from;
		}
		gu_vtx *const v = sceGuGetMemory(2 * (int)sizeof *v);
		v[0] = (gu_vtx){ .u = u0 - (f32)from, .colour = 0xff7f7f7fu, .x = (f32)(g->at[0] + x0), .y = (f32)g->at[1] };
		v[1] = (gu_vtx){ .u = u1 - (f32)from, .v = (f32)g->fh, .colour = 0xff7f7f7fu, .x = (f32)(g->at[0] + x1), .y = (f32)(g->at[1] + g->at[3]) };
		sceGuDrawArray(GU_SPRITES, VTYPE, 2, NULL, v);
	}
	sceGuTexFilter(GU_NEAREST, GU_NEAREST);
	sceGuTexWrap(GU_REPEAT, GU_REPEAT);
}

static void gu_begin(void *const self, bust_ff_frame const *const f)
{
	bust_gu *const g = self;
	if (g->kept_count) {
		settle(g);   /* a frame that was not shown: its list may still name the corners kept for it */
	}
	g->kept_count = 0;
	frame_set(g, f);
	if (g->open) {
		seg_close(g);
		target(g);
	}
	list_open(g);
	/* the whole screen black with no pixel marked, then the picture's rectangle the frame's colour */
	sceGuPixelMask(0);
	g->st_mask = g->st_flags = NONE;
	if (g->wide) {   /* no depth: its rows are not this buffer's, and a 2D screen has no mesh */
		sceGuScissor(0, 0, f->w, f->h);
		sceGuDisable(GU_DEPTH_TEST);
		sceGuDepthMask(GU_TRUE);
		sceGuDisable(GU_CULL_FACE);
		g->st_zmsk = 1;
		g->st_cull = 0;
		g->meshed = false;
		wide_clear((f->clear & 0xff) << 16 | (f->clear & 0xff00) | ((f->clear >> 16) & 0xff));
		g->st_vtype = NONE;
		return;
	}
	sceGuScissor(0, 0, SCREEN_W, SCREEN_H);
	sceGuClearColor(0);
	sceGuClearStencil(0);
	if (g->depth_on) {   /* every pixel at the farthest depth; from then on a draw is tested and writes none, unless a mesh's */
		sceGuDepthBuffer((void *)(uintptr_t)(g->deep ? DEPTH_AT : DEPTH16_AT), BUF_W);
		sceGuClearDepth(65535);
		sceGuClear(GU_COLOR_BUFFER_BIT | GU_STENCIL_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
		sceGuDepthFunc(GU_LEQUAL);
		sceGuEnable(GU_DEPTH_TEST);
		sceGuDepthMask(GU_TRUE);
		sceGuDisable(GU_CULL_FACE);
		g->st_zmsk = 1;
		g->st_cull = 0;
		g->meshed = false;
	} else {
		sceGuClear(GU_COLOR_BUFFER_BIT | GU_STENCIL_BUFFER_BIT);
	}
	g->st_vtype = NONE;   /* a clear is drawn with the library's own kind of vertex */
	int x0 = g->ox < 0 ? 0 : g->ox, y0 = g->oy < 0 ? 0 : g->oy;
	int x1 = g->ox + g->pw > SCREEN_W ? SCREEN_W : g->ox + g->pw, y1 = g->oy + g->ph > SCREEN_H ? SCREEN_H : g->oy + g->ph;
	if (x1 <= x0 || y1 <= y0) {
		x0 = y0 = 0; x1 = SCREEN_W; y1 = SCREEN_H;
	}
	sceGuScissor(x0, y0, x1 - x0, y1 - y0);
	if (f->clear & 0xffffff) {
		sceGuClearColor((f->clear & 0xff) << 16 | (f->clear & 0xff00) | ((f->clear >> 16) & 0xff));
		sceGuClear(GU_COLOR_BUFFER_BIT);
	}
}

/* A picture made elsewhere, for the next show: written into a buffer of its own in the chip's memory, in the buffers'
 * format, where a frame of its size would be drawn: the picture's pixel under the middle of each of the screen's, black
 * around it. The frame's own buffers are not touched. With two such buffers a picture is not written into the one on the
 * screen. */
static void gu_picture(void *const self, bust_ff_frame const *const f, u32 const *const pixels)
{
	bust_gu *const g = self;
	int at[4];
	place_of(g, f, at);
	(void)bust_ff_screen_advance(&g->screen);
	g->picture_at = g->picture_slot[0];
	if (bust_ff_screen_holds(&g->screen, g->picture_at)) {
		g->picture_at = g->picture_slot[1];
	}
	u8 *const base = g->vram + g->picture_at;
	for (int y = 0; y < SCREEN_H; y++) {
		u32 *const row = (u32 *)(void *)base + (size_t)y * BUF_W;
		u16 *const row16 = (u16 *)(void *)base + (size_t)y * BUF_W;
		int const qy = y - at[1];
		bool const in_y = qy >= 0 && qy < at[3];
		u32 const *const src = pixels + (in_y ? (size_t)((2 * qy + 1) * f->h / (2 * at[3])) * (size_t)f->w : 0);
		for (int x = 0; x < SCREEN_W; x++) {
			int const qx = x - at[0];
			u32 const c = in_y && qx >= 0 && qx < at[2] ? src[(2 * qx + 1) * f->w / (2 * at[2])] : 0;
			if (g->deep) {
				row[x] = (c & 0xff) << 16 | (c & 0xff00) | ((c >> 16) & 0xff);
			} else {
				row16[x] = (u16)(((c >> 19) & 0x1f) | ((c >> 11) & 0x1f) << 5 | ((c >> 3) & 0x1f) << 10);
			}
		}
	}
	g->picture = true;
}

/* The frame (w x h of the last begin) from the chip's memory, a frame's pixel from the middle of where it was put: the
 * frame being drawn, or the last finished one when none was begun since. */
static void gu_read(void *const self, u32 *const out)
{
	bust_gu *const g = self;
	settle(g);
	bool const wide = g->in_frame ? g->wide : g->last_wide;
	int const stride = wide ? WIDE_W : BUF_W, rows = wide ? WIDE_H : SCREEN_H, columns = wide ? WIDE_W : SCREEN_W;
	u8 const *const base = g->vram + (wide ? WIDE_AT : g->in_frame ? g->draw : g->last);
	f32 const sx = wide ? 1.0f : g->in_frame ? g->sx : g->last_sx, sy = wide ? 1.0f : g->in_frame ? g->sy : g->last_sy;
	int const ox = wide ? 0 : g->in_frame ? g->ox : g->last_ox, oy = wide ? 0 : g->in_frame ? g->oy : g->last_oy;
	for (int y = 0; y < g->fh; y++) {
		int py = oy + (int)(((f32)y + 0.5f) * sy);
		py = py < 0 ? 0 : py >= rows ? rows - 1 : py;
		u32 const *const row = (u32 const *)(void const *)base + (size_t)py * (size_t)stride;
		u16 const *const row16 = (u16 const *)(void const *)base + (size_t)py * (size_t)stride;
		for (int x = 0; x < g->fw; x++) {
			int qx = ox + (int)(((f32)x + 0.5f) * sx);
			qx = qx < 0 ? 0 : qx >= columns ? columns - 1 : qx;
			u32 c = 0;
			if (g->deep) {
				c = row[qx];
				c = (c & 0xff) << 16 | (c & 0xff00) | ((c >> 16) & 0xff);
			} else {
				c = row16[qx];
				c = (u32)bust_expand5(c) << 16 | (u32)bust_expand5(c >> 5) << 8 | bust_expand5(c >> 10);
			}
			out[(size_t)y * (size_t)g->fw + (size_t)x] = 0xff000000u | c;
		}
	}
}

static u32 gu_blank(void *const self, bool const wait)
{
	bust_gu *const g = self;
	if (wait) {
		BUST_SECT("blank", bust_ff_screen_next_blank(&g->screen));
	}
	return bust_ff_screen_advance(&g->screen);
}

static int gu_shows(void *const self, u32 *const blank, int const max)
{
	bust_gu *const g = self;
	return bust_ff_screen_shows(&g->screen, blank, max);
}

/* What a show puts up: the picture given since the last one, or the frame begun, its list run to its end. */
static bool finished(bust_gu *const g, u32 *const at)
{
	if (g->picture) {
		g->picture = false;
		*at = g->picture_at;
		return true;
	}
	if (!g->in_frame) {
		return false;
	}
	if (g->wide) {
		reduce(g);
	}
	BUST_SECT("chip sync", settle(g));
	g->last = g->draw;
	g->last_wide = g->wide;
	g->last_sx = (f32)g->at[2] / (f32)g->fw; g->last_sy = (f32)g->at[3] / (f32)g->fh; g->last_ox = g->at[0]; g->last_oy = g->at[1];
	g->in_frame = false;
	*at = g->last;
	return true;
}

static bool gu_queue(void *const self, int const blanks)
{
	bust_gu *const g = self;
	u32 at;
	if (blanks < 1) {
		return false;
	}
	if (finished(g, &at)) {
		bust_ff_screen_enqueue(&g->screen, at, blanks);
	}
	return true;
}

static void gu_show(void *const self, int const blanks)
{
	bust_gu *const g = self;
	u32 at;
	if (!finished(g, &at)) {
		return;
	}
	if (blanks < 1) {
		bust_ff_screen_put(&g->screen, at);
		return;
	}
	bust_ff_screen_enqueue(&g->screen, at, blanks);
	bust_ff_screen_drain(&g->screen);
}

static void gu_free(bust_gu *const g)
{
	for (u32 i = 0; i < g->tex_count; i++) {
		tex_drop(&g->tex[i]);
	}
	bust_free(g->tex);
	free(g->kept_mem);
	free(g->list);
	bust_free(g);
}

static void gu_close(void *const self)
{
	bust_gu *const g = self;
	settle(g);
	sceGuDisplay(GU_FALSE);
	sceGuTerm();
	gu_counts const c = g->counts;
	bust_log("gu: textures %u in place, %u copied; lists ended inside a frame: %u full, %u for a write; %u masked runs; %u mesh draws", (unsigned)c.in_place,
		(unsigned)c.copied, (unsigned)c.full, (unsigned)c.rewrites, (unsigned)c.masked, (unsigned)g->mesh_draws);
	gu_free(g);
}

/* The chip started, the buffers black, and its driver (whose `close` ends it); false when it does not start. */
static bool gu_open(bust_ff_driver *const out)
{
	bust_gu *const g = bust_calloc(1, sizeof *g);
	if (!g) {
		return false;
	}
	g->mat_made = 1;   /* no ready state is of count 0 */
	g->list = chip_alloc(LIST_BYTES);
	g->kept_mem = chip_alloc(KEPT_VERTICES * sizeof(gu_kvtx));
	if (!g->list || !g->kept_mem) {
		gu_free(g);
		return false;
	}
	g->kept = (gu_kvtx *)(void *)(uintptr_t)((uintptr_t)g->kept_mem | 0x40000000u);
	char const *const nudge = getenv("BUST_GU_NUDGE");
	if (nudge) {
		char *end = NULL;
		g->nudge[0] = (s32)strtol(nudge, &end, 10);
		g->nudge[1] = *end == ',' ? (s32)strtol(end + 1, NULL, 10) : 0;
	}
	char const *const fit = getenv("BUST_GU_FIT");
	g->unscaled = fit && !strcmp(fit, "0");
	g->vram_addr = (u32)(uintptr_t)sceGeEdramGetAddr();
	g->vram = (u8 *)(uintptr_t)(g->vram_addr | 0x40000000u);
	bust_ff_screen_init(&g->screen, &(bust_ff_screen_calls){ .self = g, .count = screen_count, .wait = screen_wait, .set = screen_set, .line = screen_line,
		.micros = screen_micros, .lines = SCREEN_LINES, .near_lines = NEAR_LINES, .near_us = NEAR_US }, 0);
	g->sx = g->sy = g->last_sx = g->last_sy = 1.0f;
	sceGuInit();
	buffers_set(g, true);
	sceGuStart(GU_DIRECT, g->list);
	sceGuOffset(2048 - SCREEN_W / 2, 2048 - SCREEN_H / 2);
	sceGuViewport(2048, 2048, SCREEN_W, SCREEN_H);
	sceGuScissor(0, 0, SCREEN_W, SCREEN_H);
	sceGuEnable(GU_SCISSOR_TEST);
	sceGuDisable(GU_DEPTH_TEST);
	sceGuDepthMask(GU_TRUE);
	sceGuDisable(GU_CULL_FACE);
	sceGuDisable(GU_CLIP_PLANES);
	sceGuDisable(GU_LIGHTING);
	sceGuDisable(GU_FOG);
	sceGuDisable(GU_DITHER);
	/* the console's matrix (gfx.c dither_matrix), a row a row, added to a channel before it is cut to five bits */
	static ScePspIMatrix4 const dither = { { -4, 0, -3, 1 }, { 2, -2, 3, -1 }, { -3, 1, -4, 0 }, { 3, -1, 2, -2 } };
	sceGuSetDither(&dither);
	sceGuShadeModel(GU_SMOOTH);
	sceGuTexFilter(GU_NEAREST, GU_NEAREST);
	sceGuTexWrap(GU_REPEAT, GU_REPEAT);
	sceGuEnable(GU_FRAGMENT_2X);   /* a texel times its corner's colour over 128, as the console's */
	sceGuFinish();
	sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
	state_forget(g);
	*out = (bust_ff_driver){ .self = g, .caps = { .texel_kinds = false, .nibble_planes = true, .texture_max = TEX_MAX, .screen_w = SCREEN_W, .screen_h = SCREEN_H, .screen_hz = 60,
			.mesh_reach_x = MESH_REACH_X, .mesh_reach_y = MESH_REACH_Y },
		.texture = gu_texture, .texels = gu_texels, .palette = gu_palette, .texture_read = gu_texture_read, .begin = gu_begin, .run = gu_run, .run_whole = gu_run_whole, .keep = gu_keep,
		.keep_direct = gu_keep_direct, .keep_trim = gu_keep_trim, .material = gu_material, .run_material = gu_run_material, .run_kept = gu_run_kept, .picture = gu_picture,
		.chip_mem = gu_chip_mem, .chip_mem_free = gu_chip_mem_free, .mesh_view = gu_mesh_view, .mesh_node = gu_mesh_node, .mesh_joints = gu_mesh_joints, .mesh_draw = gu_mesh_draw, .mesh_shades = gu_mesh_shades,
		.read = gu_read, .show = gu_show, .queue = gu_queue, .blank = gu_blank, .shows = gu_shows, .close = gu_close };
	return true;
}

bust_ff_machine const *bust_ff_machine_chip(void)
{
	static bust_ff_machine const chip = { "the PSP's graphics chip", gu_open, true };
	return &chip;
}
