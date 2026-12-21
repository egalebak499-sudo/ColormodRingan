#pragma once

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <sys/stat.h>

namespace cm3d {

enum class DepthMode {
    Auto = 0,          // Gunakan true depth FBO jika terdaftar, else luma fallback
    FboOnly = 1,       // Hanya render jika true depth buffer aktif
    LumaFallback = 2   // Paksa mode ringan 1-pass (pseudo-AO + outline RGB + color grading)
};

struct Config {
    // [main] - sinkron dengan ColorMod.lua & colormod.ini PC
    bool  enabled           = true;
    float brightness        = 0.01f;
    float contrast          = 1.15f;
    float saturation        = 1.33f;
    float red               = 1.24f;
    float green             = 1.06f;
    float blue              = 1.09f;
    float temperature       = 1.00f;

    bool  outline_enabled   = true;
    float outline_strength  = 0.55f;
    float outline_thickness = 1.50f;
    float outline_softness  = 0.00f;

    bool  ao_enabled        = true;
    float ao_intensity      = 2.84f;
    float ao_radius         = 1.98f;
    float ao_bias           = 0.082f;

    bool  depth_enabled     = true;
    float depth_near        = 51.8f;
    float depth_far         = 2127.0f;
    float depth_power       = 2.94f;
    bool  depth_test        = false;

    // [shader] - tuning ringan khusus Android OpenGL ES
    bool      native_enabled      = true;
    float     render_scale        = 0.50f;   // 0.5 = half-res SSAO (4x lebih ringan)
    int       ao_samples          = 6;       // 4, 6, atau 8 tap
    DepthMode depth_mode          = DepthMode::Auto;
    float     cam_near            = 0.90f;
    float     cam_far             = 2000.0f;
    float     pseudo_ao_strength  = 0.45f;
    float     depth_haze_strength = 0.12f;
    int       reload_ms           = 500;
};

namespace detail {

inline std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

inline std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

inline bool parseBoolStr(const std::string& v, bool fallback) {
    std::string l = toLower(v);
    if (l == "true" || l == "1" || l == "yes" || l == "on") return true;
    if (l == "false" || l == "0" || l == "no" || l == "off") return false;
    return fallback;
}

inline float parseFloatStr(const std::string& v, float fallback) {
    char* endp = nullptr;
    float val = std::strtof(v.c_str(), &endp);
    if (endp == v.c_str() || !std::isfinite(val)) return fallback;
    return val;
}

inline int parseIntStr(const std::string& v, int fallback) {
    char* endp = nullptr;
    long val = std::strtol(v.c_str(), &endp, 10);
    if (endp == v.c_str()) return fallback;
    return static_cast<int>(val);
}

inline float clampf(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

inline int clampi(int v, int lo, int hi) {
    return std::max(lo, std::min(hi, v));
}

inline long long nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

} // namespace detail

class ConfigManager {
public:
    void setPath(const std::string& path) {
        mCustomPath = path;
        mResolvedPath.clear();
        mLastMtime = 0;
        mLastCheckMs = 0;
    }

    const Config& get() const { return mCfg; }
    Config& mutableConfig() { return mCfg; }
    const std::string& resolvedPath() const { return mResolvedPath; }

