/* gl_api.h — the OpenGL 3.3 core / OpenGL ES entry points the GL renderer uses.
 *
 * The engine declares the handful of functions and constants it needs itself
 * and loads them by name through the platform's `get proc address`, so it
 * links against no GL library and includes no system GL header (which differs
 * on every platform). Each entry is one line of the table below; adding a
 * function is one line.
 */
#ifndef BUST_GFX_GL_API_H
#define BUST_GFX_GL_API_H

#include <stddef.h>

typedef unsigned int GLenum;
typedef unsigned int GLuint;
typedef int GLint;
typedef int GLsizei;
typedef unsigned char GLboolean;
typedef unsigned int GLbitfield;
typedef float GLfloat;
typedef char GLchar;
typedef ptrdiff_t GLsizeiptr;
typedef ptrdiff_t GLintptr;

enum {
	GL_FALSE = 0,
	GL_TRUE = 1,
	GL_NO_ERROR = 0,
	GL_DEPTH_BUFFER_BIT = 0x00000100,
	GL_STENCIL_BUFFER_BIT = 0x00000400,
	GL_STENCIL_TEST = 0x0B90,
	GL_DEPTH24_STENCIL8 = 0x88F0,
	GL_DEPTH_STENCIL = 0x84F9,
	GL_UNSIGNED_INT_24_8 = 0x84FA,
	GL_DEPTH_STENCIL_ATTACHMENT = 0x821A,
	GL_NOTEQUAL = 0x0205,
	GL_KEEP = 0x1E00,
	GL_REPLACE = 0x1E01,
	GL_COLOR_BUFFER_BIT = 0x00004000,
	GL_TRIANGLES = 0x0004,
	GL_LESS = 0x0201,
	GL_LEQUAL = 0x0203,
	GL_ALWAYS = 0x0207,
	GL_ZERO = 0,
	GL_ONE = 1,
	GL_SRC_COLOR = 0x0300,
	GL_ONE_MINUS_SRC_COLOR = 0x0301,
	GL_SRC_ALPHA = 0x0302,
	GL_ONE_MINUS_SRC_ALPHA = 0x0303,
	GL_CONSTANT_COLOR = 0x8001,
	GL_DST_COLOR = 0x0306,
	GL_BLEND = 0x0BE2,
	GL_DEPTH_TEST = 0x0B71,
	GL_CULL_FACE = 0x0B44,
	GL_SCISSOR_TEST = 0x0C11,
	GL_UNPACK_ALIGNMENT = 0x0CF5,
	GL_TEXTURE_2D = 0x0DE1,
	GL_UNSIGNED_BYTE = 0x1401,
	GL_FLOAT = 0x1406,
	GL_UNSIGNED_SHORT = 0x1403,
	GL_UNPACK_ROW_LENGTH = 0x0CF2,
	GL_MAX_TEXTURE_SIZE = 0x0D33,
	GL_MAX_RENDERBUFFER_SIZE = 0x84E8,
	GL_RGBA = 0x1908,
	GL_RED_INTEGER = 0x8D94,
	GL_RGBA_INTEGER = 0x8D99,
	GL_RGBA32I = 0x8D82,
	GL_INT = 0x1404,
	GL_PACK_ALIGNMENT = 0x0D05,
	GL_RGBA8 = 0x8058,
	GL_R8UI = 0x8232,
	GL_LUMINANCE = 0x1909,
	GL_DEPTH_COMPONENT16 = 0x81A5,
	GL_STENCIL_INDEX8 = 0x8D48,
	GL_EXTENSIONS = 0x1F03,
	GL_NEAREST = 0x2600,
	GL_LINEAR = 0x2601,
	GL_TEXTURE_MAG_FILTER = 0x2800,
	GL_TEXTURE_MIN_FILTER = 0x2801,
	GL_TEXTURE_WRAP_S = 0x2802,
	GL_TEXTURE_WRAP_T = 0x2803,
	GL_CLAMP_TO_EDGE = 0x812F,
	GL_REPEAT = 0x2901,
	GL_UNSIGNED_SHORT_5_5_5_1 = 0x8034,
	GL_HIGH_FLOAT = 0x8DF2,
	GL_TEXTURE0 = 0x84C0,
	GL_TEXTURE1 = 0x84C1,
	GL_TEXTURE2 = 0x84C2,
	GL_TEXTURE3 = 0x84C3,
	GL_ARRAY_BUFFER = 0x8892,
	GL_ELEMENT_ARRAY_BUFFER = 0x8893,
	GL_UNSIGNED_INT = 0x1405,
	GL_STREAM_DRAW = 0x88E0,
	GL_STATIC_DRAW = 0x88E4,
	GL_PIXEL_UNPACK_BUFFER = 0x88EC,
	GL_MAP_WRITE_BIT = 0x0002,
	GL_MAP_INVALIDATE_BUFFER_BIT = 0x0008,
	GL_FRAGMENT_SHADER = 0x8B30,
	GL_VERTEX_SHADER = 0x8B31,
	GL_COMPILE_STATUS = 0x8B81,
	GL_LINK_STATUS = 0x8B82,
	GL_SHADER_SOURCE_LENGTH = 0x8B88,
	GL_PROGRAM_BINARY_LENGTH = 0x8741,
	GL_NUM_PROGRAM_BINARY_FORMATS = 0x87FE,
	GL_INFO_LOG_LENGTH = 0x8B84,
	GL_FUNC_ADD = 0x8006,
	GL_FUNC_REVERSE_SUBTRACT = 0x800B,
	GL_FRAMEBUFFER = 0x8D40,
	GL_RENDERBUFFER = 0x8D41,
	GL_COLOR_ATTACHMENT0 = 0x8CE0,
	GL_DEPTH_ATTACHMENT = 0x8D00,
	GL_STENCIL_ATTACHMENT = 0x8D20,
	GL_DEPTH_COMPONENT24 = 0x81A6,
	GL_FRAMEBUFFER_COMPLETE = 0x8CD5,
};

