/* test_gltf.c — the .glb reader (format/gltf.h) on files written here: the hierarchy and its TRS, an indexed triangle mesh
 * with u16 indices, float positions and normalized u8 texture coordinates in an interleaved (strided) view, a material
 * whose base colour texture is an image in the BIN chunk, and the malformed cases. No disc needed. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/format/gltf.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static void w32(u8 *const p, u32 const v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

/* A .glb of `json` and `bin` (both padded to 4). */
static size_t glb(u8 *const out, char const *const json, u8 const *const bin, size_t const bin_size)
{
	size_t jl = (strlen(json) + 3) & ~(size_t)3, bl = (bin_size + 3) & ~(size_t)3, n = 12;
	w32(out + n, (u32)jl); w32(out + n + 4, 0x4e4f534au); memset(out + n + 8, ' ', jl); memcpy(out + n + 8, json, strlen(json)); n += 8 + jl;
	if (bin) {
		w32(out + n, (u32)bl); w32(out + n + 4, 0x004e4942u); memset(out + n + 8, 0, bl); memcpy(out + n + 8, bin, bin_size); n += 8 + bl;
	}
	w32(out, 0x46546c67u); w32(out + 4, 2); w32(out + 8, (u32)n);
	return n;
}

int main(void)
{
	/* BIN: 4 vertices interleaved { f32 x, y, z; u8 u, v; pad 2 } (16 bytes), then 6 u16 indices, then a 5-byte "image" */
	u8 bin[64 + 12 + 8];
	memset(bin, 0, sizeof bin);
	f32 const pos[4][3] = { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 2, 0 }, { 0, 2, -3.5f } };
	u8 const uv[4][2] = { { 0, 0 }, { 255, 0 }, { 255, 255 }, { 0, 255 } };
	for (int i = 0; i < 4; i++) {
		memcpy(bin + 16 * i, pos[i], 12); bin[16 * i + 12] = uv[i][0]; bin[16 * i + 13] = uv[i][1];
	}
	u16 const idx[6] = { 0, 1, 2, 0, 2, 3 };
	memcpy(bin + 64, idx, 12);
	memcpy(bin + 76, "\x89PNG\x01", 5);
	char const *const json =
		"{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
		"\"nodes\":[{\"name\":\"floor\",\"children\":[1],\"translation\":[10,20,30]},"
		"{\"name\":\"prop\",\"mesh\":0,\"rotation\":[0,0.7071068,0,0.7071068],\"scale\":[2,2,2]}],"
		"\"meshes\":[{\"name\":\"m\",\"primitives\":[{\"attributes\":{\"POSITION\":0,\"TEXCOORD_0\":1},\"indices\":2,\"material\":0}]}],"
		"\"materials\":[{\"name\":\"tile\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,0.5,0.25,1],\"baseColorTexture\":{\"index\":0}},"
		"\"alphaMode\":\"MASK\",\"doubleSided\":true}],"
		"\"textures\":[{\"source\":0}],\"images\":[{\"bufferView\":2,\"mimeType\":\"image/png\"}],"
		"\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
		"{\"bufferView\":0,\"byteOffset\":12,\"componentType\":5121,\"normalized\":true,\"count\":4,\"type\":\"VEC2\"},"
		"{\"bufferView\":1,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}],"
		"\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":64,\"byteStride\":16},{\"buffer\":0,\"byteOffset\":64,\"byteLength\":12},"
		"{\"buffer\":0,\"byteOffset\":76,\"byteLength\":5}],\"buffers\":[{\"byteLength\":84}]}";
	static u8 file[4096];
	size_t n = glb(file, json, bin, sizeof bin);
	bust_gltf g;
	char err[128] = "";
	printf("test: a small scene\n");
	CHECK(bust_gltf_read(&g, file, n, err, sizeof err), "the file reads (%s)", err);
	if (g.node_count == 2) {
		CHECK(!strcmp(g.node[0].name, "floor") && g.node[0].parent == -1 && g.node[1].parent == 0 && g.node[1].mesh == 0, "the hierarchy");
		CHECK(g.node[0].matrix[12] == 10 && g.node[0].matrix[13] == 20 && g.node[0].matrix[14] == 30, "the translation");
		/* 90 degrees about y, scale 2: x -> -z (column 0 = (0, 0, -2)) */
		CHECK(fabsf(g.node[1].matrix[0]) < 1e-5f && fabsf(g.node[1].matrix[2] + 2) < 1e-5f && fabsf(g.node[1].matrix[5] - 2) < 1e-5f, "the rotation and scale");
		CHECK(g.scene_root_count == 1 && g.scene_root[0] == 0, "the scene's root");
	} else {
		CHECK(0, "two nodes (%d)", g.node_count);
	}
	if (g.mesh_count == 1 && g.mesh[0].primitive_count == 1) {
		bust_gltf_primitive const *const p = &g.mesh[0].primitive[0];
		CHECK(p->vertex_count == 4 && p->index_count == 6 && p->index[5] == 3, "the indices");
		CHECK(p->pos[3 * 3 + 2] == -3.5f && p->pos[2 * 3 + 1] == 2, "the positions through the stride");
		CHECK(p->uv && p->uv[2] == 1.0f && p->uv[7] == 1.0f && p->uv[6] == 0, "the normalized texture coordinates");
		CHECK(p->material == 0 && !p->colour, "the material, no colours");
	} else {
		CHECK(0, "one primitive");
	}
	if (g.material_count == 1 && g.image_count == 1) {
		CHECK(g.material[0].image == 0 && g.material[0].alpha == 1 && g.material[0].double_sided && g.material[0].colour[2] == 0.25f, "the material");
		CHECK(g.image[0].size == 5 && !memcmp(g.image[0].data, "\x89PNG", 4) && !strcmp(g.image[0].mime, "image/png"), "the embedded image");
	} else {
		CHECK(0, "one material and image");
	}
	bust_gltf_free(&g);

	printf("test: malformed files\n");
	CHECK(!bust_gltf_read(&g, file, 10, err, sizeof err), "a short file");
	n = glb(file, "{\"meshes\":[{\"primitives\":[{\"mode\":1,\"attributes\":{}}]}]}", NULL, 0);
	CHECK(!bust_gltf_read(&g, file, n, err, sizeof err) && strstr(err, "triangle"), "lines are refused (%s)", err);
	n = glb(file, "{\"nodes\":[{\"children\":[0]}]}", NULL, 0);
	CHECK(!bust_gltf_read(&g, file, n, err, sizeof err), "a node its own child");
	n = glb(file, "{\"nodes\":[ {\"name\": }", NULL, 0);
	CHECK(!bust_gltf_read(&g, file, n, err, sizeof err) && strstr(err, "JSON"), "malformed JSON (%s)", err);
	/* the good scene with one part changed: a negative view offset, a negative accessor offset, an index that is a negative
	 * float (z of vertices 1..3: 0, 0, -3.5) */
	static struct { char const *from, *to, *what; } const bad[] = {
		{ "{\"buffer\":0,\"byteOffset\":64,\"byteLength\":12}", "{\"buffer\":0,\"byteOffset\":-8,\"byteLength\":12}", "a negative view offset" },
		{ "{\"bufferView\":0,\"componentType\":5126,\"count\":4", "{\"bufferView\":0,\"byteOffset\":-16,\"componentType\":5126,\"count\":4", "a negative accessor offset" },
		{ "{\"bufferView\":1,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}", "{\"bufferView\":0,\"byteOffset\":24,\"componentType\":5126,\"count\":3,\"type\":\"SCALAR\"}", "a negative index" },
	};
	for (size_t k = 0; k < sizeof bad / sizeof bad[0]; k++) {
		static char changed[2048];
		char const *const at = strstr(json, bad[k].from);
		if (!at) {
			CHECK(0, "the scene holds the part to change for %s", bad[k].what);
			continue;
		}
		snprintf(changed, sizeof changed, "%.*s%s%s", (int)(at - json), json, bad[k].to, at + strlen(bad[k].from));
		n = glb(file, changed, bin, sizeof bin);
		CHECK(!bust_gltf_read(&g, file, n, err, sizeof err), "%s is refused", bad[k].what);
	}
	n = glb(file, "    ", NULL, 0);
	CHECK(!bust_gltf_read(&g, file, n, err, sizeof err) && strstr(err, "JSON"), "a blank JSON chunk (%s)", err);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
