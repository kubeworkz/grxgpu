/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

layout(location = 0) out vec2 v_uv;

vec2 positions[3] = vec2[](
   vec2(-1.0, -1.0),
   vec2( 3.0, -1.0),
   vec2(-1.0,  3.0)
);

void main()
{
   gl_Position = vec4(positions[gl_VertexIndex], 0.0, 1.0);
   /* u = -0.375: mirror-clamp reflects to +0.375 (texel 1, red);
    * clamp-to-edge would return texel 0 (green). */
   v_uv = vec2(-0.375, 0.5);
}
