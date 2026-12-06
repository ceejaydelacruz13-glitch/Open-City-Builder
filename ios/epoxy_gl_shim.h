#pragma once
#include <OpenGLES/ES3/gl.h>
#include <OpenGLES/ES3/glext.h>
#include <OpenGLES/ES2/glext.h>

static inline int epoxy_gl_version(void) { return 33; }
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

#ifdef __cplusplus
#include <string>
static inline void ocb_ios_glShaderSource(GLuint shader, GLsizei count, const GLchar *const *strings, const GLint *lengths) {
    std::string src;
    for (GLsizei i = 0; i < count; ++i) {
        if (!strings || !strings[i]) continue;
        if (lengths && lengths[i] >= 0) src.append(strings[i], lengths[i]);
        else src.append(strings[i]);
    }
    const char *es_hdr = "#version 300 es\nprecision highp float;\nprecision highp int;\n";
    size_t pos = src.find("#version 330 core");
    if (pos != std::string::npos) {
        src.replace(pos, 17, es_hdr);
    } else if ((pos = src.find("#version 330")) != std::string::npos) {
        src.replace(pos, 12, es_hdr);
    }
    const GLchar *p = src.c_str();
    GLint len = static_cast<GLint>(src.size());
    ::glShaderSource(shader, 1, &p, &len);
}
#define glShaderSource ocb_ios_glShaderSource
#endif

#ifdef __cplusplus
static GLint ocb_ios_default_fbo = -1;
static inline void ocb_ios_capture_fbo(void) {
    if (ocb_ios_default_fbo <= 0) {
        GLint cur = 0;
        ::glGetIntegerv(GL_FRAMEBUFFER_BINDING, &cur);
        if (cur > 0) ocb_ios_default_fbo = cur;
    }
}
static inline void ocb_ios_glBindFramebuffer(GLenum target, GLuint fb) {
    ocb_ios_capture_fbo();
    if (fb == 0 && ocb_ios_default_fbo > 0) {
        fb = static_cast<GLuint>(ocb_ios_default_fbo);
    }
    ::glBindFramebuffer(target, fb);
}
#define glBindFramebuffer ocb_ios_glBindFramebuffer
#endif
