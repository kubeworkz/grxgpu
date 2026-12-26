/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

/* One vertex is behind the Vulkan near plane (z < 0); clipping leaves the
 * viewport region above the interpolated near-plane line. */
vec4 positions[3] = vec4[](
   vec4(-4.0, -4.0, -1.0, 1.0),
   vec4( 4.0, -2.0,  0.5, 1.0),
   vec4(-2.0,  4.0,  0.5, 1.0)
);

void main()
{
   gl_Position = positions[gl_VertexIndex];
}
