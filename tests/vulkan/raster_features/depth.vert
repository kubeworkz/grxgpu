/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

layout(location = 0) out vec3 v_color;

/* Near triangle drawn first (blue), far triangle drawn second (red). */
vec3 positions[6] = vec3[](
   vec3(-0.7, -0.7, 0.25), vec3( 0.7, -0.7, 0.25), vec3(0.0,  0.7, 0.25),
   vec3(-0.7,  0.7, 0.75), vec3( 0.7,  0.7, 0.75), vec3(0.0, -0.7, 0.75)
);

vec3 colors[6] = vec3[](
   vec3(0.0, 0.0, 1.0), vec3(0.0, 0.0, 1.0), vec3(0.0, 0.0, 1.0),
   vec3(1.0, 0.0, 0.0), vec3(1.0, 0.0, 0.0), vec3(1.0, 0.0, 0.0)
);

void main()
{
   gl_Position = vec4(positions[gl_VertexIndex].xy,
                      positions[gl_VertexIndex].z, 1.0);
   v_color = colors[gl_VertexIndex];
}