enum {
	GL_SHORT = 0x1402,
	GL_UNIFORM_BUFFER = 0x8A11,
	GL_MAX_UNIFORM_BLOCK_SIZE = 0x8A30,
};
#define GL_INVALID_INDEX 0xFFFFFFFFu

enum {
	GL_VERSION = 0x1F02,
	GL_RENDERER = 0x1F01,
	GL_FRAMEBUFFER_BINDING = 0x8CA6,
};

/* The entry points that only one kind of context has, loaded when present (gfx_gl.c): OpenGL ES has no double-precision
 * depth clear and desktop 3.3 no float one; glInvalidateFramebuffer is ES 3.0's and desktop 4.3's, glDiscardFramebufferEXT ES 2.0's
 * extension for the same (EXT_discard_framebuffer); the uniform blocks' calls are ES 3.0's and desktop 3.1's (the GPU
 * meshes, which a context without them does not get); a linked program's binary is ES 3.0's and desktop 4.1's (gfx_gl.c
 * "program binaries": without it an effect's programs are linked where they are set); glGetShaderPrecisionFormat is
 * ES 2.0's and desktop 4.1's (whether a fragment shader has highp floats: the lite pipeline's test). */
#define BUST_GL_OPTIONAL_FUNCS(X) \
	X(void, glGetProgramBinary, (GLuint, GLsizei, GLsizei *, GLenum *, void *)) \
	X(void, glProgramBinary, (GLuint, GLenum, void const *, GLsizei)) \
	X(void, glGetShaderSource, (GLuint, GLsizei, GLsizei *, GLchar *)) \
	X(void, glClearDepth, (double)) \
	X(void, glClearDepthf, (GLfloat)) \
	X(void, glDepthRange, (double, double)) \
	X(void, glDepthRangef, (GLfloat, GLfloat)) \
	X(void, glInvalidateFramebuffer, (GLenum, GLsizei, GLenum const *)) \
	X(void, glDiscardFramebufferEXT, (GLenum, GLsizei, GLenum const *)) \
	X(void, glGetShaderPrecisionFormat, (GLenum, GLenum, GLint *, GLint *)) \
	X(void, glBindBufferBase, (GLenum, GLuint, GLuint)) \
	X(GLuint, glGetUniformBlockIndex, (GLuint, GLchar const *)) \
	X(void, glUniformBlockBinding, (GLuint, GLuint, GLuint)) \
	X(void, glBufferSubData, (GLenum, GLintptr, GLsizeiptr, void const *))

/* The entry points OpenGL ES 2.0 does not have: needed on every other context, not used on an ES 2.0 one (gfx_gl.c). */
#define BUST_GL_ES3_FUNCS(X) \
	X(void, glBindVertexArray, (GLuint)) \
	X(void, glDeleteVertexArrays, (GLsizei, GLuint const *)) \
	X(void, glGenVertexArrays, (GLsizei, GLuint *)) \
	X(void *, glMapBufferRange, (GLenum, GLintptr, GLsizeiptr, GLbitfield)) \
	X(GLboolean, glUnmapBuffer, (GLenum)) \
	X(void, glVertexAttribIPointer, (GLuint, GLint, GLenum, GLsizei, void const *))

