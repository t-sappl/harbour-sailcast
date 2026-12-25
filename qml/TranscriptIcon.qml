// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6

// (469) A speech bubble with two lines of text: the episode has a transcript. Drawn by a shader
// like BookmarkIcon (Canvas drew nothing on the device).
ShaderEffect {
    id: icon

    property color color: "white"
    // Soft edge in grid units (24 per width)
    property real edge: 36.0 / Math.max(1, width)

    width: 32
    height: width

    fragmentShader: "
        varying highp vec2 qt_TexCoord0;
        uniform lowp float qt_Opacity;
        uniform lowp vec4 color;
        uniform highp float edge;
        highp float box(highp vec2 p, highp vec2 c, highp vec2 h) {
            highp vec2 q = abs(p - c) - h;
            return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0);
        }
        void main() {
            highp vec2 p = qt_TexCoord0 * 24.0;
            // The bubble: a stroke of 1.8 units inside a rounded box
            highp float bubble = box(p, vec2(12.0, 10.5), vec2(7.6, 5.6)) - 2.2;
            highp float ring = abs(bubble + 0.9) - 0.9;
            // Its tail, bottom left
            highp float tail = max(max(17.0 - p.y, 5.8 - p.x), (p.x - 6.0 + p.y - 17.0 - 5.2) * 0.7071);
            highp float upper = box(p, vec2(12.0, 8.6), vec2(4.6, 0.1)) - 0.8;
            highp float lower = box(p, vec2(10.6, 12.4), vec2(3.2, 0.1)) - 0.8;
            highp float s = min(min(ring, tail), min(upper, lower));
            lowp float a = (1.0 - smoothstep(-0.5 * edge, 0.5 * edge, s)) * color.a * qt_Opacity;
            gl_FragColor = vec4(color.rgb * a, a);
        }"
}
