#pragma once

#if defined(__GNUC__) || defined(__clang__)
#define CM3D_API __attribute__((visibility("default")))
#else
#define CM3D_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

// Lifecycle
CM3D_API void cm3d_init(void);
CM3D_API void cm3d_shutdown(void);
CM3D_API void cm3d_set_config_path(const char* path);
CM3D_API void cm3d_set_enabled(int enabled);

// Registrasi texture color & depth dari hook offscreen scene FBO (opsional per versi libGTASA.so)
CM3D_API void cm3d_register_scene_fbo(unsigned int colorTex, unsigned int depthTex, int width, int height);
CM3D_API void cm3d_clear_scene_fbo(void);

// Panggil tepat sebelum HUD digambar (jika hook RwCameraEndUpdate / CHud::Draw tersedia)
CM3D_API int  cm3d_on_scene_end(int targetFbo, int width, int height);

// Panggil di dalam hook eglSwapBuffers (bekerja langsung tanpa hook FBO depth -> mode Luma-Fallback)
CM3D_API int  cm3d_on_present(void* eglDisplay, void* eglSurface);

// 0 = idle, 1 = luma fallback, 2 = true depth FBO
CM3D_API int  cm3d_get_mode(void);

#ifdef __cplusplus
}
#endif
