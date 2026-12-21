#include "hook_bridge.h"
#include "config.h"
#include "gl_post.h"

#include <EGL/egl.h>
#include <jni.h>
#include <mutex>

#ifdef __ANDROID__
#include <android/log.h>
#define CM3D_LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "ColorMod3D", __VA_ARGS__)
#else
#include <cstdio>
#define CM3D_LOGI(...) do { std::printf("[ColorMod3D] " __VA_ARGS__); std::printf("\n"); } while (0)
#endif

// Opsional: aktifkan -DCM3D_USE_DOBBY=1 + libdobby.a saat build untuk auto-hook eglSwapBuffers
#ifdef CM3D_USE_DOBBY
#include <dobby.h>
#endif

namespace {

std::mutex           gMutex;
cm3d::ConfigManager  gConfigMgr;
cm3d::ColorMod3DPost gPost;
bool                 gInited       = false;
bool                 gRanBeforeHud = false;

#ifdef CM3D_USE_DOBBY
using PfnEglSwapBuffers = EGLBoolean(*)(EGLDisplay, EGLSurface);
PfnEglSwapBuffers gOrigEglSwapBuffers = nullptr;

EGLBoolean hooked_eglSwapBuffers(EGLDisplay dpy, EGLSurface surf) {
    cm3d_on_present(dpy, surf);
    return gOrigEglSwapBuffers(dpy, surf);
}
#endif

} // namespace

extern "C" CM3D_API void cm3d_init(void) {
    std::lock_guard<std::mutex> lock(gMutex);
    if (gInited) return;
    gInited = true;
    gConfigMgr.pollReload();
    CM3D_LOGI("ColorMod3D Lite v1.0 siap (config: %s)",
              gConfigMgr.resolvedPath().empty() ? "belum ditemukan, pakai default" : gConfigMgr.resolvedPath().c_str());

#ifdef CM3D_USE_DOBBY
    void* sym = reinterpret_cast<void*>(eglGetProcAddress("eglSwapBuffers"));
    if (!sym) sym = reinterpret_cast<void*>(&eglSwapBuffers);
    if (sym) {
        int rc = DobbyHook(sym,
                           reinterpret_cast<void*>(&hooked_eglSwapBuffers),
                           reinterpret_cast<void**>(&gOrigEglSwapBuffers));
        CM3D_LOGI("Dobby eglSwapBuffers hook rc=%d", rc);
    }
#else
    CM3D_LOGI("Mode proxy C ABI aktif (sambungkan cm3d_on_present dari hook eglSwapBuffers atau build dengan -DCM3D_USE_DOBBY=1).");
#endif
}

extern "C" CM3D_API void cm3d_shutdown(void) {
    std::lock_guard<std::mutex> lock(gMutex);
    gPost.release();
    gInited = false;
    gRanBeforeHud = false;
}

extern "C" CM3D_API void cm3d_set_config_path(const char* path) {
    if (!path) return;
    std::lock_guard<std::mutex> lock(gMutex);
    gConfigMgr.setPath(path);
    gConfigMgr.pollReload();
}

extern "C" CM3D_API void cm3d_set_enabled(int enabled) {
    std::lock_guard<std::mutex> lock(gMutex);
    gConfigMgr.mutableConfig().native_enabled = (enabled != 0);
}

extern "C" CM3D_API void cm3d_register_scene_fbo(unsigned int colorTex, unsigned int depthTex, int width, int height) {
    std::lock_guard<std::mutex> lock(gMutex);
    gPost.registerSceneFbo(static_cast<GLuint>(colorTex), static_cast<GLuint>(depthTex), width, height);
}

extern "C" CM3D_API void cm3d_clear_scene_fbo(void) {
    std::lock_guard<std::mutex> lock(gMutex);
    gPost.clearSceneFbo();
}

extern "C" CM3D_API int cm3d_on_scene_end(int targetFbo, int width, int height) {
    std::lock_guard<std::mutex> lock(gMutex);
    if (!gInited) gInited = true;
    gConfigMgr.pollReload();
    bool drew = gPost.processFrame(targetFbo, width, height, gConfigMgr.get());
    if (drew) gRanBeforeHud = true;
    return drew ? 1 : 0;
}

extern "C" CM3D_API int cm3d_on_present(void* eglDisplay, void* eglSurface) {
    std::lock_guard<std::mutex> lock(gMutex);
    if (!gInited) gInited = true;

    // Jika sudah diproses sebelum HUD pada frame ini, jangan double-process
    if (gRanBeforeHud) {
        gRanBeforeHud = false;
        return 1;
    }

    gConfigMgr.pollReload();

    EGLDisplay dpy  = static_cast<EGLDisplay>(eglDisplay);
    EGLSurface surf = static_cast<EGLSurface>(eglSurface);
    if (dpy == EGL_NO_DISPLAY || surf == EGL_NO_SURFACE) return 0;

    EGLint w = 0, h = 0;
    if (!eglQuerySurface(dpy, surf, EGL_WIDTH, &w) || !eglQuerySurface(dpy, surf, EGL_HEIGHT, &h)) {
        return 0;
    }
    if (w <= 0 || h <= 0) return 0;

    return gPost.processFrame(0, static_cast<int>(w), static_cast<int>(h), gConfigMgr.get()) ? 1 : 0;
}

extern "C" CM3D_API int cm3d_get_mode(void) {
    std::lock_guard<std::mutex> lock(gMutex);
    return gPost.activeMode();
}

__attribute__((constructor))
static void cm3d_auto_ctor() {
    cm3d_init();
}

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM*, void*) {
    cm3d_init();
    return JNI_VERSION_1_6;
}
