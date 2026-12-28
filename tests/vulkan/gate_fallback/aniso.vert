/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

layout(location = 0) out vec2 v_uv;

/* A 4x16-pixel quad (x NDC [-1,-0.5]) sampling a 16x16 texture.  The
 * u range 0..1.05 places the pixel centres near texel centres, so plain
 * bilinear filtering returns a mostly red stripe while anisotropic
 * filtering blends the 4:1 minified footprint with the blue stripes. */
vec2 positions[4] = vec2[](
   vec2(-1.0, -1.0), vec2(-0.5, -1.0),
   vec2(-1.0,  1.0), vec2(-0.5,  1.0)
);

vec2 uvs[4] = vec2[](
   vec2(0.0, 0.0), vec2(1.05, 0.0),
   vec2(0.0, 1.0), vec2(1.05, 1.0)
);

void main()
{
   gl_Position = vec4(positions[gl_VertexIndex], 0.0, 1.0);
   v_uv = uvs[gl_VertexIndex];
}
