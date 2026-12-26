/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

/* Offscreen, zero-area (identical vertices), and collinear triangles must all
 * produce no fragments. */
vec4 positions[9] = vec4[](
   vec4(10.0, 10.0, 0.5, 1.0), vec4(10.5, 10.0, 0.5, 1.0), vec4(10.0, 10.5, 0.5, 1.0),
   vec4(0.0, 0.0, 0.5, 1.0),   vec4(0.0, 0.0, 0.5, 1.0),   vec4(0.0, 0.0, 0.5, 1.0),
   vec4(-0.5, -0.5, 0.5, 1.0), vec4(0.0, 0.0, 0.5, 1.0),   vec4(0.5, 0.5, 0.5, 1.0)
);

void main()
{
   gl_Position = positions[gl_VertexIndex];
}
