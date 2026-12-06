#pragma once
#include <OpenGLES/ES3/gl.h>
#include <OpenGLES/ES3/glext.h>
#include <OpenGLES/ES2/glext.h>

static inline int epoxy_gl_version(void) { return 30; }
static inline bool epoxy_has_gl_extension(const char *e) { (void)e; return false; }

#ifndef GL_MAP_PERSISTENT_BIT
#define GL_MAP_PERSISTENT_BIT 0x0040
#endif
#ifndef GL_MAP_COHERENT_BIT
#define GL_MAP_COHERENT_BIT 0x0080
#endif
#ifndef GL_COMPRESSED_RGB_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGB_S3TC_DXT1_EXT 0x83F0
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT3_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT 0x83F2
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT5_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif
#ifndef GL_UNIFORM_BUFFER
#define GL_UNIFORM_BUFFER 0x8A11
#endif
#ifndef GL_DEPTH24_STENCIL8
#define GL_DEPTH24_STENCIL8 0x88F0
#endif

static inline void glBufferStorage(GLenum t, GLsizeiptr sz, const void *d, GLbitfield f) {
    (void)f;
    glBufferData(t, sz, d, GL_STATIC_DRAW);
}
static inline void glClearDepth(double d) {
    glClearDepthf((GLfloat)d);
}
static inline void glDrawElementsBaseVertex(GLenum m, GLsizei c, GLenum t, const void *i, GLint b) {
    (void)b;
    glDrawElements(m, c, t, i);
}
static inline void glDrawElementsInstanced(GLenum m, GLsizei c, GLenum t, const void *i, GLsizei primcount) {
    for (GLsizei k = 0; k < primcount; ++k) {
        glDrawElements(m, c, t, i);
    }
}
static inline void glDrawArraysInstanced(GLenum m, GLint first, GLsizei count, GLsizei primcount) {
    for (GLsizei k = 0; k < primcount; ++k) {
        glDrawArrays(m, first, count);
    }
}
