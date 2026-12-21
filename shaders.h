#pragma once

namespace cm3d {

static const char* kVertES3 = R"GLSL(#version 300 es
precision highp float;

layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;

out vec2 vUv;

void main() {
    vUv = aUv;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)GLSL";
static const char* kFragES3 = R"GLSL(#version 300 es
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform sampler2D uSceneTex;
uniform sampler2D uDepthTex;
uniform sampler2D uAoTex;

uniform vec2  uTexelSize;     // 1.0 / sceneSize
uniform vec2  uAoTexelSize;   // 1.0 / aoSize
uniform int   uPass;          // 0 = half-res SSAO, 1 = full-res composite
uniform float uHasDepth;      // 1.0 = true depth buffer, 0.0 = luma fallback

// Color grading ([main])
uniform float uColorEnabled;
uniform float uBrightness;
uniform float uContrast;
uniform float uSaturation;
uniform vec3  uRgbMul;
uniform float uTemperature;

// Outline ([main])
uniform float uOutlineEnabled;
uniform float uOutlineStrength;
uniform float uOutlineThickness;
uniform float uOutlineSoftness;

// SSAO ([main] + [shader])
uniform float uAoEnabled;
uniform float uAoIntensity;
uniform float uAoRadius;
uniform float uAoBias;
uniform int   uAoSamples;     // 4, 6, or 8
uniform float uPseudoAoStrength;

// Depth ([main] + [shader])
uniform float uDepthEnabled;
uniform float uDepthNear;
uniform float uDepthFar;
uniform float uDepthPower;
uniform float uDepthTest;
uniform float uCamNear;
uniform float uCamFar;
uniform float uDepthHazeStrength;

float luma(vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

float linearizeDepth(float z01) {
    float zn = max(uCamNear, 0.05);
    float zf = max(uCamFar, zn + 1.0);
    float zNdc = z01 * 2.0 - 1.0;
    float denom = max(zf + zn - zNdc * (zf - zn), 0.0001);
    return (2.0 * zn * zf) / denom;
}

float normDepth(float linD) {
    float span = max(uDepthFar - uDepthNear, 1.0);
    float t = clamp((linD - uDepthNear) / span, 0.0, 1.0);
    return (t > 0.0001) ? pow(t, max(uDepthPower, 0.1)) : 0.0;
}

// Interleaved gradient noise (tanpa noise texture tambahan)
float ignNoise(vec2 p) {
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

// Pass 0: Lightweight Half-Res SSAO (4/6/8-tap golden-angle spiral)
void runAoPass() {
    float rawC = texture(uDepthTex, vUv).r;
    float dC = linearizeDepth(rawC);
    float dVis = normDepth(dC);

    // Skip sky/far background untuk hemat & hindari halo gelap di langit
    if (rawC >= 0.999 || uAoEnabled < 0.5) {
        fragColor = vec4(1.0, dVis, rawC, 1.0);
        return;
    }

    // Screen-space depth gradient untuk mengurangi self-shadow acne di bidang miring
    float slope = clamp(length(vec2(dFdx(dC), dFdy(dC))), 0.0, 4.0);
    float rot = ignNoise(gl_FragCoord.xy) * 6.2831853;
    float baseAngle = 2.39996323; // golden angle
    float distScale = clamp(18.0 / max(dC, 1.5), 0.35, 2.8);
    vec2 radiusUv = uTexelSize * (clamp(uAoRadius, 0.25, 6.0) * 5.0 * distScale);
    float biasDyn = max(uAoBias, 0.005) * (0.6 + slope * 0.8 + dC * 0.015);
    float rangeMax = max(uAoRadius * 2.4, 1.0);

    float occ = 0.0;
    float totalW = 0.0;
    int maxTaps = clamp(uAoSamples, 4, 8);
    for (int i = 0; i < 8; i++) {
        if (i >= maxTaps) break;
        float fi = float(i) + 0.5;
        float frac = fi / float(maxTaps);
        float ang = rot + fi * baseAngle;
        vec2 uvS = clamp(vUv + vec2(cos(ang), sin(ang)) * radiusUv * sqrt(frac), vec2(0.001), vec2(0.999));

        float dS = linearizeDepth(texture(uDepthTex, uvS).r);
        float diff = dC - dS;
        float rangeCheck = smoothstep(rangeMax, 0.0, abs(diff));
        float hit = step(biasDyn, diff) * (1.0 - smoothstep(biasDyn, rangeMax, diff) * 0.35);
        occ += hit * rangeCheck;
        totalW += 1.0;
    }

    float occNorm = (totalW > 0.0) ? (occ / totalW) : 0.0;
    // Diskalakan agar cocok dengan default colormod.ini (ao_intensity=2.84) tanpa hitam pekat
    float strength = clamp(uAoIntensity * 0.32, 0.0, 1.2);
    float ao = clamp(1.0 - occNorm * strength, 0.22, 1.0);

    fragColor = vec4(ao, dVis, rawC, 1.0);
}

// Pass 1: Full-Res Composite (AO bilateral blur + Depth + Outline + Color Grading)
void runCompositePass() {
    vec4 src = texture(uSceneTex, vUv);
    vec3 col = src.rgb;

    float tsMul = max(uOutlineThickness + 1.0, 0.5);
    vec2 ts = uTexelSize * tsMul;

    if (uHasDepth > 0.5) {
        vec4 centerInfo = texture(uAoTex, vUv);
        float centerRawD = centerInfo.b;
        float dVis = centerInfo.g;

        // Mode debug grayscale Depth Test
        if (uDepthTest > 0.5) {
            float grayD = clamp(1.0 - dVis, 0.0, 1.0);
            fragColor = vec4(vec3(grayD), src.a);
            return;
        }

        // 1) Lightweight 4-tap depth-aware bilateral AO blur
        if (uAoEnabled > 0.5 && centerRawD < 0.999) {
            vec2 aTs = uAoTexelSize * 1.25;
            vec2 o0 = texture(uAoTex, vUv + vec2(-aTs.x, 0.0)).rg;
            vec2 o1 = texture(uAoTex, vUv + vec2( aTs.x, 0.0)).rg;
            vec2 o2 = texture(uAoTex, vUv + vec2(0.0, -aTs.y)).rg;
            vec2 o3 = texture(uAoTex, vUv + vec2(0.0,  aTs.y)).rg;

            float wC = 2.0;
            float w0 = exp(-abs(o0.g - dVis) * 28.0);
            float w1 = exp(-abs(o1.g - dVis) * 28.0);
            float w2 = exp(-abs(o2.g - dVis) * 28.0);
            float w3 = exp(-abs(o3.g - dVis) * 28.0);
            float ao = (centerInfo.r * wC + o0.r * w0 + o1.r * w1 + o2.r * w2 + o3.r * w3)
                     / max(wC + w0 + w1 + w2 + w3, 0.001);

            ao = mix(ao, 1.0, smoothstep(0.55, 0.95, dVis) * 0.65);
            col *= ao;
        }

        // 2) Hybrid Depth + Luma 4-tap Cross Sobel Outline
        if (uOutlineEnabled > 0.5 && uOutlineStrength > 0.001) {
            vec3 cL = texture(uSceneTex, vUv + vec2(-ts.x, 0.0)).rgb;
            vec3 cR = texture(uSceneTex, vUv + vec2( ts.x, 0.0)).rgb;
            vec3 cD = texture(uSceneTex, vUv + vec2(0.0, -ts.y)).rgb;
            vec3 cU = texture(uSceneTex, vUv + vec2(0.0,  ts.y)).rgb;

            float dL = linearizeDepth(texture(uDepthTex, vUv + vec2(-ts.x, 0.0)).r);
            float dR = linearizeDepth(texture(uDepthTex, vUv + vec2( ts.x, 0.0)).r);
            float dD = linearizeDepth(texture(uDepthTex, vUv + vec2(0.0, -ts.y)).r);
            float dU = linearizeDepth(texture(uDepthTex, vUv + vec2(0.0,  ts.y)).r);

            float dCenter = max(linearizeDepth(centerRawD), 1.0);
            float depthEdge = (abs(dL - dR) + abs(dD - dU)) / (dCenter * 0.14 + 0.8);
            float colorEdge = (dot(abs(cL - cR), vec3(0.333)) + dot(abs(cD - cU), vec3(0.333))) * 0.85;

            float edge = clamp(depthEdge * 0.72 + colorEdge * 0.45, 0.0, 1.0);
            edge = (edge > 0.0001) ? pow(edge, max(uOutlineSoftness + 1.0, 0.25)) : 0.0;

            vec2 distToEdge = min(vUv, 1.0 - vUv);
            float edgeFade = smoothstep(0.0, 0.05, min(distToEdge.x, distToEdge.y));
            float outlineAlpha = clamp(edge * edgeFade * uOutlineStrength, 0.0, 0.92);
            col = mix(col, vec3(0.0), outlineAlpha);
        }

        // 3) Subtle Atmospheric Depth Separation
        if (uDepthEnabled > 0.5 && uDepthHazeStrength > 0.001 && centerRawD < 0.999) {
            float haze = dVis * clamp(uDepthHazeStrength, 0.0, 0.65);
            float g = luma(col);
            vec3 hazeTint = mix(vec3(g), vec3(0.72, 0.79, 0.88), 0.35);
            col = mix(col, hazeTint, haze);
        }
    } else {
        // Fallback Luma-Only (tanpa Z-buffer): Pseudo-AO lokal + Outline RGB 4-tap
        vec3 cL = texture(uSceneTex, vUv + vec2(-ts.x, 0.0)).rgb;
        vec3 cR = texture(uSceneTex, vUv + vec2( ts.x, 0.0)).rgb;
        vec3 cD = texture(uSceneTex, vUv + vec2(0.0, -ts.y)).rgb;
        vec3 cU = texture(uSceneTex, vUv + vec2(0.0,  ts.y)).rgb;

        if (uAoEnabled > 0.5 && uPseudoAoStrength > 0.001) {
            vec2 rUv = uTexelSize * clamp(uAoRadius, 0.5, 5.0) * 3.5;
            float lC = luma(col);
            float lAvg = (
                luma(texture(uSceneTex, vUv + vec2(-rUv.x, -rUv.y)).rgb) +
                luma(texture(uSceneTex, vUv + vec2( rUv.x, -rUv.y)).rgb) +
                luma(texture(uSceneTex, vUv + vec2(-rUv.x,  rUv.y)).rgb) +
                luma(texture(uSceneTex, vUv + vec2( rUv.x,  rUv.y)).rgb)
            ) * 0.25;
            float crease = clamp((lAvg - lC) * 2.2, 0.0, 1.0);
            float pStrength = clamp(uAoIntensity * 0.16 * uPseudoAoStrength, 0.0, 0.55);
            col *= (1.0 - crease * pStrength);
        }

        if (uOutlineEnabled > 0.5 && uOutlineStrength > 0.001) {
            float diff = dot(abs(cL - cR), vec3(1.0)) + dot(abs(cD - cU), vec3(1.0));
            float edge = clamp(diff * 0.30, 0.0, 1.0);
            edge = (edge > 0.0001) ? pow(edge, max(uOutlineSoftness + 1.0, 0.25)) : 0.0;
            vec2 distToEdge = min(vUv, 1.0 - vUv);
            float edgeFade = smoothstep(0.0, 0.06, min(distToEdge.x, distToEdge.y));
            float outlineAlpha = clamp(edge * edgeFade * uOutlineStrength, 0.0, 0.90);
            col = mix(col, vec3(0.0), outlineAlpha);
        }
    }

    // 4) Full Per-Pixel Color Grading (fix bug temperature di shader PC lama)
    if (uColorEnabled > 0.5) {
        col += vec3(uBrightness);
        col = (col - 0.5) * uContrast + 0.5;
        float gray = luma(col);
        col = mix(vec3(gray), col, uSaturation);
        col *= uRgbMul;
        float tempShift = (uTemperature - 1.0) * 0.15;
        col.r += tempShift;
        col.b -= tempShift;
        col = clamp(col, 0.0, 1.0);
    }

    fragColor = vec4(col, src.a);
}

void main() {
    if (uPass == 0) {
        runAoPass();
    } else {
        runCompositePass();
    }
}
)GLSL";
static const char* kVertES2 = R"GLSL(attribute vec2 aPos;
attribute vec2 aUv;

varying vec2 vUv;

void main() {
    vUv = aUv;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)GLSL";
static const char* kFragES2 = R"GLSL(precision mediump float;

varying vec2 vUv;

uniform sampler2D uSceneTex;
uniform sampler2D uDepthTex;
uniform sampler2D uAoTex;

uniform vec2  uTexelSize;
uniform vec2  uAoTexelSize;
uniform int   uPass;
uniform float uHasDepth;

uniform float uColorEnabled;
uniform float uBrightness;
uniform float uContrast;
uniform float uSaturation;
uniform vec3  uRgbMul;
uniform float uTemperature;

uniform float uOutlineEnabled;
uniform float uOutlineStrength;
uniform float uOutlineThickness;
uniform float uOutlineSoftness;

uniform float uAoEnabled;
uniform float uAoIntensity;
uniform float uAoRadius;
uniform float uAoBias;
uniform int   uAoSamples;
uniform float uPseudoAoStrength;

uniform float uDepthEnabled;
uniform float uDepthNear;
uniform float uDepthFar;
uniform float uDepthPower;
uniform float uDepthTest;
uniform float uCamNear;
uniform float uCamFar;
uniform float uDepthHazeStrength;

float luma(vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

float linearizeDepth(float z01) {
    float zn = max(uCamNear, 0.05);
    float zf = max(uCamFar, zn + 1.0);
    float zNdc = z01 * 2.0 - 1.0;
    float denom = max(zf + zn - zNdc * (zf - zn), 0.0001);
    return (2.0 * zn * zf) / denom;
}

float normDepth(float linD) {
    float span = max(uDepthFar - uDepthNear, 1.0);
    float t = clamp((linD - uDepthNear) / span, 0.0, 1.0);
    return (t > 0.0001) ? pow(t, max(uDepthPower, 0.1)) : 0.0;
}

float ignNoise(vec2 p) {
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void runAoPass() {
    float rawC = texture2D(uDepthTex, vUv).r;
    float dC = linearizeDepth(rawC);
    float dVis = normDepth(dC);

    if (rawC >= 0.999 || uAoEnabled < 0.5) {
        gl_FragColor = vec4(1.0, dVis, rawC, 1.0);
        return;
    }

    float gx = linearizeDepth(texture2D(uDepthTex, vUv + vec2(uTexelSize.x, 0.0)).r) - dC;
    float gy = linearizeDepth(texture2D(uDepthTex, vUv + vec2(0.0, uTexelSize.y)).r) - dC;
    float slope = clamp(length(vec2(gx, gy)), 0.0, 4.0);

    float rot = ignNoise(gl_FragCoord.xy) * 6.2831853;
    float baseAngle = 2.39996323;
    float distScale = clamp(18.0 / max(dC, 1.5), 0.35, 2.8);
    vec2 radiusUv = uTexelSize * (clamp(uAoRadius, 0.25, 6.0) * 5.0 * distScale);
    float biasDyn = max(uAoBias, 0.005) * (0.6 + slope * 0.8 + dC * 0.015);
    float rangeMax = max(uAoRadius * 2.4, 1.0);

    float occ = 0.0;
    float totalW = 0.0;
    float maxTapsF = float(uAoSamples);
    if (maxTapsF < 4.0) maxTapsF = 4.0;
    if (maxTapsF > 8.0) maxTapsF = 8.0;

    // Constant-bound loop tanpa dynamic break terhadap uniform (kompatibel ES 1.00 ketat)
    for (int i = 0; i < 8; i++) {
        float fi = float(i) + 0.5;
        if (fi <= maxTapsF) {
            float frac = fi / maxTapsF;
            float ang = rot + fi * baseAngle;
            vec2 uvS = clamp(vUv + vec2(cos(ang), sin(ang)) * radiusUv * sqrt(frac), vec2(0.001), vec2(0.999));

            float dS = linearizeDepth(texture2D(uDepthTex, uvS).r);
            float diff = dC - dS;
            float rangeCheck = smoothstep(rangeMax, 0.0, abs(diff));
            float hit = step(biasDyn, diff) * (1.0 - smoothstep(biasDyn, rangeMax, diff) * 0.35);
            occ += hit * rangeCheck;
            totalW += 1.0;
        }
    }

    float occNorm = (totalW > 0.0) ? (occ / totalW) : 0.0;
    float strength = clamp(uAoIntensity * 0.32, 0.0, 1.2);
    float ao = clamp(1.0 - occNorm * strength, 0.22, 1.0);
    gl_FragColor = vec4(ao, dVis, rawC, 1.0);
}

void runCompositePass() {
    vec4 src = texture2D(uSceneTex, vUv);
    vec3 col = src.rgb;

    float tsMul = max(uOutlineThickness + 1.0, 0.5);
    vec2 ts = uTexelSize * tsMul;

    if (uHasDepth > 0.5) {
        vec4 centerInfo = texture2D(uAoTex, vUv);
        float centerRawD = centerInfo.b;
        float dVis = centerInfo.g;

        if (uDepthTest > 0.5) {
            float grayD = clamp(1.0 - dVis, 0.0, 1.0);
            gl_FragColor = vec4(vec3(grayD), src.a);
            return;
        }

        if (uAoEnabled > 0.5 && centerRawD < 0.999) {
            vec2 aTs = uAoTexelSize * 1.25;
            vec2 o0 = texture2D(uAoTex, vUv + vec2(-aTs.x, 0.0)).rg;
            vec2 o1 = texture2D(uAoTex, vUv + vec2( aTs.x, 0.0)).rg;
            vec2 o2 = texture2D(uAoTex, vUv + vec2(0.0, -aTs.y)).rg;
            vec2 o3 = texture2D(uAoTex, vUv + vec2(0.0,  aTs.y)).rg;

            float wC = 2.0;
            float w0 = exp(-abs(o0.g - dVis) * 28.0);
            float w1 = exp(-abs(o1.g - dVis) * 28.0);
            float w2 = exp(-abs(o2.g - dVis) * 28.0);
            float w3 = exp(-abs(o3.g - dVis) * 28.0);
            float ao = (centerInfo.r * wC + o0.r * w0 + o1.r * w1 + o2.r * w2 + o3.r * w3)
                     / max(wC + w0 + w1 + w2 + w3, 0.001);

            ao = mix(ao, 1.0, smoothstep(0.55, 0.95, dVis) * 0.65);
            col *= ao;
        }

        if (uOutlineEnabled > 0.5 && uOutlineStrength > 0.001) {
            vec3 cL = texture2D(uSceneTex, vUv + vec2(-ts.x, 0.0)).rgb;
            vec3 cR = texture2D(uSceneTex, vUv + vec2( ts.x, 0.0)).rgb;
            vec3 cD = texture2D(uSceneTex, vUv + vec2(0.0, -ts.y)).rgb;
            vec3 cU = texture2D(uSceneTex, vUv + vec2(0.0,  ts.y)).rgb;

            float dL = linearizeDepth(texture2D(uDepthTex, vUv + vec2(-ts.x, 0.0)).r);
            float dR = linearizeDepth(texture2D(uDepthTex, vUv + vec2( ts.x, 0.0)).r);
            float dD = linearizeDepth(texture2D(uDepthTex, vUv + vec2(0.0, -ts.y)).r);
            float dU = linearizeDepth(texture2D(uDepthTex, vUv + vec2(0.0,  ts.y)).r);

            float dCenter = max(linearizeDepth(centerRawD), 1.0);
            float depthEdge = (abs(dL - dR) + abs(dD - dU)) / (dCenter * 0.14 + 0.8);
            float colorEdge = (dot(abs(cL - cR), vec3(0.333)) + dot(abs(cD - cU), vec3(0.333))) * 0.85;

            float edge = clamp(depthEdge * 0.72 + colorEdge * 0.45, 0.0, 1.0);
            edge = (edge > 0.0001) ? pow(edge, max(uOutlineSoftness + 1.0, 0.25)) : 0.0;

            vec2 distToEdge = min(vUv, 1.0 - vUv);
            float edgeFade = smoothstep(0.0, 0.05, min(distToEdge.x, distToEdge.y));
            float outlineAlpha = clamp(edge * edgeFade * uOutlineStrength, 0.0, 0.92);
            col = mix(col, vec3(0.0), outlineAlpha);
        }

        if (uDepthEnabled > 0.5 && uDepthHazeStrength > 0.001 && centerRawD < 0.999) {
            float haze = dVis * clamp(uDepthHazeStrength, 0.0, 0.65);
            float g = luma(col);
            vec3 hazeTint = mix(vec3(g), vec3(0.72, 0.79, 0.88), 0.35);
            col = mix(col, hazeTint, haze);
        }
    } else {
        vec3 cL = texture2D(uSceneTex, vUv + vec2(-ts.x, 0.0)).rgb;
        vec3 cR = texture2D(uSceneTex, vUv + vec2( ts.x, 0.0)).rgb;
        vec3 cD = texture2D(uSceneTex, vUv + vec2(0.0, -ts.y)).rgb;
        vec3 cU = texture2D(uSceneTex, vUv + vec2(0.0,  ts.y)).rgb;

        if (uAoEnabled > 0.5 && uPseudoAoStrength > 0.001) {
            vec2 rUv = uTexelSize * clamp(uAoRadius, 0.5, 5.0) * 3.5;
            float lC = luma(col);
            float lAvg = (
                luma(texture2D(uSceneTex, vUv + vec2(-rUv.x, -rUv.y)).rgb) +
                luma(texture2D(uSceneTex, vUv + vec2( rUv.x, -rUv.y)).rgb) +
                luma(texture2D(uSceneTex, vUv + vec2(-rUv.x,  rUv.y)).rgb) +
                luma(texture2D(uSceneTex, vUv + vec2( rUv.x,  rUv.y)).rgb)
            ) * 0.25;
            float crease = clamp((lAvg - lC) * 2.2, 0.0, 1.0);
            float pStrength = clamp(uAoIntensity * 0.16 * uPseudoAoStrength, 0.0, 0.55);
            col *= (1.0 - crease * pStrength);
        }

        if (uOutlineEnabled > 0.5 && uOutlineStrength > 0.001) {
            float diff = dot(abs(cL - cR), vec3(1.0)) + dot(abs(cD - cU), vec3(1.0));
            float edge = clamp(diff * 0.30, 0.0, 1.0);
            edge = (edge > 0.0001) ? pow(edge, max(uOutlineSoftness + 1.0, 0.25)) : 0.0;
            vec2 distToEdge = min(vUv, 1.0 - vUv);
            float edgeFade = smoothstep(0.0, 0.06, min(distToEdge.x, distToEdge.y));
            float outlineAlpha = clamp(edge * edgeFade * uOutlineStrength, 0.0, 0.90);
            col = mix(col, vec3(0.0), outlineAlpha);
        }
    }

    if (uColorEnabled > 0.5) {
        col += vec3(uBrightness);
        col = (col - 0.5) * uContrast + 0.5;
        float gray = luma(col);
        col = mix(vec3(gray), col, uSaturation);
        col *= uRgbMul;
        float tempShift = (uTemperature - 1.0) * 0.15;
        col.r += tempShift;
        col.b -= tempShift;
        col = clamp(col, 0.0, 1.0);
    }

    gl_FragColor = vec4(col, src.a);
}

void main() {
    if (uPass == 0) {
        runAoPass();
    } else {
        runCompositePass();
    }
}
)GLSL";

} // namespace cm3d
