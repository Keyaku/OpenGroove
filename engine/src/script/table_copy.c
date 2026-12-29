/* A Lua table copied deep over the copy made of it before (table_copy.h).
 *
 * The copy walks the interpreter's own structures (lobject.h Table and Node, ltable.c), not its public calls: a copy of
 * a few hundred tables is made several times a game frame (an attack's look ahead), and through lua_next and lua_rawset
 * a field costs about a thousand instructions on a PSP against thirty here. What it relies on:
 *
 * - A table is an array part (luaH_realasize values) and a node part (a power of two of nodes, or the one shared dummy
 *   node), each node a value, a key and the offset of the next node of its chain. An absent field is an empty value.
 * - Two tables with the same sizes and the same key in the same node hold the same keys ("in step"): one is made equal
 *   to the other by writing values alone. A copy is given its source's layout node for node (the chains are offsets, a
 *   key's place depends on the key alone), so it is in step until the source gains a key.
 * - A collectable key whose value is empty is written as a dead key, as the collector does: nothing then holds the
 *   key's object, and a dead key is never compared by content.
 * - A store of a collectable value into a table goes with luaC_barrierback, as in lua_rawset.
 * - The collector runs inside these functions only when an allocation fails (an emergency collection): a new table is
 *   held in a stack slot until the pass's map holds it. */
#define LUA_CORE   /* the interpreter's own headers are read as its sources read them */

#include "table_copy.h"

#if LUA_VERSION_RELEASE_NUM != 50409
#error "table_copy.c walks Lua 5.4.9's tables: check it against this version's lobject.h, ltable.c and lgc.h"
#endif

#include "lgc.h"
#include "lobject.h"
#include "lstate.h"
#include "ltable.h"

enum { MAX_DEPTH = 100 };   /* tables inside tables: each level is a call of image() */

typedef struct {
	lua_State *L;
	Table *prev, *next;
	int tables, depth;
	bool failed;
} pass;

/* A table's parts as a walk found them: a walk that calls image() checks them after it (a table that is both a source
 * and a copy in one pass could be resized under the walk). */
typedef struct {
	TValue *array;
	Node *node;
	unsigned asize, nsize;   /* the sizes of the two parts */
	unsigned alimit;         /* and what they come from */
	lu_byte lsizenode, ras;
} shape;

static shape shape_of(Table const *const t)
{
	return (shape){ t->array, t->node, luaH_realasize(t), (unsigned)allocsizenode(t), t->alimit, t->lsizenode, t->flags & BITRAS };
}

static bool same_shape(shape const *const a, Table const *const t)
{
	return a->array == t->array && a->node == t->node && a->alimit == t->alimit && a->lsizenode == t->lsizenode && a->ras == (t->flags & BITRAS);
}

static Table *image(pass *c, Table *s);

/* Whether the two nodes hold one live key that a copy shares with its source (not a table: a copy's key is its image). */
static bool same_key(Node const *const a, Node const *const b)
{
	if (keytt(a) != keytt(b)) {
		return false;
	}
	switch (keytt(a)) {
	case LUA_VNUMINT:
		return keyval(a).i == keyval(b).i;
	case LUA_VNUMFLT:
		return keyval(a).n == keyval(b).n;
	case LUA_VFALSE:
	case LUA_VTRUE:
		return true;
	case LUA_VLIGHTUSERDATA:
		return keyval(a).p == keyval(b).p;
	case LUA_VLCF:
		return keyval(a).f == keyval(b).f;
	case ctb(LUA_VTABLE):
		return false;
	default:
		return keyiscollectable(a) && keyval(a).gc == keyval(b).gc;
	}
}

/* Whether a source's node holds a table as the key of a field. */
static bool table_key(Node const *const n)
{
	return keytt(n) == ctb(LUA_VTABLE) && !isempty(gval(n));
}

static bool has_table_key(Table const *const s)
{
	for (unsigned i = 0, n = (unsigned)allocsizenode(s); i < n; i++) {
		if (table_key(gnode(s, i))) {
			return true;
		}
	}
	return false;
}

