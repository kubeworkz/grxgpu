/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

layout(location = 0) out vec4 out_color;

void main()
{
   gl_FragDepth = -0.5;
   out_color = vec4(1.0, 1.0, 1.0, 1.0);
}
