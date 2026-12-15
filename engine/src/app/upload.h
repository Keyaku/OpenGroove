/* upload.h — pictures from the assets and from files as the renderer's textures: the id, 0 when there is none to show. `w` and
 * `h` take the size where they are given. */
#ifndef BUST_APP_UPLOAD_H
#define BUST_APP_UPLOAD_H

#include "../format/assets.h"
#include "../gfx/gfx.h"

/* An archive's TEXTURE entry. */
u32 bust_upload_entry(bust_renderer *r, bust_archive *ar, u32 entry, int *w, int *h);
/* The same as a texture of the 3D scene (bust_texture.scene: TEXTURE UPSCALING scales it). */
u32 bust_upload_scene_entry(bust_renderer *r, bust_archive *ar, u32 entry);
/* Entry `i` of the art set's `key` (script/page.h bust_art_archive). */
u32 bust_upload_art(bust_renderer *r, bust_assets *a, char const *key, int i, int *w, int *h);
/* A PNG or a JPEG as a direct texture, its alpha cut at half. */
u32 bust_upload_image(bust_renderer *r, u8 const *png, size_t size, int *w, int *h);

#endif
