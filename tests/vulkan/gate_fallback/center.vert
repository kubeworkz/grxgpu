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
   /* Centre of a 2x2 texture: bilinear filtering covers all four texels. */
   v_uv = vec2(0.5, 0.5);
}
