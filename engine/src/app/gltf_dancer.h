/* gltf_dancer.h — a round's dancer from its .glb (model/dancer_gltf.h; .claude/docs/engine/CONTENT.md "glTF dancers"). */
#ifndef BUST_APP_GLTF_DANCER_H
#define BUST_APP_GLTF_DANCER_H

#include "../script/content.h"
#include "battle_setup.h"

/* Loads `path` into actor `a` (its mesh, its clips by the definition's [clips] and the animations' names, an identity node
 * map) and uploads its images as the actor's textures (PNG; embedded or beside the file). False (a message in err) when
 * the file cannot be read or made into a dancer. */
bool bust_setup_load_gltf_body(bust_battle_setup *s, bust_actor *a, bust_char_def const *d, char const *path, char *err, size_t es);
/* Frees the actor's glTF textures. */
void bust_setup_free_gltf_body(bust_battle_setup *s, bust_actor *a);

#endif
