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
#ifdef NUI_GLASS
layout(set=1,binding=0) uniform sampler2D backdrop;
layout(set=1,binding=1) uniform sampler2D glyphAtlas;
layout(set=1,binding=2) uniform sampler2D wallpaper;
#endif

struct IconPrimitive {
    vec4 endpoints;
    vec3 circle;
    uint kind;
};
layout(std430, set=0, binding=0) readonly buffer IconGeometry {
    IconPrimitive primitives[];
} icons;

float cross2(vec2 a, vec2 b) {
    return a.x * b.y - a.y * b.x;
}

float iconDistance(IconPrimitive primitive, vec2 point) {
    vec2 a = primitive.endpoints.xy, b = primitive.endpoints.zw;
    if (primitive.kind == 0) {
        vec2 segment = b - a;
        return length(point - a - segment * clamp(dot(point - a, segment) / dot(segment, segment), 0, 1));
    }
    if (primitive.kind == 1)
        return abs(length(point - a) - primitive.circle.z);

    vec2 center = primitive.circle.xy, delta = point - center;
    float orient = primitive.kind == 2 || primitive.kind == 4 ? 1 : -1;
    bool after = orient * cross2(a - center, delta) >= 0;
    bool before = orient * cross2(delta, b - center) >= 0;
    if (primitive.kind >= 4 ? after || before : after && before)
        return abs(length(delta) - primitive.circle.z);
    return min(length(point - a), length(point - b));
}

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
#ifdef NUI_GLASS
    if (radii.x == -9) {
        vec2 local = (pixel - dimensions.xy) / dimensions.zw;
        vec2 uv = parameters.xy + local * parameters.zw;
        vec3 rgb = texture(wallpaper, uv).rgb;
        if (radii.y != 0) {
            // The system artwork also serves as a boot splash. Keep its waves on Ev.
            vec2 mark = abs(uv - vec2(.5));
            vec2 mask = 1 - smoothstep(vec2(.172, .177), vec2(.207, .215), mark);
            rgb = mix(rgb, top.rgb, mask.x * mask.y);
        }
        outputColor = vec4(rgb, clipAlpha);
        return;
    }
    if (radii.x == -7) {
        vec2 local = (pixel - dimensions.xy) / dimensions.zw;
        vec3 fields = texture(glyphAtlas, parameters.xy + local * parameters.zw).rgb;
        float median = max(min(fields.r, fields.g), min(max(fields.r, fields.g), fields.b));
        outputColor = vec4(top.rgb, top.a * clipAlpha * clamp((median - .5) * radii.y + .5, 0, 1));
        return;
    }
    if (radii.x == -5) {
        vec2 uv = pixel / dimensions.zw;
        vec2 delta = vec2(1.5) / vec2(textureSize(backdrop, 0));
        outputColor = .25 * (texture(backdrop, uv + delta) + texture(backdrop, uv - delta)
            + texture(backdrop, uv + vec2(delta.x, -delta.y))
            + texture(backdrop, uv + vec2(-delta.x, delta.y)));
        return;
    }
    if (radii.x == -6) {
        float dist = roundedDistance(pixel, dimensions, vec4(radii.y));
        vec3 blurred = texture(backdrop, pixel / parameters.xy).rgb;
        outputColor = vec4(mix(blurred, top.rgb, top.a), clipAlpha * coverage(dist));
        return;
    }
