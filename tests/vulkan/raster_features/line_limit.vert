/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

/* Horizontal line centred near the top edge so a clamped width cannot cover
 * the whole target. */
vec4 positions[2] = vec4[](
   vec4(-1.5, -0.9, 0.5, 1.0),
   vec4( 1.5, -0.9, 0.5, 1.0)
);

void main()
{
   gl_Position = positions[gl_VertexIndex];
}
