/* coplanar.h — the faces of a mesh that lie on another face's plane and over it: a decal and the face under it.
 *
 * A depth kept a pixel orders two faces by their distance, and two on one plane have none between them: which one shows
 * is then the depths' rounding, a pixel at a time. Such faces keep the order their sort gives them; every other face of
 * a mesh the depth orders as the sort does, or better (two that cross). */
#ifndef BUST_MODEL_COPLANAR_H
#define BUST_MODEL_COPLANAR_H

#include "../util/bust_a_groove.h"

/* A face: its corners in one space (3 or 4, around its outline: the way round says which side it faces), and whether
 * it is drawn from both sides. */
typedef struct {
	vec3 p[4];
	u8 n;
	bool two_sided;
} bust_coplanar_face;

/* mark[i] = 1 for each of the `n` faces that has another on its plane and over it, 0 for the others. Two faces are on
 * one plane when every corner of each is within `gap` of the other's plane and they face the same way (a face drawn
 * from both sides faces either); they are over each other when their outlines meet by more than `touch` along every
 * direction of the plane: two that share an edge or a corner are not. False: no memory (nothing is marked). */
bool bust_coplanar_mark(bust_coplanar_face const *f, int n, f32 gap, f32 touch, u8 *mark);

#endif
