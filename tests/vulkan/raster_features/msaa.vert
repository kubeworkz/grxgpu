/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

vec2 positions[3] = vec2[](
   vec2(0.09375, -2.0),
   vec2(5.0,     -2.0),
   vec2(0.09375,  2.0)
);

void main()
{
   gl_Position = vec4(positions[gl_VertexIndex], 0.0, 1.0);
}
