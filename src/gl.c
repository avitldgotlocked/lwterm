#include "gl.h"
#include "util.h"

#define X(type, name) type lw_##name;
LW_GL_FUNCS(X)
#undef X

int gl_load(void *(*getproc)(const char *))
{
    int missing = 0;
#define X(type, name) \
    lw_##name = (type)getproc(#name); \
    if (!lw_##name) { lw_log("missing GL function %s", #name); missing++; }
    LW_GL_FUNCS(X)
#undef X
    return missing ? -1 : 0;
}
