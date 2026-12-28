/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

vec2 positions[3] = vec2[](
   vec2(-1.0, -1.0),
   vec2( 3.0, -1.0),
   vec2(-1.0,  3.0)
);

void main()
{
   /* z = -0.5 is behind the near plane: only depth clamp keeps it. */
   gl_Position = vec4(positions[gl_VertexIndex], -0.5, 1.0);
}
