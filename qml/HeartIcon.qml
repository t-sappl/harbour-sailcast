// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6

// (445) The heart of a favorite episode (a whole episode; the bookmark ribbon
// is a place in an episode). Outline in menus and buttons, filled in lists and
// on covers. Drawn by a shader like BookmarkIcon (Canvas drew nothing on the
// device): signed distance of a heart, soft edge.
ShaderEffect {
    id: icon

    property color color: "white"
    property bool filled: false
    property real fill: filled ? 1.0 : 0.0
    // Soft edge in heart units (the heart is about 1.1 high, the square 1.5)
    property real edge: 1.8 / Math.max(1, width)

    width: 32
    height: width

    fragmentShader: "
        varying highp vec2 qt_TexCoord0;
        uniform lowp float qt_Opacity;
        uniform lowp vec4 color;
        uniform highp float fill;
        uniform highp float edge;
        highp float dot2(highp vec2 v) { return dot(v, v); }
        // Heart with its tip at (0, 0), x from -0.6 to 0.6, y up to 1.1
        highp float heart(highp vec2 p) {
            p.x = abs(p.x);
            if (p.y + p.x > 1.0) {
                return sqrt(dot2(p - vec2(0.25, 0.75))) - 0.35355339;
            }
            highp float a = dot2(p - vec2(0.0, 1.0));
            highp float b = dot2(p - 0.5 * max(p.x + p.y, 0.0));
            return sqrt(min(a, b)) * (p.x > p.y ? 1.0 : -1.0);
        }
        void main() {
            // The square shows y from -0.2 to 1.3 (the heart sits in the middle)
            highp vec2 p = vec2((qt_TexCoord0.x - 0.5) * 1.5, (0.5 - qt_TexCoord0.y) * 1.5 + 0.55);
            highp float d = heart(p);
            // Outline: a stroke of 0.12 inside the shape
            highp float ring = abs(d + 0.06) - 0.06;
            highp float s = fill > 0.5 ? d : ring;
            lowp float a = (1.0 - smoothstep(-0.5 * edge, 0.5 * edge, s)) * color.a * qt_Opacity;
            gl_FragColor = vec4(color.rgb * a, a);
        }"
}
