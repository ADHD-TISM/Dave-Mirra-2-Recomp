/* dxpresent.c: OpenGL pictures presented by a DXGI flip-model swap chain (FreeSync / G-Sync) */
#pragma once
int dxp_init(HWND wnd);          /* GL context current; 0: not available, keep SwapBuffers */
int dxp_on(void);
unsigned dxp_begin(int w, int h);   /* the FBO to draw this frame's window picture into; 0: the default framebuffer */
int dxp_present(int interval);   /* instead of SwapBuffers; 1 if a picture was presented */
