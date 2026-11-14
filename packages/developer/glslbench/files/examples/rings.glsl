// rings.glsl - glslbench example shader (two passes, procedural noise).
// Copyright 2026 Ignacio Soriano. SPDX-License-Identifier: MIT
//
// Buffer pass: animated rings over value noise from iChannel0, blended with
// the previous frame read from iChannel1 (the pass's own buffer).

float vnoise(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return textureLod(iChannel0, (i + f + 0.5) / 256.0, 0.0).x;
}

void mainImage(out vec4 fragColor, in vec2 fragCoord)
{
    vec2 uv = (2.0 * fragCoord - iResolution.xy) / iResolution.y;
    float n = 0.0, a = 0.5;
    vec2 q = uv * 4.0 + iTime * 0.2;
    for (int i = 0; i < 6; i++) {
        n += a * vnoise(q);
        q *= 2.03;
        a *= 0.5;
    }
    float r = length(uv) + 0.15 * n;
    vec3 col = 0.5 + 0.5 * cos(6.2831 * (r * 3.0 - iTime * 0.3) + vec3(0.0, 2.0, 4.0));
    col *= 0.6 + 0.4 * n;
    vec3 prev = texelFetch(iChannel1, ivec2(fragCoord), 0).xyz;
    fragColor = vec4(mix(prev, col, iFrame == 0 ? 1.0 : 0.3), 1.0);
}
