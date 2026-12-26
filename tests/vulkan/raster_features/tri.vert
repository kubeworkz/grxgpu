/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

/* Triangle covering the target centre and leaving the corners clear. */
vec2 positions[3] = vec2[](
   vec2(-0.8, -0.8),
   vec2( 0.8, -0.8),
   vec2( 0.0,  0.8)
);

void main()
{
   gl_Position = vec4(positions[gl_VertexIndex], 0.5, 1.0);
}
