/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

layout(push_constant) uniform PC {
   float size;
} pc;

void main()
{
   gl_Position = vec4(-0.9, -0.9, 0.5, 1.0);
   gl_PointSize = pc.size;
}