/* A table of `s` into its place in `d`, by its image. False when the pass failed. */
static bool put_table(pass *const c, Table *const s, Table *const d, shape const *const ss, shape const *const sd,
	TValue const *const sv, TValue *const dv)
{
	Table *const img = image(c, hvalue(sv));
	if (!img || !same_shape(ss, s) || !same_shape(sd, d)) {
		c->failed = true;
		return false;
	}
	sethvalue(c->L, dv, img);
	luaC_barrierback(c->L, obj2gco(d), dv);
	return true;
}

/* `d` made equal to `s` by writing values alone, which takes `d` in step with `s`: its sizes, and each of `s`'s fields'
 * keys in the same node. False at the first key that is not (some of `s`'s values are in `d` by then). */
static bool sync(pass *const c, Table *const s, Table *const d)
{
	lua_State *const L = c->L;
	shape const ss = shape_of(s), sd = shape_of(d);
	if (ss.asize != sd.asize || ss.nsize != sd.nsize) {
		return false;
	}
	for (unsigned i = 0; i < ss.asize + ss.nsize; i++) {
		TValue const *sv;
		TValue *dv;
		if (i < ss.asize) {
			sv = &ss.array[i];
			dv = &sd.array[i];
		} else {
			Node const *const ns = &ss.node[i - ss.asize];
			Node *const nd = &sd.node[i - ss.asize];
			sv = gval(ns);
			dv = gval(nd);
			if (!isempty(sv) && !same_key(ns, nd)) {
				return false;
			}
		}
		if (isempty(sv)) {
			setempty(dv);
		} else if (!ttistable(sv)) {
			setobj2t(L, dv, sv);
			luaC_barrierback(L, obj2gco(d), sv);
		} else if (!put_table(c, s, d, &ss, &sd, sv, dv)) {
			return true;   /* the pass failed: nothing more to do here */
		}
	}
	invalidateTMcache(d);
	return true;
}

/* Every field of `t` gone, its parts kept. */
static void clear(Table *const t)
{
	for (unsigned i = 0, n = luaH_realasize(t); i < n; i++) {
		setempty(&t->array[i]);
	}
	for (unsigned i = 0, n = (unsigned)allocsizenode(t); i < n; i++) {
		setempty(gval(gnode(t, i)));
	}
}

/* `d` emptied and given `s`'s layout: its sizes (parts of the same sizes are kept: nothing is allocated), and in each
 * node `s`'s key and chain (no value yet). */
static void lay_out(lua_State *const L, Table const *const s, Table *const d)
{
	clear(d);
	unsigned const nsize = (unsigned)allocsizenode(s);
	if (luaH_realasize(d) != luaH_realasize(s) || (unsigned)allocsizenode(d) != nsize) {
		luaH_resize(L, d, luaH_realasize(s), nsize);
	}
	for (unsigned i = 0; i < nsize; i++) {
		Node const *const ns = gnode(s, i);
		Node *const nd = gnode(d, i);
		gnext(nd) = gnext(ns);
		nd->u.key_val = ns->u.key_val;
		nd->u.key_tt = ns->u.key_tt;
		if (!keyiscollectable(ns)) {
			continue;
		}
		if (isempty(gval(ns))) {
			setdeadkey(nd);
		} else if (isblack(obj2gco(d)) && iswhite(keyval(ns).gc)) {
			luaC_barrierback_(L, obj2gco(d));   /* gray from here on */
		}
	}
	if (nsize) {
		d->lastfree = d->node + (s->lastfree - s->node);
	}
}

/* Whether `d` has room for all of `s` and more: a copy its user stepped past its source (it spawned what the source
 * will) is not cut back to the source's sizes, which the next step would only grow again. */
static bool roomier(Table const *const s, Table const *const d)
{
	unsigned const as = luaH_realasize(s), ad = luaH_realasize(d);
	unsigned const ns = (unsigned)allocsizenode(s), nd = (unsigned)allocsizenode(d);
	return ad >= as && nd >= ns && (ad > as || nd > ns);
}

/* `d` made equal to `s` one key at a time, its parts kept: emptied, then every field set (a key `d` had keeps its
 * node). For a source with tables as keys (the copy's keys are their images, at places of their own) and for a roomier
 * copy. */