    bool loadFromFile(const std::string& path) {
        std::ifstream f(path);
        if (!f.is_open()) return false;

        Config next = mCfg;
        std::string section = "main";
        std::string line;

        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            size_t hashPos = line.find_first_of("#;");
            if (hashPos != std::string::npos) line.resize(hashPos);
            line = detail::trim(line);
            if (line.empty()) continue;

            if (line.front() == '[' && line.back() == ']') {
                section = detail::toLower(detail::trim(line.substr(1, line.size() - 2)));
                continue;
            }

            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = detail::toLower(detail::trim(line.substr(0, eq)));
            std::string v = detail::trim(line.substr(eq + 1));

            if (section == "main") {
                if (k == "enabled")                next.enabled = detail::parseBoolStr(v, next.enabled);
                else if (k == "brightness")        next.brightness = detail::clampf(detail::parseFloatStr(v, next.brightness), -1.0f, 1.0f);
                else if (k == "contrast")          next.contrast = detail::clampf(detail::parseFloatStr(v, next.contrast), 0.0f, 3.0f);
                else if (k == "saturation")        next.saturation = detail::clampf(detail::parseFloatStr(v, next.saturation), 0.0f, 3.0f);
                else if (k == "red")               next.red = detail::clampf(detail::parseFloatStr(v, next.red), 0.0f, 2.5f);
                else if (k == "green")             next.green = detail::clampf(detail::parseFloatStr(v, next.green), 0.0f, 2.5f);
                else if (k == "blue")              next.blue = detail::clampf(detail::parseFloatStr(v, next.blue), 0.0f, 2.5f);
                else if (k == "temperature")       next.temperature = detail::clampf(detail::parseFloatStr(v, next.temperature), 0.0f, 2.5f);
                else if (k == "outline_enabled")   next.outline_enabled = detail::parseBoolStr(v, next.outline_enabled);
                else if (k == "outline_strength")  next.outline_strength = detail::clampf(detail::parseFloatStr(v, next.outline_strength), 0.0f, 2.0f);
                else if (k == "outline_thickness") next.outline_thickness = detail::clampf(detail::parseFloatStr(v, next.outline_thickness), 0.0f, 5.0f);
                else if (k == "outline_softness")  next.outline_softness = detail::clampf(detail::parseFloatStr(v, next.outline_softness), 0.0f, 5.0f);
                else if (k == "ao_enabled")        next.ao_enabled = detail::parseBoolStr(v, next.ao_enabled);
                else if (k == "ao_intensity")      next.ao_intensity = detail::clampf(detail::parseFloatStr(v, next.ao_intensity), 0.0f, 5.0f);
                else if (k == "ao_radius")         next.ao_radius = detail::clampf(detail::parseFloatStr(v, next.ao_radius), 0.25f, 6.0f);
                else if (k == "ao_bias")           next.ao_bias = detail::clampf(detail::parseFloatStr(v, next.ao_bias), 0.005f, 0.5f);
                else if (k == "depth_enabled")     next.depth_enabled = detail::parseBoolStr(v, next.depth_enabled);
                else if (k == "depth_near")        next.depth_near = detail::clampf(detail::parseFloatStr(v, next.depth_near), 0.5f, 5000.0f);
                else if (k == "depth_far")         next.depth_far = detail::clampf(detail::parseFloatStr(v, next.depth_far), 5.0f, 10000.0f);
                else if (k == "depth_power")       next.depth_power = detail::clampf(detail::parseFloatStr(v, next.depth_power), 0.1f, 8.0f);
                else if (k == "depth_test")        next.depth_test = detail::parseBoolStr(v, next.depth_test);
            } else if (section == "shader") {
                if (k == "native_enabled")         next.native_enabled = detail::parseBoolStr(v, next.native_enabled);
                else if (k == "render_scale")      next.render_scale = detail::clampf(detail::parseFloatStr(v, next.render_scale), 0.25f, 1.0f);
                else if (k == "ao_samples")        next.ao_samples = detail::clampi(detail::parseIntStr(v, next.ao_samples), 4, 8);
                else if (k == "cam_near")          next.cam_near = detail::clampf(detail::parseFloatStr(v, next.cam_near), 0.1f, 50.0f);
                else if (k == "cam_far")           next.cam_far = detail::clampf(detail::parseFloatStr(v, next.cam_far), 50.0f, 10000.0f);
                else if (k == "pseudo_ao_strength")  next.pseudo_ao_strength = detail::clampf(detail::parseFloatStr(v, next.pseudo_ao_strength), 0.0f, 1.0f);
                else if (k == "depth_haze_strength") next.depth_haze_strength = detail::clampf(detail::parseFloatStr(v, next.depth_haze_strength), 0.0f, 0.65f);
                else if (k == "reload_ms")         next.reload_ms = detail::clampi(detail::parseIntStr(v, next.reload_ms), 150, 5000);
                else if (k == "depth_mode") {
                    std::string dm = detail::toLower(v);
                    if (dm == "fbo" || dm == "fbo_only") next.depth_mode = DepthMode::FboOnly;
                    else if (dm == "luma" || dm == "luma_fallback" || dm == "fallback") next.depth_mode = DepthMode::LumaFallback;
                    else next.depth_mode = DepthMode::Auto;
                }
            }
        }

        if (next.depth_far <= next.depth_near + 1.0f) {
            next.depth_far = next.depth_near + 50.0f;
        }
        if (next.cam_far <= next.cam_near + 1.0f) {
            next.cam_far = next.cam_near + 100.0f;
        }
        mCfg = next;
        return true;
    }

    // Cek perubahan file maksimal tiap reload_ms (default 500ms) -> tanpa stutter I/O
    bool pollReload() {
        long long t = detail::nowMs();
        if (mLastCheckMs != 0 && (t - mLastCheckMs) < mCfg.reload_ms) {
            return false;
        }
        mLastCheckMs = t;

        if (mResolvedPath.empty()) {
            mResolvedPath = findExistingConfig();
        }
        if (mResolvedPath.empty()) return false;

        struct stat st{};
        if (::stat(mResolvedPath.c_str(), &st) != 0) {
            mResolvedPath.clear();
            return false;
        }
        if (st.st_mtime == mLastMtime) return false;
        mLastMtime = st.st_mtime;
        return loadFromFile(mResolvedPath);
    }

private:
    std::string findExistingConfig() const {
        if (!mCustomPath.empty()) {
            struct stat st{};
            if (::stat(mCustomPath.c_str(), &st) == 0) return mCustomPath;
        }
        static const char* kCandidates[] = {
            "/sdcard/Android/data/com.sampmobilerp.game/files/moonloader/config/colormod.ini",
            "/storage/emulated/0/Android/data/com.sampmobilerp.game/files/moonloader/config/colormod.ini",
            "/sdcard/Android/data/zan.gtasa.multiplayer/files/moonloader/config/colormod.ini",
            "/storage/emulated/0/Android/data/zan.gtasa.multiplayer/files/moonloader/config/colormod.ini",
            "/sdcard/Android/data/ru.unisamp_mobile.game/files/moonloader/config/colormod.ini",
            "/storage/emulated/0/Android/data/ru.unisamp_mobile.game/files/moonloader/config/colormod.ini",
        };
        for (const char* p : kCandidates) {
            struct stat st{};
            if (::stat(p, &st) == 0) return std::string(p);
        }
        return {};
    }

    Config      mCfg;
    std::string mCustomPath;
    std::string mResolvedPath;
    time_t      mLastMtime   = 0;
    long long   mLastCheckMs = 0;
};

} // namespace cm3d
