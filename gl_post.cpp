#include "gl_post.h"
#include "shaders.h"

#include <EGL/egl.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <dlfcn.h>

#ifdef __ANDROID__
#include <android/log.h>
#define CM3D_LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "ColorMod3D", __VA_ARGS__)
#define CM3D_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "ColorMod3D", __VA_ARGS__)
#else
#include <cstdio>
#define CM3D_LOGI(...) do { std::printf("[ColorMod3D I] " __VA_ARGS__); std::printf("\n"); } while (0)
#define CM3D_LOGE(...) do { std::printf("[ColorMod3D E] " __VA_ARGS__); std::printf("\n"); } while (0)
#endif

#ifndef GL_VERTEX_ARRAY_BINDING
#define GL_VERTEX_ARRAY_BINDING 0x85B5
#endif

namespace cm3d {

static const GLfloat kFullscreenQuad[] = {
    //  x,     y,     u,    v
    -1.0f, -1.0f,  0.0f, 0.0f,
     1.0f, -1.0f,  1.0f, 0.0f,
    -1.0f,  1.0f,  0.0f, 1.0f,
     1.0f,  1.0f,  1.0f, 1.0f,
};

static void* resolveGlProc(const char* name) {
    void* p = reinterpret_cast<void*>(eglGetProcAddress(name));
    if (!p) {
        p = dlsym(RTLD_DEFAULT, name);
    }
    return p;
}

struct GlStateGuard {
    GLint prevFbo         = 0;
    GLint prevViewport[4] = {0, 0, 0, 0};
    GLint prevProgram     = 0;
    GLint prevArrayBuf    = 0;
    GLint prevVao         = 0;
    GLint prevActiveTex   = GL_TEXTURE0;
    GLint prevTex0        = 0;
    GLint prevTex1        = 0;
    GLint prevTex2        = 0;
    GLboolean prevBlend   = GL_FALSE;
    GLboolean prevDepth   = GL_FALSE;
    GLboolean prevCull    = GL_FALSE;
    GLboolean prevScissor = GL_FALSE;
    GLboolean prevDither  = GL_FALSE;
    GLboolean prevColorMask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};

    void (*bindVaoFn)(GLuint) = nullptr;

    void capture(void (*bindVao)(GLuint)) {
        bindVaoFn = bindVao;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
        glGetIntegerv(GL_VIEWPORT, prevViewport);
        glGetIntegerv(GL_CURRENT_PROGRAM, &prevProgram);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevArrayBuf);
        if (bindVaoFn) {
            glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
        }
        glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActiveTex);

        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex0);
        glActiveTexture(GL_TEXTURE1);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex1);
        glActiveTexture(GL_TEXTURE2);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex2);

        prevBlend   = glIsEnabled(GL_BLEND);
        prevDepth   = glIsEnabled(GL_DEPTH_TEST);
        prevCull    = glIsEnabled(GL_CULL_FACE);
        prevScissor = glIsEnabled(GL_SCISSOR_TEST);
        prevDither  = glIsEnabled(GL_DITHER);
        glGetBooleanv(GL_COLOR_WRITEMASK, prevColorMask);
    }

    void restore() const {
        if (bindVaoFn) bindVaoFn(static_cast<GLuint>(prevVao));
        glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(prevArrayBuf));
        glUseProgram(static_cast<GLuint>(prevProgram));

        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex2));
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex1));
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex0));
        glActiveTexture(static_cast<GLenum>(prevActiveTex));

        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
        glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
        glColorMask(prevColorMask[0], prevColorMask[1], prevColorMask[2], prevColorMask[3]);

        if (prevBlend)   glEnable(GL_BLEND);        else glDisable(GL_BLEND);
        if (prevDepth)   glEnable(GL_DEPTH_TEST);   else glDisable(GL_DEPTH_TEST);
        if (prevCull)    glEnable(GL_CULL_FACE);    else glDisable(GL_CULL_FACE);
        if (prevScissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
        if (prevDither)  glEnable(GL_DITHER);       else glDisable(GL_DITHER);
    }
};

