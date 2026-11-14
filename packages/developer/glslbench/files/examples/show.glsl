// show.glsl - glslbench example: display the buffer from iChannel0.
// Copyright 2026 Ignacio Soriano. SPDX-License-Identifier: MIT

void mainImage(out vec4 fragColor, in vec2 fragCoord)
{
    fragColor = vec4(texelFetch(iChannel0, ivec2(fragCoord), 0).xyz, 1.0);
}
