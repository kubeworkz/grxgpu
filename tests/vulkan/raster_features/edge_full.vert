/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

/* Full-screen triangle including the viewport boundary pixels. */
vec4 positions[3] = vec4[](
   vec4(-1.0, -1.0, 0.5, 1.0),
   vec4( 3.0, -1.0, 0.5, 1.0),
   vec4(-1.0,  3.0, 0.5, 1.0)
);

void main()
{
   gl_Position = positions[gl_VertexIndex];
}
