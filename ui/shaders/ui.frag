#version 450
layout(location = 0) in vec4 tint;
layout(location = 1) in vec2 localPosition;
layout(location = 2) flat in vec4 rounded;
layout(location = 0) out vec4 outputColor;

/* Rounded boxes use signed distance in window pixels. For glyph coverage the
   alpha is set per quad by FreeType and the shape radius is negative. */
float coverage(vec2 point, vec2 halfSize, float radius) {
    vec2 edge = abs(point) - halfSize + radius;
    float distance = length(max(edge, vec2(0))) + min(max(edge.x, edge.y), 0.0) - radius;
    return 1.0 - smoothstep(-0.5, 0.5, distance);
}

void main() {
    float alpha = 1.0;
    if (rounded.z >= 0.0) {
        float radius = rounded.z, stroke = rounded.w;
        vec2 halfSize = rounded.xy;
        alpha = coverage(localPosition, halfSize, radius);
        if (stroke > 0.0 && all(greaterThan(halfSize, vec2(stroke)))) {
            alpha = max(0.0, alpha - coverage(localPosition, halfSize - stroke, max(0.0, radius - stroke)));
        }
    }
    outputColor = vec4(tint.rgb, tint.a * alpha);
}
