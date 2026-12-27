#version 450
layout(location=0) in vec2 pixel;
layout(location=1) flat in vec4 dimensions;
layout(location=2) flat in vec4 radii;
layout(location=3) flat in vec4 top;
layout(location=4) flat in vec4 bottom;
layout(location=5) flat in vec4 edge;
layout(location=6) flat in vec4 parameters;
layout(location=7) flat in vec4 roundBox1;
layout(location=8) flat in vec4 roundRadii1;
layout(location=9) flat in vec4 roundBox2;
layout(location=10) flat in vec4 roundRadii2;
layout(location=0) out vec4 outputColor;

float roundedDistance(vec2 p, vec4 box, vec4 corners) {
    vec2 halfSize = box.zw * .5;
    vec2 point = p - box.xy - halfSize;
    float radius = point.y < 0 ? (point.x < 0 ? corners.x : corners.y)
                               : (point.x < 0 ? corners.w : corners.z);
    radius = clamp(radius, 0, min(halfSize.x, halfSize.y));
    vec2 q = abs(point) - halfSize + radius;
    return length(max(q, 0)) + min(0, max(q.x, q.y)) - radius;
}

float coverage(float distance) {
    return 1 - smoothstep(-.55, .55, distance);
}

void main() {
    float clipAlpha = 1;
    if (roundBox1.z > 0)
        clipAlpha *= coverage(roundedDistance(pixel, roundBox1, roundRadii1));
    if (roundBox2.z > 0)
        clipAlpha *= coverage(roundedDistance(pixel, roundBox2, roundRadii2));
    if (radii.x < 0) {
        outputColor = vec4(top.rgb, top.a * clipAlpha);
        return;
    }
    float dist = roundedDistance(pixel, dimensions, radii);
    float outside = coverage(dist);
    float inside = parameters.x > 0 ? coverage(dist + parameters.x) : outside;
    float gradient = clamp((pixel.y - dimensions.y) / dimensions.w, 0, 1);
    vec4 surface = mix(top, bottom, gradient);
    surface.rgb = mix(surface.rgb, vec3(1), parameters.y * exp(-max(0, pixel.y - dimensions.y) * .85));
    float fillAlpha = surface.a * inside;
    float edgeAlpha = edge.a * max(0, outside - inside);
    float shadowAlpha = 0;
    if (parameters.z > 0) {
        float sigma = parameters.z;
        float sd = roundedDistance(pixel - vec2(0, sigma * .75), dimensions, radii);
        float gaussian = max(0, sd + .35) / sigma;
        shadowAlpha = parameters.w * exp(-.5 * gaussian * gaussian);
    }
    float shaded = shadowAlpha * (1 - fillAlpha - edgeAlpha);
    float alpha = fillAlpha + edgeAlpha + shaded;
    vec3 color = surface.rgb * fillAlpha + edge.rgb * edgeAlpha;
    outputColor = vec4(color / max(alpha, .0001), alpha * clipAlpha);
}
