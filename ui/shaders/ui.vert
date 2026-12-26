#version 450
layout(location = 0) in vec2 position;
layout(location = 1) in vec4 color;
layout(location = 2) in vec2 centerOffset;
layout(location = 3) in vec2 halfSize;
layout(location = 4) in vec2 shape;
layout(location = 0) out vec4 tint;
layout(location = 1) out vec2 localPosition;
layout(location = 2) flat out vec4 rounded;
layout(push_constant) uniform Frame { vec2 scale; uint srgb; } frame;

vec3 linearize(vec3 value) {
    return mix(value / 12.92, pow((value + 0.055) / 1.055, vec3(2.4)),
               greaterThan(value, vec3(0.04045)));
}

void main() {
    gl_Position = vec4(position * frame.scale - 1.0, 0.0, 1.0);
    tint = vec4(frame.srgb != 0 ? linearize(color.rgb) : color.rgb, color.a);
    localPosition = centerOffset;
    rounded = vec4(halfSize, shape);
}
