/* adb shell: the phone's OpenGL ES version and extensions (no app needed) */
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <stdio.h>
int main(void) {
    EGLDisplay d = eglGetDisplay(EGL_DEFAULT_DISPLAY); EGLConfig c; EGLint n = 0;
    if (!eglInitialize(d, 0, 0)) { printf("no EGL %x\n", eglGetError()); return 1; }
    static const EGLint a[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE };
    static const EGLint p[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE }, x[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    eglChooseConfig(d, a, &c, 1, &n);
    EGLSurface s = eglCreatePbufferSurface(d, c, p); EGLContext t = eglCreateContext(d, c, EGL_NO_CONTEXT, x);
    if (!eglMakeCurrent(d, s, s, t)) { printf("no context %x\n", eglGetError()); return 1; }
    printf("%s\n%s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (int i = 0; i < n; i++) printf("%s\n", glGetStringi(GL_EXTENSIONS, i));
    GLint v; glGetIntegerv(0x88FC, &v); printf("max dual source buffers %d (gl error %x)\n", v, glGetError());
    return 0;
}
