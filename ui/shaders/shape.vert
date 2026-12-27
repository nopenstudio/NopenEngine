#version 450
layout(location=0) in vec4 box;
layout(location=1) in vec4 clipRect;
layout(location=2) in vec4 corners;
layout(location=3) in vec4 firstColor;
layout(location=4) in vec4 lastColor;
layout(location=5) in vec4 borderColor;
layout(location=6) in vec4 effects;
layout(location=7) in vec4 roundedBox1;
layout(location=8) in vec4 roundedCorners1;
layout(location=9) in vec4 roundedBox2;
layout(location=10) in vec4 roundedCorners2;

layout(location=0) out vec2 pixel;
layout(location=1) flat out vec4 dimensions;
layout(location=2) flat out vec4 radii;
layout(location=3) flat out vec4 top;
layout(location=4) flat out vec4 bottom;
layout(location=5) flat out vec4 edge;
layout(location=6) flat out vec4 parameters;
layout(location=7) flat out vec4 roundBox1;
layout(location=8) flat out vec4 roundRadii1;
layout(location=9) flat out vec4 roundBox2;
layout(location=10) flat out vec4 roundRadii2;
layout(push_constant) uniform Frame { vec2 scale; uint srgb; } frame;

vec4 surfaceColor(vec4 value) {
    vec3 rgb = mix(value.rgb / 12.92, pow((value.rgb + .055) / 1.055, vec3(2.4)),
                   greaterThan(value.rgb, vec3(.04045)));
    return vec4(frame.srgb != 0 ? rgb : value.rgb, value.a);
}

void main() {
    const vec2 points[6] = vec2[6](vec2(0,0), vec2(1,0), vec2(0,1),
                                    vec2(1,0), vec2(1,1), vec2(0,1));
    float bleed = corners.x < 0 ? 0 : effects.z > 0 ? effects.z * 3.6 + 1 : 1;
    vec2 lo = max(clipRect.xy, box.xy - bleed);
    vec2 hi = min(clipRect.zw, box.xy + box.zw + bleed + vec2(0, corners.x < 0 ? 0 : effects.z));
    pixel = mix(lo, max(lo, hi), points[gl_VertexIndex]);
    gl_Position = vec4(pixel * frame.scale - 1, 0, 1);
    dimensions = box;
    radii = corners;
    top = surfaceColor(firstColor);
    bottom = corners.x < 0 ? top : surfaceColor(lastColor);
    edge = effects.x == 0 && effects.w >= 0 ? vec4(0) : surfaceColor(borderColor);
    parameters = effects;
    roundBox1 = roundedBox1;
    roundRadii1 = roundedCorners1;
    roundBox2 = roundedBox2;
    roundRadii2 = roundedCorners2;
}
