/* shc.c — a shader compiled from GLSL to SPIR-V by glslang, through its C interface (shc.h). */
#ifdef BUST_VULKAN

#include "shc.h"

#include <stdio.h>
#include <string.h>

#if defined(__GLIBC__)
#include <malloc.h>
#endif
#include <pthread.h>

#include <glslang/build_info.h>
#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>

/* glslang's process-wide state (bust_shc_release frees it) and its compiles, one at a time */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static bool g_ready;
static int g_holds;   /* bust_shc_hold: callers with more to compile */

/* glslang's first error, "ERROR: 0:12: 'x' : undeclared identifier", as "line 12: 'x' : undeclared identifier". */
static void first_error(char const *const log, char *const err, size_t const err_size)
{
	if (!err || !err_size) {
		return;
	}
	char const *at = log ? strstr(log, "ERROR: ") : NULL;
	if (!at) {
		snprintf(err, err_size, "the shader does not compile");
		return;
	}
	at += strlen("ERROR: ");
	int string = 0, line = 0, used = 0;
	size_t n = 0;
	if (sscanf(at, "%d:%d: %n", &string, &line, &used) == 2 && used > 0) {
		at += used;
		if (!strncmp(at, "'' : ", 5)) {   /* an error without a token to name */
			at += 5;
		}
		while (*at == ' ') {
			at++;
		}
		n = (size_t)snprintf(err, err_size, "line %d: ", line);
	}
	/* the line, and the one after it when the first only announces it ("Recursion detected:") */
	int lines = 0;
	while (*at && n + 1 < err_size) {
		if (*at == '\r' || *at == '\n') {
			if (lines == 1 || n == 0 || err[n - 1] != ':') {
				break;
			}
			lines++;
			while (at[1] == ' ' || at[1] == '\n' || at[1] == '\r') {
				at++;
			}
			err[n++] = ' ';
		} else {
			err[n++] = *at;
		}
		at++;
	}
	while (n > 0 && err[n - 1] == ' ') {
		n--;
	}
	err[n < err_size ? n : err_size - 1] = '\0';
}

/* The text parsed, linked and written as SPIR-V; under g_mu. */
static u32 *compile(glslang_input_t const *const in, char const *const preamble, size_t *const words, char *const err, size_t const err_size)
{
	glslang_shader_t *const shader = glslang_shader_create(in);
	if (!shader) {
		first_error(NULL, err, err_size);
		return NULL;
	}
	glslang_shader_set_preamble(shader, preamble);
	if (!glslang_shader_preprocess(shader, in) || !glslang_shader_parse(shader, in)) {
		first_error(glslang_shader_get_info_log(shader), err, err_size);
		glslang_shader_delete(shader);
		return NULL;
	}
	u32 *out = NULL;
	glslang_program_t *const program = glslang_program_create();
	glslang_program_add_shader(program, shader);
	if (!glslang_program_link(program, GLSLANG_MSG_SPV_RULES_BIT | GLSLANG_MSG_VULKAN_RULES_BIT)) {
		first_error(glslang_program_get_info_log(program), err, err_size);
	} else {
		glslang_program_SPIRV_generate(program, in->stage);
		size_t const n = glslang_program_SPIRV_get_size(program);
		out = n ? bust_alloc(n * sizeof *out) : NULL;
		if (out) {
			glslang_program_SPIRV_get(program, out);
			*words = n;
		} else {
			first_error(NULL, err, err_size);
		}
	}
	glslang_program_delete(program);
	glslang_shader_delete(shader);
	return out;
}

u32 *bust_shc_compile(char const *const src, size_t const len, int const stage, char const *const *const defines, int const ndefines,
	size_t *const words, char *const err, size_t const err_size)
{
	*words = 0;
	if (err && err_size) {
		err[0] = '\0';
	}
	/* the defines as the lines glslang puts after #version, and the text ended by a NUL */
	enum { PREAMBLE = 1024 };
	char preamble[PREAMBLE] = "";
	size_t at = 0;
	for (int k = 0; k < ndefines; k++) {
		if (at >= PREAMBLE) {
			break;
		}
		at += (size_t)snprintf(preamble + at, PREAMBLE - at, "#define %s 1\n", defines[k]);
	}
	char *const text = len <= BUST_SHC_TEXT_MAX && at < PREAMBLE ? bust_alloc(len + 1) : NULL;
	if (!text) {
		if (err && err_size) {
			snprintf(err, err_size, "the text is too long");
		}
		return NULL;
	}
	memcpy(text, src, len);
	text[len] = '\0';
	glslang_input_t const in = {
		.language = GLSLANG_SOURCE_GLSL, .stage = stage == BUST_SHC_VERTEX ? GLSLANG_STAGE_VERTEX : GLSLANG_STAGE_FRAGMENT,
		.client = GLSLANG_CLIENT_VULKAN, .client_version = GLSLANG_TARGET_VULKAN_1_3, .target_language = GLSLANG_TARGET_SPV,
		.target_language_version = GLSLANG_TARGET_SPV_1_3, .code = text, .default_version = 450,
		.default_profile = GLSLANG_NO_PROFILE, .messages = GLSLANG_MSG_DEFAULT_BIT, .resource = glslang_default_resource(),
	};
	u32 *out = NULL;
	pthread_mutex_lock(&g_mu);
	if (!g_ready) {
		g_ready = glslang_initialize_process() != 0;
	}
	if (g_ready) {
		out = compile(&in, preamble, words, err, err_size);
	} else if (err && err_size) {
		snprintf(err, err_size, "the shader compiler did not start");
	}
	pthread_mutex_unlock(&g_mu);
	bust_free(text);
	return out;
}

void bust_shc_hold(void)
{
	pthread_mutex_lock(&g_mu);
	g_holds++;
	pthread_mutex_unlock(&g_mu);
}

void bust_shc_release(bool const held)
{
	pthread_mutex_lock(&g_mu);
	if (held && g_holds > 0) {
		g_holds--;
	}
	if (g_ready && g_holds == 0) {
		glslang_finalize_process();
		g_ready = false;
		/* the compiler's heap, freed, given back to the system: glibc keeps it otherwise (8 MB after a first effect) */
#if defined(__GLIBC__)
		malloc_trim(0);
#endif
	}
	pthread_mutex_unlock(&g_mu);
}

u32 bust_shc_version(void)
{
	return (u32)GLSLANG_VERSION_MAJOR << 20 | (u32)GLSLANG_VERSION_MINOR << 10 | (u32)GLSLANG_VERSION_PATCH;
}

#endif