#endif
    if (radii.x == -8) {
        vec2 uv = (pixel - dimensions.xy) / dimensions.zw;
        float crest = .79 - .19 * sin(uv.x * 3.9 + .2);
        float depth = uv.y - crest;
        float wave = smoothstep(-.045, .055, depth) * exp(-max(0, depth) * 3.8);
        outputColor = vec4(top.rgb, top.a * wave * clipAlpha);
        return;
    }
    if (radii.x == -11) {
        vec2 local = pixel - dimensions.xy;
        float pad = parameters.w, width = dimensions.z - 2 * pad;
        float x = local.x - pad;
        float slope = (parameters.y - parameters.x) / width;
        float y = local.y - parameters.x - slope * x;
        float distance = max(max(-x, x - width),
                             max(-y, y - parameters.z) * inversesqrt(1 + slope * slope));
        float light = mix(1, .60, clamp(y / parameters.z, 0, 1));
        outputColor = vec4(top.rgb * light, top.a * clipAlpha * coverage(distance));
        return;
    }
    if (radii.x == -10) {
        uint length = uint(icons.primitives.length());
        uint first = uint(clamp(parameters.x, 0, float(length)));
        uint count = uint(clamp(parameters.y, 0, float(min(32u, length - first))));
        vec2 local = (pixel - dimensions.xy) * (24 / dimensions.z);
        float distance = 100;
        for (uint index = first; index < first + count; ++index)
            distance = min(distance, iconDistance(icons.primitives[index], local));
        outputColor = vec4(top.rgb, top.a * clipAlpha * coverage((distance - radii.y) * dimensions.z / 24));
        return;
    }
    if (radii.x == -2) {
        vec2 p = pixel - dimensions.xy;
        vec2 start = parameters.xy, line = parameters.zw - start;
        float fraction = clamp(dot(p - start, line) / max(dot(line, line), .001), 0, 1);
        float distance = length(p - start - line * fraction) - radii.y;
        outputColor = vec4(top.rgb, top.a * clipAlpha * coverage(distance));
        return;
    }
    if (radii.x == -3) {
        vec2 p = pixel - dimensions.xy;
        float edgeY = mix(parameters.x, parameters.y, p.x / dimensions.z);
        float fade = clamp((dimensions.w - p.y) / max(1, dimensions.w - edgeY), 0, 1);
        outputColor = vec4(top.rgb, top.a * clipAlpha * fade * coverage(edgeY - p.y));
        return;
    }
    if (radii.x == -4) {
        vec2 uv = (pixel - dimensions.xy) / dimensions.zw;
        float center = parameters.x * 1.8 - .4;
        float stripe = max(0, 1 - abs(uv.x + uv.y * .22 - center) / .15);
        outputColor = vec4(top.rgb, top.a * stripe * stripe * clipAlpha);
        return;
    }
    if (radii.x < 0) {
        outputColor = vec4(top.rgb, top.a * clipAlpha);
        return;
    }
    float dist = roundedDistance(pixel, dimensions, radii);
    float outside = coverage(dist);
    float inside = parameters.x > 0 ? coverage(dist + parameters.x) : outside;
    float gradient = clamp((pixel.y - dimensions.y) / dimensions.w, 0, 1);
    vec4 surface = mix(top, bottom, gradient);
    float shine = exp(-max(0, pixel.y - dimensions.y) * .85);
    float innerEdge = exp(-abs(dist + 1.1) * 1.4);
    surface.rgb = mix(surface.rgb, vec3(1), parameters.y * max(shine, .55 * innerEdge));
    float fillAlpha = surface.a * inside;
    float edgeAlpha = edge.a * max(0, outside - inside);
    if (parameters.w < 0) {
        float gaussian = max(0, dist) / parameters.z;
        outputColor = vec4(edge.rgb, edge.a * exp(-.5 * gaussian * gaussian) * clipAlpha);
        return;
    }
    float shadowAlpha = 0;
    if (parameters.z > 0) {
        float sigma = parameters.z;
        float sd = roundedDistance(pixel - vec2(0, sigma * .75), dimensions, radii);
        float gaussian = max(0, sd + .35) / sigma;
        float contact = max(0, dist) / max(.5, sigma * .45);
        shadowAlpha = parameters.w * (.74 * exp(-.5 * gaussian * gaussian)
                                     + .26 * exp(-.5 * contact * contact));
    }
    float shaded = shadowAlpha * (1 - fillAlpha - edgeAlpha);
    float alpha = fillAlpha + edgeAlpha + shaded;
    vec3 color = surface.rgb * fillAlpha + edge.rgb * edgeAlpha;
    outputColor = vec4(color / max(alpha, .0001), alpha * clipAlpha);
}
