/* Copyright © 2026  Vortex GPGPU
 * SPDX-License-Identifier: MIT
 */
#version 450

/* Three screen-space lines in one 72x16 target:
 * horizontal in x=0..15, vertical in x=24..39, diagonal in x=48..63.
 * Screen endpoints are converted with NDC = (screen - (36,8)) / (36,8). */
vec2 positions[6] = vec2[](
   vec2(-19.0 / 18.0, 0.0),
   vec2(-0.5, 0.0),
   vec2(-1.0 / 9.0, -1.5),
   vec2(-1.0 / 9.0,  1.5),
   vec2( 5.0 / 18.0, -1.25),
   vec2( 5.0 / 6.0,   1.25)
);

void main()
{
   gl_Position = vec4(positions[gl_VertexIndex], 0.0, 1.0);
}
