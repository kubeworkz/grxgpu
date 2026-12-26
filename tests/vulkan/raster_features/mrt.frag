/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

layout(location = 0) out vec4 rt0;
layout(location = 1) out vec4 rt1;
layout(location = 2) out vec4 rt2;
layout(location = 3) out vec4 rt3;

void main()
{
   rt0 = vec4(1.0, 0.0, 0.0, 1.0);
   rt1 = vec4(0.0, 1.0, 0.0, 1.0);
   rt2 = vec4(0.0, 0.0, 1.0, 1.0);
   rt3 = vec4(1.0, 1.0, 0.0, 1.0);
}
