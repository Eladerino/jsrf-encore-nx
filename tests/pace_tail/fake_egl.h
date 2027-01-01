/* As much of EGL as nv2a_pace_egl.c uses; test_egl.c has the functions. */
#ifndef FAKE_EGL_H
#define FAKE_EGL_H
#include <stdint.h>
typedef void *EGLDisplay, *EGLSurface;
typedef unsigned EGLBoolean;
typedef int32_t EGLint;
#define EGLAPIENTRYP *
#define EGL_NO_DISPLAY ((EGLDisplay)0)
#define EGL_NO_SURFACE ((EGLSurface)0)
#define EGL_DRAW 0x3059
#define EGL_EXTENSIONS 0x3055
#define EGL_TRUE 1
EGLDisplay eglGetCurrentDisplay(void);
EGLSurface eglGetCurrentSurface(EGLint which);
const char *eglQueryString(EGLDisplay d, EGLint name);
void (*eglGetProcAddress(const char *name))(void);
EGLBoolean eglSurfaceAttrib(EGLDisplay d, EGLSurface s, EGLint name, EGLint v);
EGLint eglGetError(void);
#endif
