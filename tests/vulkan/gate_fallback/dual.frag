/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

layout(location = 0, index = 0) out vec4 out0;
layout(location = 0, index = 1) out vec4 out1;

void main()
{
   /* SRC1_COLOR scales the primary source by the secondary output:
    * white * green = green. */
   out0 = vec4(1.0, 1.0, 1.0, 1.0);
   out1 = vec4(0.0, 1.0, 0.0, 1.0);
}