/* X(return type, name, parameter list) */
#define BUST_GL_FUNCS(X) \
	X(void, glActiveTexture, (GLenum)) \
	X(void, glAttachShader, (GLuint, GLuint)) \
	X(void, glBindAttribLocation, (GLuint, GLuint, GLchar const *)) \
	X(void, glDisableVertexAttribArray, (GLuint)) \
	X(void, glBindBuffer, (GLenum, GLuint)) \
	X(void, glBindFramebuffer, (GLenum, GLuint)) \
	X(void, glBindRenderbuffer, (GLenum, GLuint)) \
	X(void, glBindTexture, (GLenum, GLuint)) \
	X(void, glBlendEquation, (GLenum)) \
	X(void, glBlendFunc, (GLenum, GLenum)) \
	X(void, glBlendColor, (GLfloat, GLfloat, GLfloat, GLfloat)) \
	X(void, glBlendFuncSeparate, (GLenum, GLenum, GLenum, GLenum)) \
	X(void, glBufferData, (GLenum, GLsizeiptr, void const *, GLenum)) \
	X(GLenum, glCheckFramebufferStatus, (GLenum)) \
	X(void, glClear, (GLbitfield)) \
	X(void, glClearColor, (GLfloat, GLfloat, GLfloat, GLfloat)) \
	X(unsigned char const *, glGetString, (GLenum)) \
	X(void, glStencilFunc, (GLenum, GLint, GLuint)) \
	X(void, glStencilOp, (GLenum, GLenum, GLenum)) \
	X(void, glCompileShader, (GLuint)) \
	X(GLuint, glCreateProgram, (void)) \
	X(GLuint, glCreateShader, (GLenum)) \
	X(void, glDeleteBuffers, (GLsizei, GLuint const *)) \
	X(void, glDeleteFramebuffers, (GLsizei, GLuint const *)) \
	X(void, glDeleteProgram, (GLuint)) \
	X(void, glDeleteRenderbuffers, (GLsizei, GLuint const *)) \
	X(void, glDeleteShader, (GLuint)) \
	X(void, glDeleteTextures, (GLsizei, GLuint const *)) \
	X(void, glDepthFunc, (GLenum)) \
	X(void, glDepthMask, (GLboolean)) \
	X(void, glColorMask, (GLboolean, GLboolean, GLboolean, GLboolean)) \
	X(void, glDisable, (GLenum)) \
	X(void, glDrawArrays, (GLenum, GLint, GLsizei)) \
	X(void, glDrawElements, (GLenum, GLsizei, GLenum, void const *)) \
	X(void, glEnable, (GLenum)) \
	X(void, glEnableVertexAttribArray, (GLuint)) \
	X(void, glFramebufferRenderbuffer, (GLenum, GLenum, GLenum, GLuint)) \
	X(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) \
	X(void, glGenBuffers, (GLsizei, GLuint *)) \
	X(void, glGenFramebuffers, (GLsizei, GLuint *)) \
	X(void, glGenRenderbuffers, (GLsizei, GLuint *)) \
	X(void, glGenTextures, (GLsizei, GLuint *)) \
	X(GLenum, glGetError, (void)) \
	X(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *)) \
	X(void, glGetProgramiv, (GLuint, GLenum, GLint *)) \
	X(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *)) \
	X(void, glGetShaderiv, (GLuint, GLenum, GLint *)) \
	X(GLint, glGetUniformLocation, (GLuint, GLchar const *)) \
	X(void, glLinkProgram, (GLuint)) \
	X(void, glPixelStorei, (GLenum, GLint)) \
	X(void, glReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *)) \
	X(void, glRenderbufferStorage, (GLenum, GLenum, GLsizei, GLsizei)) \
	X(void, glShaderSource, (GLuint, GLsizei, GLchar const *const *, GLint const *)) \
	X(void, glCopyTexSubImage2D, (GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei)) \
	X(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, void const *)) \
	X(void, glTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void const *)) \
	X(void, glGetIntegerv, (GLenum, GLint *)) \
	X(void, glTexParameteri, (GLenum, GLenum, GLint)) \
	X(void, glUniform1f, (GLint, GLfloat)) \
	X(void, glUniform1fv, (GLint, GLsizei, GLfloat const *)) \
	X(void, glUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat)) \
	X(void, glUniform1i, (GLint, GLint)) \
	X(void, glUniform2f, (GLint, GLfloat, GLfloat)) \
	X(void, glUniform3f, (GLint, GLfloat, GLfloat, GLfloat)) \
	X(void, glUniform2i, (GLint, GLint, GLint)) \
	X(void, glUseProgram, (GLuint)) \
	X(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, void const *)) \
	X(void, glViewport, (GLint, GLint, GLsizei, GLsizei))

#endif