static void by_key(pass *const c, Table *const s, Table *const d)
{
	lua_State *const L = c->L;
	shape const ss = shape_of(s);
	clear(d);
	for (unsigned i = 0; i < ss.asize + ss.nsize; i++) {
		TValue k, v;
		if (i < ss.asize) {
			setivalue(&k, (lua_Integer)i + 1);
			v = s->array[i];
		} else {
			Node const *const n = gnode(s, i - ss.asize);
			v = *gval(n);
			if (!isempty(&v)) {
				getnodekey(L, &k, n);
			}
		}
		if (isempty(&v)) {
			continue;
		}
		for (int part = 0; part < 2; part++) {
			TValue *const o = part ? &v : &k;
			if (!ttistable(o)) {
				continue;
			}
			Table *const img = image(c, hvalue(o));
			if (!img || !same_shape(&ss, s)) {
				c->failed = true;
				return;
			}
			sethvalue(L, o, img);
		}
		luaH_set(L, d, &k, &v);
		luaC_barrierback(L, obj2gco(d), &v);
	}
	invalidateTMcache(d);
}

/* The image of `s` in this pass, made equal to it: the one the pass gave it already, else the copy before's, else a
 * new table. NULL when the pass failed. */
static Table *image(pass *const c, Table *const s)
{
	lua_State *const L = c->L;
	TValue ks;
	sethvalue(L, &ks, s);
	TValue const *const slot = luaH_get(c->next, &ks);
	if (ttistable(slot)) {
		return hvalue(slot);
	}
	if (c->failed || c->depth >= MAX_DEPTH) {
		c->failed = true;
		return NULL;
	}
	Table *d;
	TValue const *const before = luaH_get(c->prev, &ks);
	if (ttistable(before)) {
		d = hvalue(before);
	} else {
		d = luaH_new(L);
		sethvalue2s(L, L->top.p - 1, d);   /* held until the map has it */
	}
	TValue vd;
	sethvalue(L, &vd, d);
	luaH_finishset(L, c->next, &ks, slot, &vd);   /* the map is as the search left it: nothing above writes it */
	luaC_barrierback(L, obj2gco(c->next), &vd);
	c->tables++;
	if (d->metatable != s->metatable) {
		d->metatable = s->metatable;
		if (s->metatable) {
			luaC_objbarrier(L, obj2gco(d), s->metatable);
			luaC_checkfinalizer(L, obj2gco(d), s->metatable);
		}
	}
	c->depth++;
	if (!sync(c, s, d) && !c->failed) {
		if (has_table_key(s) || roomier(s, d)) {
			by_key(c, s, d);
		} else {
			lay_out(L, s, d);
			if (!sync(c, s, d)) {
				c->failed = true;
			}
		}
	}
	c->depth--;
	return c->failed ? NULL : d;
}

static Table *table_at(lua_State *const L, int const idx)
{
	return lua_istable(L, idx) ? gco2t((GCObject *)lua_topointer(L, idx)) : NULL;
}

bool bust_table_copy(lua_State *const L, int const src, int const prev, int const next, int *const tables)
{
	pass c = { L, table_at(L, prev), table_at(L, next), 0, 0, false };
	Table *const s = table_at(L, src);
	if (tables) {
		*tables = 0;
	}
	if (!s || !c.prev || !c.next || !lua_checkstack(L, 1)) {
		lua_pushnil(L);
		return false;
	}
	lua_pushnil(L);   /* the slot a new table is held in, then the copy's */
	Table *const d = image(&c, s);
	if (tables) {
		*tables = c.tables;
	}
	if (!d) {
		setnilvalue(s2v(L->top.p - 1));
		return false;
	}
	sethvalue2s(L, L->top.p - 1, d);
	return true;
}

void bust_table_wipe(lua_State *const L, int const map)
{
	Table *const t = table_at(L, map);
	if (!t) {
		return;
	}
	for (unsigned i = 0, n = luaH_realasize(t); i < n; i++) {
		setempty(&t->array[i]);
	}
	unsigned const n = (unsigned)allocsizenode(t);
	for (unsigned i = 0; i < n; i++) {   /* every node free again, as a new node part is (ltable.c setnodevector) */
		Node *const nd = gnode(t, i);
		gnext(nd) = 0;
		setnilkey(nd);
		setempty(gval(nd));
	}
	if (n) {
		t->lastfree = gnode(t, n);
	}
}
