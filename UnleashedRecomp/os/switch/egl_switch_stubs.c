// EGL (devkitPro's SDL2). SDL's Switch video driver keeps a table of EGL entry points for OpenGL windows, so
// libSDL2.a references them as soon as SDL video is used. This app draws with deko3d (its window is created without
// SDL_WINDOW_OPENGL), so SDL never calls them, and devkitPro's libEGL.a would only bring an OpenGL driver along.
// Should SDL ever try, it gets "no display" / EGL_FALSE and reports an SDL error.

#ifdef __SWITCH__

#include <stdint.h>
#include <stddef.h>

#define EGL_STUB __attribute__((weak))
#define EGL_STUB_FALSE 0u              // EGL_FALSE
#define EGL_STUB_NOT_INITIALIZED 0x3001 // EGL_NOT_INITIALIZED
#define EGL_STUB_NONE 0x3038u          // EGL_NONE

EGL_STUB void *eglGetDisplay(void *display) { (void)display; return NULL; }
EGL_STUB void *eglGetPlatformDisplay(unsigned int platform, void *display, const intptr_t *attributes)
{ (void)platform; (void)display; (void)attributes; return NULL; }
EGL_STUB unsigned int eglInitialize(void *display, int *major, int *minor)
{ (void)display; (void)major; (void)minor; return EGL_STUB_FALSE; }
EGL_STUB unsigned int eglTerminate(void *display) { (void)display; return EGL_STUB_FALSE; }
EGL_STUB void *eglGetProcAddress(const char *name) { (void)name; return NULL; }
EGL_STUB unsigned int eglChooseConfig(void *display, const int *attributes, void **configs, int size, int *count)
{ (void)display; (void)attributes; (void)configs; (void)size; if (count != NULL) *count = 0; return EGL_STUB_FALSE; }
EGL_STUB unsigned int eglGetConfigs(void *display, void **configs, int size, int *count)
{ (void)display; (void)configs; (void)size; if (count != NULL) *count = 0; return EGL_STUB_FALSE; }
EGL_STUB unsigned int eglGetConfigAttrib(void *display, void *config, int attribute, int *value)
{ (void)display; (void)config; (void)attribute; (void)value; return EGL_STUB_FALSE; }
EGL_STUB void *eglCreateContext(void *display, void *config, void *share, const int *attributes)
{ (void)display; (void)config; (void)share; (void)attributes; return NULL; }
EGL_STUB unsigned int eglDestroyContext(void *display, void *context) { (void)display; (void)context; return EGL_STUB_FALSE; }
EGL_STUB void *eglCreatePbufferSurface(void *display, void *config, const int *attributes)
{ (void)display; (void)config; (void)attributes; return NULL; }
EGL_STUB void *eglCreateWindowSurface(void *display, void *config, void *window, const int *attributes)
{ (void)display; (void)config; (void)window; (void)attributes; return NULL; }
EGL_STUB unsigned int eglDestroySurface(void *display, void *surface) { (void)display; (void)surface; return EGL_STUB_FALSE; }
EGL_STUB unsigned int eglQuerySurface(void *display, void *surface, int attribute, int *value)
{ (void)display; (void)surface; (void)attribute; (void)value; return EGL_STUB_FALSE; }
EGL_STUB unsigned int eglMakeCurrent(void *display, void *draw, void *read, void *context)
{ (void)display; (void)draw; (void)read; (void)context; return EGL_STUB_FALSE; }
EGL_STUB void *eglGetCurrentContext(void) { return NULL; }
EGL_STUB void *eglGetCurrentDisplay(void) { return NULL; }
EGL_STUB void *eglGetCurrentSurface(int which) { (void)which; return NULL; }
EGL_STUB unsigned int eglSwapBuffers(void *display, void *surface) { (void)display; (void)surface; return EGL_STUB_FALSE; }
EGL_STUB unsigned int eglSwapInterval(void *display, int interval) { (void)display; (void)interval; return EGL_STUB_FALSE; }
EGL_STUB unsigned int eglWaitNative(int engine) { (void)engine; return EGL_STUB_FALSE; }
EGL_STUB unsigned int eglWaitGL(void) { return EGL_STUB_FALSE; }
EGL_STUB unsigned int eglBindAPI(unsigned int api) { (void)api; return EGL_STUB_FALSE; }
EGL_STUB unsigned int eglQueryAPI(void) { return EGL_STUB_NONE; }
EGL_STUB unsigned int eglReleaseThread(void) { return EGL_STUB_FALSE; }
EGL_STUB const char *eglQueryString(void *display, int name) { (void)display; (void)name; return NULL; }
EGL_STUB int eglGetError(void) { return EGL_STUB_NOT_INITIALIZED; }

#undef EGL_STUB
#undef EGL_STUB_FALSE
#undef EGL_STUB_NOT_INITIALIZED
#undef EGL_STUB_NONE

#endif // __SWITCH__