static GLuint compileShaderStage(GLenum type, const char* src, const char* tag) {
    GLuint sh = glCreateShader(type);
    if (!sh) return 0;
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char logBuf[1024] = {0};
        GLsizei len = 0;
        glGetShaderInfoLog(sh, sizeof(logBuf) - 1, &len, logBuf);
        CM3D_LOGE("Shader %s compile error: %s", tag, logBuf);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

ColorMod3DPost::~ColorMod3DPost() {
    release();
}

void ColorMod3DPost::release() {
    if (mProgram)      { glDeleteProgram(mProgram); mProgram = 0; }
    if (mQuadVbo)      { glDeleteBuffers(1, &mQuadVbo); mQuadVbo = 0; }
    if (mQuadVao && mGlDeleteVertexArrays) {
        mGlDeleteVertexArrays(1, &mQuadVao);
        mQuadVao = 0;
    }
    if (mSceneCopyTex) { glDeleteTextures(1, &mSceneCopyTex); mSceneCopyTex = 0; }
    if (mAoTex)        { glDeleteTextures(1, &mAoTex); mAoTex = 0; }
    if (mAoFbo)        { glDeleteFramebuffers(1, &mAoFbo); mAoFbo = 0; }
    mSceneW = mSceneH = mAoW = mAoH = 0;
    mInitialized = false;
    mActiveMode = 0;
}

bool ColorMod3DPost::compileProgram(const char* vSrc, const char* fSrc) {
    GLuint vs = compileShaderStage(GL_VERTEX_SHADER, vSrc, mIsES3 ? "VS3" : "VS2");
    GLuint fs = compileShaderStage(GL_FRAGMENT_SHADER, fSrc, mIsES3 ? "FS3" : "FS2");
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }

    GLuint prog = glCreateProgram();
    if (!prog) {
        glDeleteShader(vs);
        glDeleteShader(fs);
        return false;
    }
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "aPos");
    glBindAttribLocation(prog, 1, "aUv");
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked) {
        char logBuf[1024] = {0};
        GLsizei len = 0;
        glGetProgramInfoLog(prog, sizeof(logBuf) - 1, &len, logBuf);
        CM3D_LOGE("Program link error: %s", logBuf);
        glDeleteProgram(prog);
        return false;
    }

    mProgram = prog;
    mAttrPos = 0;
    mAttrUv  = 1;
    cacheUniforms();
    return true;
}

void ColorMod3DPost::cacheUniforms() {
    mU.sceneTex          = glGetUniformLocation(mProgram, "uSceneTex");
    mU.depthTex          = glGetUniformLocation(mProgram, "uDepthTex");
    mU.aoTex             = glGetUniformLocation(mProgram, "uAoTex");
    mU.texelSize         = glGetUniformLocation(mProgram, "uTexelSize");
    mU.aoTexelSize       = glGetUniformLocation(mProgram, "uAoTexelSize");
    mU.pass              = glGetUniformLocation(mProgram, "uPass");
    mU.hasDepth          = glGetUniformLocation(mProgram, "uHasDepth");
    mU.colorEnabled      = glGetUniformLocation(mProgram, "uColorEnabled");
    mU.brightness        = glGetUniformLocation(mProgram, "uBrightness");
    mU.contrast          = glGetUniformLocation(mProgram, "uContrast");
    mU.saturation        = glGetUniformLocation(mProgram, "uSaturation");
    mU.rgbMul            = glGetUniformLocation(mProgram, "uRgbMul");
    mU.temperature       = glGetUniformLocation(mProgram, "uTemperature");
    mU.outlineEnabled    = glGetUniformLocation(mProgram, "uOutlineEnabled");
    mU.outlineStrength   = glGetUniformLocation(mProgram, "uOutlineStrength");
    mU.outlineThickness  = glGetUniformLocation(mProgram, "uOutlineThickness");
    mU.outlineSoftness   = glGetUniformLocation(mProgram, "uOutlineSoftness");
    mU.aoEnabled         = glGetUniformLocation(mProgram, "uAoEnabled");
    mU.aoIntensity       = glGetUniformLocation(mProgram, "uAoIntensity");
    mU.aoRadius          = glGetUniformLocation(mProgram, "uAoRadius");
    mU.aoBias            = glGetUniformLocation(mProgram, "uAoBias");
    mU.aoSamples         = glGetUniformLocation(mProgram, "uAoSamples");
    mU.pseudoAoStrength  = glGetUniformLocation(mProgram, "uPseudoAoStrength");
    mU.depthEnabled      = glGetUniformLocation(mProgram, "uDepthEnabled");
    mU.depthNear         = glGetUniformLocation(mProgram, "uDepthNear");
    mU.depthFar          = glGetUniformLocation(mProgram, "uDepthFar");
    mU.depthPower        = glGetUniformLocation(mProgram, "uDepthPower");
    mU.depthTest         = glGetUniformLocation(mProgram, "uDepthTest");
    mU.camNear           = glGetUniformLocation(mProgram, "uCamNear");
    mU.camFar            = glGetUniformLocation(mProgram, "uCamFar");
    mU.depthHazeStrength = glGetUniformLocation(mProgram, "uDepthHazeStrength");
}

