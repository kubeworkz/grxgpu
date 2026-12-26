/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

/* Large vertices outside the viewport cover the upper-left half of the
 * target after screen-space clipping. */
vec4 positions[3] = vec4[](
   vec4(-20.0, -20.0, 0.5, 1.0),
   vec4( 20.0, -20.0, 0.5, 1.0),
   vec4(-20.0,  20.0, 0.5, 1.0)
);

void main()
{
   gl_Position = positions[gl_VertexIndex];
}
