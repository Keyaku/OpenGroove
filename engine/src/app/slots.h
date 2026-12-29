/* slots.h — the save slots.
 *
 * The original kept one save, on a Memory Card. A PC player expects more
 * than one, so the port has **slots**: each slot holds its own progression
 * (the unlocked dancers, the stages cleared, the high scores) and its own
 * input bindings.
 *
 * The **PC settings are shared**, not per-slot: the resolution, the
 * scaling, the volumes and the rest belong to the machine, not to a
 * playthrough. They live in one settings file beside the slots, and every
 * slot is written with the same settings block.
 *
 * The slot files are the original's own shape: a small block with the
 * `BUST_A_GROOVE` signature and an XOR checksum, so a slot is the same
 * kind of record the original wrote to its card.
 */
#ifndef BUST_APP_SLOTS_H
#define BUST_APP_SLOTS_H

#include "../game/rebind.h"
#include "progress.h"
#include "save.h"

/* How many slots the game offers. */
enum { BUST_SLOT_COUNT = 6 };

/* A slot's name: at most this many characters (one line of the list in the menus' font at 4:3), from
 * bust_slot_name_char. An empty name is the default, "SLOT <n>". */
#define BUST_SLOT_NAME_MAX BUST_SAVE_NAME_LEN

/* The directory the slots live in. The size is fixed so the path buffers
 * can be sized against it. */
enum { BUST_SLOT_DIR_MAX = 512 };

/* One slot's progression and bindings. */
typedef struct {
	/* The slot's own state. */
	bust_progress progress;
	/* The slot's own input bindings. */
	bust_input_map input;
	/* The slot's own face-button rebind. */
	bust_rebind rebind;
	/* Whether the slot has been written. */
	bool used;
	/* The player's name for it ("" = the default). */
	char name[BUST_SLOT_NAME_MAX + 1];
} bust_slot;

/* The slots, and the shared settings. */
typedef struct {
	bust_slot slots[BUST_SLOT_COUNT];
	bust_settings *settings;   /* the shared PC settings */
	int current;              /* the slot in use, -1 if none */
	/* Where the slot files live, so a slot can be deleted. */
	char dir[BUST_SLOT_DIR_MAX];
	/* A one-run projection (the command line's --projection): while the settings still hold run_projection and run_preset,
	 * the settings file keeps file_projection and file_preset. -1 = none. */
	int run_projection, file_projection, file_preset, run_preset;
	/* The content played (script/play_key.h): 0 the original's slots, in `dir`; else its own, in dir/content/<key>. */
	u64 content;
	/* The hash of what the files hold for the slot in use (bust_slots_changed), valid once loaded or autosaved. */
	u64 saved_hash;
	bool saved_valid;
	/* The hash of what each slot's files hold (its block, bindings and roster), valid once loaded or written. */
	u64 file_hash[BUST_SLOT_COUNT];
	bool file_valid[BUST_SLOT_COUNT];
	/* Slots whose autosave copy holds progress the slot lacks while the slot holds some the copy lacks (bust_slots_conflict). */
	bool conflict[BUST_SLOT_COUNT];
	/* The autosave being written (slots.c), NULL when none. */
	struct bust_slots_job *job;
} bust_slots;

/* Sets the projection for this run only: the settings file keeps the one it had unless the player changes it. */
void bust_slots_run_projection(bust_slots *s, int kind);

/* Creates the slots with the defaults. */
bust_slots *bust_slots_create(void);
void bust_slots_destroy(bust_slots *s);

/* Loads the slots. A missing slot is simply unused; a damaged one is
 * reported and left unused. The shared settings are loaded from the
 * settings file. */
bool bust_slots_load(bust_slots *s, char const *dir);

/* Changes the content played (script/play_key.h bust_play_key): its own six slots are read in place of the others (the
 * caller autosaves first); the settings stay. False when it is the content already. */
bool bust_slots_set_content(bust_slots *s, u64 key);
/* Writes the slots and the shared settings into dir. Into the directory they were loaded from, only what changed: the
 * settings, the slot in use and the choice of slot as bust_slots_autosave, then any other slot whose files differ from
 * it; nothing when nothing changed. Into another directory, everything. */
bool bust_slots_save(bust_slots *s, char const *dir);

/* Writes the slot in use and the shared settings now, replacing the files atomically (a temporary file, then a rename), and
 * records it as the slot to load next start. The engine calls this at round ends, on slot and settings changes and whenever bust_slots_changed (outside a round's play); it writes nothing
 * when nothing changed:
 * the original has no autosave (the player saves from Options > Memory card). False when nothing could be written. */
bool bust_slots_autosave(bust_slots *s);

/* The same write without the wait: what is to be saved is copied here, and a thread of its own writes the same files in
 * the same order, so the caller does not stand still for the card (a round's decided end, a setting changed on a page).
 * One write at a time: a second one, and every function here that reads or writes the save folder, first waits for the
 * one in flight, as bust_slots_destroy does. Without a thread the files are written here. */
void bust_slots_autosave_begin(bust_slots *s);
/* Waits for the write in flight; false when it failed (it is then due again: bust_slots_changed). */
bool bust_slots_flush(bust_slots *s);
/* The same for a write that has ended, without waiting for one that has not. */
void bust_slots_poll(bust_slots *s);

/* Whether bust_slots_autosave would write anything: the settings, the slot in use or the choice of slot differ from what
 * was last loaded or written. */
bool bust_slots_changed(bust_slots const *s);

/* The autosave copy: every write of a slot (bust_slots_autosave, bust_slots_save) writes the same block and bindings again
 * beside it, slotN.bin.autosave and its .keys (not the roster file). Loading checks each slot against its copy: a slot damaged
 * or missing is restored from the copy, a slot behind its copy (the copy holds more progress and none less: the counters,
 * the best scores, the clear and unlock record) takes it, and a copy missing, damaged, behind, or differing only in what is
 * no progress (the name, the bindings, the difficulty, the mods) is written again from the slot. A slot and a copy each
 * holding progress the other lacks stay as they are: the slot is loaded and marked for the player to choose. */

/* The first slot marked so, -1 none. */
int bust_slots_conflict(bust_slots const *s);

/* The player's choice for a marked slot: its autosave copy over it (use_copy), or the slot kept and the copy written again
 * from it. False when the slot was not marked or a file could not be read or written. */
bool bust_slots_resolve(bust_slots *s, int slot, bool use_copy);

/* Selects a slot. Returns false if the slot is out of range. */
bool bust_slots_select(bust_slots *s, int slot);

/* The slot in use, or NULL. */
bust_slot *bust_slots_current(bust_slots *s);

/* Deletes a slot: the progression and the bindings go, and the slot's file
 * is removed. */
bool bust_slots_delete(bust_slots *s, int slot);

/* A slot's name, for the menu: the player's, else "SLOT <n>" (translated, n from 1). */
void bust_slots_slot_name(bust_slots const *s, int slot, char *out, int out_size);

/* A typed character as a name holds it (letters upper-cased), or 0 when names cannot hold it: A-Z, 0-9, space and
 * - . ! ? (the characters the menus' fonts draw in every language). */
int bust_slot_name_char(int c);

/* Sets a slot's name: the characters names cannot hold are dropped, the spaces at either end trimmed, cut at
 * BUST_SLOT_NAME_MAX; NULL or nothing left gives back the default. False for a slot out of range. */
bool bust_slots_set_name(bust_slots *s, int slot, char const *name);

#endif
