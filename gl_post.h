#pragma once

#include <GLES2/gl2.h>
#include "config.h"

namespace cm3d {

class ColorMod3DPost {
public:
    ColorMod3DPost() = default;
    ~ColorMod3DPost();

    ColorMod3DPost(const ColorMod3DPost&) = delete;
    ColorMod3DPost& operator=(const ColorMod3DPost&) = delete;

    // Panggil saat EGL context siap (otomatis dipanggil dari processFrame jika belum)
    bool ensureInit();
    void release();

    // Daftarkan tekstur color + depth dari offscreen scene FBO sebelum HUD digambar
    void registerSceneFbo(GLuint colorTex, GLuint depthTex, int w, int h);
    void clearSceneFbo();

    // Jalankan 1 frame post-process. targetFbo = FBO tujuan (0 = screen backbuffer)
    bool processFrame(GLint targetFbo, int width, int height, const Config& cfg);

    // 0 = idle, 1 = luma fallback (color-only), 2 = true depth FBO (SSAO + Depth + Outline)
    int activeMode() const { return mActiveMode; }
    bool isES3() const { return mIsES3; }

private:
    struct UniformLocs {
        GLint sceneTex          = -1;
        GLint depthTex          = -1;
        GLint aoTex             = -1;
        GLint texelSize         = -1;
        GLint aoTexelSize       = -1;
        GLint pass              = -1;
        GLint hasDepth          = -1;
        GLint colorEnabled      = -1;
        GLint brightness        = -1;
        GLint contrast          = -1;
        GLint saturation        = -1;
        GLint rgbMul            = -1;
        GLint temperature       = -1;
        GLint outlineEnabled    = -1;
        GLint outlineStrength   = -1;
        GLint outlineThickness  = -1;
        GLint outlineSoftness   = -1;
        GLint aoEnabled         = -1;
        GLint aoIntensity       = -1;
        GLint aoRadius          = -1;
        GLint aoBias            = -1;
        GLint aoSamples         = -1;
        GLint pseudoAoStrength  = -1;
        GLint depthEnabled      = -1;
        GLint depthNear         = -1;
        GLint depthFar          = -1;
        GLint depthPower        = -1;
        GLint depthTest         = -1;
        GLint camNear           = -1;
        GLint camFar            = -1;
        GLint depthHazeStrength = -1;
    };

    bool compileProgram(const char* vSrc, const char* fSrc);
    void cacheUniforms();
    bool ensureTargets(int width, int height, float renderScale, bool needAoTarget);
    void drawQuad();
    void uploadCommonUniforms(const Config& cfg, int w, int h, int aoW, int aoH, bool hasDepth);

    bool   mInitialized = false;
    bool   mFailed      = false;
    bool   mIsES3       = false;
    int    mActiveMode  = 0;

    GLuint mProgram     = 0;
    GLuint mQuadVbo     = 0;
    GLuint mQuadVao     = 0;
    GLint  mAttrPos     = 0;
    GLint  mAttrUv      = 1;

    GLuint mSceneCopyTex = 0;
    int    mSceneW       = 0;
    int    mSceneH       = 0;

    GLuint mAoFbo        = 0;
    GLuint mAoTex        = 0;
    int    mAoW          = 0;
    int    mAoH          = 0;

    // External scene FBO textures (dikelola game/hook, tidak dihapus oleh class ini)
    GLuint mExtColorTex  = 0;
    GLuint mExtDepthTex  = 0;
    int    mExtW         = 0;
    int    mExtH         = 0;

    // Optional GLES 3.0 VAO function pointers (link murni GLESv2 tetap aman)
    using PfnGenVertexArrays = void(*)(GLsizei, GLuint*);
    using PfnBindVertexArray = void(*)(GLuint);
    using PfnDeleteVertexArrays = void(*)(GLsizei, const GLuint*);
    PfnGenVertexArrays    mGlGenVertexArrays    = nullptr;
    PfnBindVertexArray    mGlBindVertexArray    = nullptr;
    PfnDeleteVertexArrays mGlDeleteVertexArrays = nullptr;

    UniformLocs mU;
};

} // namespace cm3d
