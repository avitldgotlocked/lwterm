#ifndef LW_GL_H
#define LW_GL_H

#include <GL/glcorearb.h>

#define LW_GL_FUNCS(X) \
    X(PFNGLGETSTRINGPROC, glGetString) \
    X(PFNGLGETINTEGERVPROC, glGetIntegerv) \
    X(PFNGLGETERRORPROC, glGetError) \
    X(PFNGLCLEARPROC, glClear) \
    X(PFNGLCLEARCOLORPROC, glClearColor) \
    X(PFNGLVIEWPORTPROC, glViewport) \
    X(PFNGLENABLEPROC, glEnable) \
    X(PFNGLDISABLEPROC, glDisable) \
    X(PFNGLBLENDFUNCPROC, glBlendFunc) \
    X(PFNGLGENTEXTURESPROC, glGenTextures) \
    X(PFNGLDELETETEXTURESPROC, glDeleteTextures) \
    X(PFNGLBINDTEXTUREPROC, glBindTexture) \
    X(PFNGLTEXIMAGE2DPROC, glTexImage2D) \
    X(PFNGLTEXSUBIMAGE2DPROC, glTexSubImage2D) \
    X(PFNGLTEXPARAMETERIPROC, glTexParameteri) \
    X(PFNGLPIXELSTOREIPROC, glPixelStorei) \
    X(PFNGLACTIVETEXTUREPROC, glActiveTexture) \
    X(PFNGLGENBUFFERSPROC, glGenBuffers) \
    X(PFNGLDELETEBUFFERSPROC, glDeleteBuffers) \
    X(PFNGLBINDBUFFERPROC, glBindBuffer) \
    X(PFNGLBUFFERDATAPROC, glBufferData) \
    X(PFNGLBUFFERSUBDATAPROC, glBufferSubData) \
    X(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays) \
    X(PFNGLDELETEVERTEXARRAYSPROC, glDeleteVertexArrays) \
    X(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray) \
    X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray) \
    X(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer) \
    X(PFNGLVERTEXATTRIBDIVISORPROC, glVertexAttribDivisor) \
    X(PFNGLCREATESHADERPROC, glCreateShader) \
    X(PFNGLDELETESHADERPROC, glDeleteShader) \
    X(PFNGLSHADERSOURCEPROC, glShaderSource) \
    X(PFNGLCOMPILESHADERPROC, glCompileShader) \
    X(PFNGLGETSHADERIVPROC, glGetShaderiv) \
    X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog) \
    X(PFNGLCREATEPROGRAMPROC, glCreateProgram) \
    X(PFNGLDELETEPROGRAMPROC, glDeleteProgram) \
    X(PFNGLATTACHSHADERPROC, glAttachShader) \
    X(PFNGLLINKPROGRAMPROC, glLinkProgram) \
    X(PFNGLGETPROGRAMIVPROC, glGetProgramiv) \
    X(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog) \
    X(PFNGLUSEPROGRAMPROC, glUseProgram) \
    X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) \
    X(PFNGLUNIFORM1IPROC, glUniform1i) \
    X(PFNGLUNIFORM2FPROC, glUniform2f) \
    X(PFNGLDRAWARRAYSINSTANCEDPROC, glDrawArraysInstanced)

#define X(type, name) extern type lw_##name;
LW_GL_FUNCS(X)
#undef X

#define glGetString lw_glGetString
#define glGetIntegerv lw_glGetIntegerv
#define glGetError lw_glGetError
#define glClear lw_glClear
#define glClearColor lw_glClearColor
#define glViewport lw_glViewport
#define glEnable lw_glEnable
#define glDisable lw_glDisable
#define glBlendFunc lw_glBlendFunc
#define glGenTextures lw_glGenTextures
#define glDeleteTextures lw_glDeleteTextures
#define glBindTexture lw_glBindTexture
#define glTexImage2D lw_glTexImage2D
#define glTexSubImage2D lw_glTexSubImage2D
#define glTexParameteri lw_glTexParameteri
#define glPixelStorei lw_glPixelStorei
#define glActiveTexture lw_glActiveTexture
#define glGenBuffers lw_glGenBuffers
#define glDeleteBuffers lw_glDeleteBuffers
#define glBindBuffer lw_glBindBuffer
#define glBufferData lw_glBufferData
#define glBufferSubData lw_glBufferSubData
#define glGenVertexArrays lw_glGenVertexArrays
#define glDeleteVertexArrays lw_glDeleteVertexArrays
#define glBindVertexArray lw_glBindVertexArray
#define glEnableVertexAttribArray lw_glEnableVertexAttribArray
#define glVertexAttribPointer lw_glVertexAttribPointer
#define glVertexAttribDivisor lw_glVertexAttribDivisor
#define glCreateShader lw_glCreateShader
#define glDeleteShader lw_glDeleteShader
#define glShaderSource lw_glShaderSource
#define glCompileShader lw_glCompileShader
#define glGetShaderiv lw_glGetShaderiv
#define glGetShaderInfoLog lw_glGetShaderInfoLog
#define glCreateProgram lw_glCreateProgram
#define glDeleteProgram lw_glDeleteProgram
#define glAttachShader lw_glAttachShader
#define glLinkProgram lw_glLinkProgram
#define glGetProgramiv lw_glGetProgramiv
#define glGetProgramInfoLog lw_glGetProgramInfoLog
#define glUseProgram lw_glUseProgram
#define glGetUniformLocation lw_glGetUniformLocation
#define glUniform1i lw_glUniform1i
#define glUniform2f lw_glUniform2f
#define glDrawArraysInstanced lw_glDrawArraysInstanced

int gl_load(void *(*getproc)(const char *));

#endif
