#version 300 es
/* SPDX-License-Identifier: GPL-2.0-or-later */

out vec2 ex_tex_coord;

void main(void) {
    /* triangle strip covering the viewport, no vertex buffer needed */
    vec2 pos = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
    ex_tex_coord = pos;
}