bool ColorMod3DPost::ensureInit() {
    if (mInitialized) return true;
    if (mFailed) return false;

    const char* ver = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    mIsES3 = (ver != nullptr && std::strstr(ver, "OpenGL ES 3.") != nullptr);

    if (mIsES3) {
        mGlGenVertexArrays    = reinterpret_cast<PfnGenVertexArrays>(resolveGlProc("glGenVertexArrays"));
        mGlBindVertexArray    = reinterpret_cast<PfnBindVertexArray>(resolveGlProc("glBindVertexArray"));
        mGlDeleteVertexArrays = reinterpret_cast<PfnDeleteVertexArrays>(resolveGlProc("glDeleteVertexArrays"));
    }

    bool ok = false;
    if (mIsES3) {
        ok = compileProgram(kVertES3, kFragES3);
        if (!ok) {
            CM3D_LOGI("ES 3.0 shader gagal, fallback ke ES 2.0");
            mIsES3 = false;
        }
    }
    if (!ok) {
        ok = compileProgram(kVertES2, kFragES2);
    }
    if (!ok) {
        mFailed = true;
        return false;
    }

    glGenBuffers(1, &mQuadVbo);
    glBindBuffer(GL_ARRAY_BUFFER, mQuadVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kFullscreenQuad), kFullscreenQuad, GL_STATIC_DRAW);

    if (mIsES3 && mGlGenVertexArrays && mGlBindVertexArray) {
        GLint prevVao = 0;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
        mGlGenVertexArrays(1, &mQuadVao);
        mGlBindVertexArray(mQuadVao);
        glBindBuffer(GL_ARRAY_BUFFER, mQuadVbo);
        glEnableVertexAttribArray(static_cast<GLuint>(mAttrPos));
        glVertexAttribPointer(static_cast<GLuint>(mAttrPos), 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), reinterpret_cast<void*>(0));
        glEnableVertexAttribArray(static_cast<GLuint>(mAttrUv));
        glVertexAttribPointer(static_cast<GLuint>(mAttrUv), 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), reinterpret_cast<void*>(2 * sizeof(GLfloat)));
        mGlBindVertexArray(static_cast<GLuint>(prevVao));
    }

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    mInitialized = true;
    CM3D_LOGI("Initialized OK (GL: %s, using ES%d shader)", ver ? ver : "unknown", mIsES3 ? 3 : 2);
    return true;
}

void ColorMod3DPost::registerSceneFbo(GLuint colorTex, GLuint depthTex, int w, int h) {
    mExtColorTex = colorTex;
    mExtDepthTex = depthTex;
    mExtW = w;
    mExtH = h;
}

void ColorMod3DPost::clearSceneFbo() {
    mExtColorTex = 0;
    mExtDepthTex = 0;
    mExtW = 0;
    mExtH = 0;
}

bool ColorMod3DPost::ensureTargets(int width, int height, float renderScale, bool needAoTarget) {
    if (width <= 0 || height <= 0) return false;

    if (!mSceneCopyTex || mSceneW != width || mSceneH != height) {
        if (!mSceneCopyTex) glGenTextures(1, &mSceneCopyTex);
        glBindTexture(GL_TEXTURE_2D, mSceneCopyTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        mSceneW = width;
        mSceneH = height;
    }

    if (needAoTarget) {
        float sc = std::max(0.25f, std::min(1.0f, renderScale));
        int aw = std::max(64, static_cast<int>(width * sc));
        int ah = std::max(64, static_cast<int>(height * sc));
        if (!mAoFbo || !mAoTex || mAoW != aw || mAoH != ah) {
            if (!mAoTex) glGenTextures(1, &mAoTex);
            glBindTexture(GL_TEXTURE_2D, mAoTex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, aw, ah, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

            if (!mAoFbo) glGenFramebuffers(1, &mAoFbo);
            glBindFramebuffer(GL_FRAMEBUFFER, mAoFbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mAoTex, 0);
            GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            if (st != GL_FRAMEBUFFER_COMPLETE) {
                CM3D_LOGE("AO FBO incomplete: 0x%x", st);
                return false;
            }
            mAoW = aw;
            mAoH = ah;
        }
    }
    return true;
}

void ColorMod3DPost::drawQuad() {
    if (mQuadVao && mGlBindVertexArray) {
        mGlBindVertexArray(mQuadVao);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    } else {
        glBindBuffer(GL_ARRAY_BUFFER, mQuadVbo);
        glEnableVertexAttribArray(static_cast<GLuint>(mAttrPos));
        glVertexAttribPointer(static_cast<GLuint>(mAttrPos), 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), reinterpret_cast<void*>(0));
        glEnableVertexAttribArray(static_cast<GLuint>(mAttrUv));
        glVertexAttribPointer(static_cast<GLuint>(mAttrUv), 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), reinterpret_cast<void*>(2 * sizeof(GLfloat)));
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glDisableVertexAttribArray(static_cast<GLuint>(mAttrPos));
        glDisableVertexAttribArray(static_cast<GLuint>(mAttrUv));
    }
}

void ColorMod3DPost::uploadCommonUniforms(const Config& cfg, int w, int h, int aoW, int aoH, bool hasDepth) {
    glUniform1i(mU.sceneTex, 0);
    glUniform1i(mU.depthTex, 1);
    glUniform1i(mU.aoTex, 2);

    glUniform2f(mU.texelSize, 1.0f / static_cast<float>(std::max(1, w)), 1.0f / static_cast<float>(std::max(1, h)));
    glUniform2f(mU.aoTexelSize, 1.0f / static_cast<float>(std::max(1, aoW)), 1.0f / static_cast<float>(std::max(1, aoH)));
    glUniform1f(mU.hasDepth, hasDepth ? 1.0f : 0.0f);

    glUniform1f(mU.colorEnabled, cfg.enabled ? 1.0f : 0.0f);
    glUniform1f(mU.brightness, cfg.brightness);
    glUniform1f(mU.contrast, cfg.contrast);
    glUniform1f(mU.saturation, cfg.saturation);
    glUniform3f(mU.rgbMul, cfg.red, cfg.green, cfg.blue);
    glUniform1f(mU.temperature, cfg.temperature);

    glUniform1f(mU.outlineEnabled, cfg.outline_enabled ? 1.0f : 0.0f);
    glUniform1f(mU.outlineStrength, cfg.outline_strength);
    glUniform1f(mU.outlineThickness, cfg.outline_thickness);
    glUniform1f(mU.outlineSoftness, cfg.outline_softness);

    glUniform1f(mU.aoEnabled, cfg.ao_enabled ? 1.0f : 0.0f);
    glUniform1f(mU.aoIntensity, cfg.ao_intensity);
    glUniform1f(mU.aoRadius, cfg.ao_radius);
    glUniform1f(mU.aoBias, cfg.ao_bias);
    glUniform1i(mU.aoSamples, cfg.ao_samples);
    glUniform1f(mU.pseudoAoStrength, cfg.pseudo_ao_strength);

    glUniform1f(mU.depthEnabled, cfg.depth_enabled ? 1.0f : 0.0f);
    glUniform1f(mU.depthNear, cfg.depth_near);
    glUniform1f(mU.depthFar, cfg.depth_far);
    glUniform1f(mU.depthPower, cfg.depth_power);
    glUniform1f(mU.depthTest, cfg.depth_test ? 1.0f : 0.0f);
    glUniform1f(mU.camNear, cfg.cam_near);
    glUniform1f(mU.camFar, cfg.cam_far);
    glUniform1f(mU.depthHazeStrength, cfg.depth_haze_strength);
}

bool ColorMod3DPost::processFrame(GLint targetFbo, int width, int height, const Config& cfg) {
    if (!cfg.native_enabled) return false;
    if (!cfg.enabled && !cfg.outline_enabled && !cfg.ao_enabled && !cfg.depth_enabled && !cfg.depth_test) {
        return false;
    }
    if (width <= 0 || height <= 0) return false;
    if (!ensureInit()) return false;

    bool hasExtDepth = (mExtDepthTex != 0 && mExtW > 0 && mExtH > 0);
    bool useDepth = false;
    if (cfg.depth_mode == DepthMode::Auto) {
        useDepth = hasExtDepth;
    } else if (cfg.depth_mode == DepthMode::FboOnly) {
        if (!hasExtDepth) return false;
        useDepth = true;
    } else {
        useDepth = false;
    }

    GlStateGuard guard;
    guard.capture(mGlBindVertexArray);

    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DITHER);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    if (!ensureTargets(width, height, cfg.render_scale, useDepth)) {
        guard.restore();
        return false;
    }

    GLuint srcColorTex = mSceneCopyTex;
    if (useDepth && mExtColorTex != 0 && mExtW == width && mExtH == height) {
        srcColorTex = mExtColorTex;
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(targetFbo));
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, mSceneCopyTex);
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, width, height);
    }

    glUseProgram(mProgram);
    uploadCommonUniforms(cfg, width, height, useDepth ? mAoW : width, useDepth ? mAoH : height, useDepth);

    // Pass 0: Half-res SSAO + Depth linearize (hanya saat True Depth FBO aktif)
    if (useDepth) {
        glBindFramebuffer(GL_FRAMEBUFFER, mAoFbo);
        glViewport(0, 0, mAoW, mAoH);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, mExtDepthTex);
        glUniform1i(mU.pass, 0);
        drawQuad();
        mActiveMode = 2;
    } else {
        mActiveMode = 1;
    }

    // Pass 1: Full-res Composite ke targetFbo
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(targetFbo));
    glViewport(0, 0, width, height);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, srcColorTex);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, useDepth ? mExtDepthTex : srcColorTex);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, useDepth ? mAoTex : srcColorTex);
    glUniform1i(mU.pass, 1);
    drawQuad();

    guard.restore();
    return true;
}

} // namespace cm3d
