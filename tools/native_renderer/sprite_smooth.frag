#version 450

// Matches the native renderer's packed descriptor layout. The draw filter
// restricts these variants to straight alpha blending with alpha > 0.
layout(set = 0, binding = 0) uniform texture2D images[1024];
layout(set = 2, binding = 0) uniform sampler filters[16];
layout(std140, set = 3, binding = 2) uniform Shared {
    uvec4 imageIndex[8];
    layout(offset = 384) uvec4 samplerIndex[8];
};
layout(location = 0) in vec4 uv;
#ifdef CHARACTER
layout(location = 3) in vec4 tint;
layout(std140, set = 3, binding = 1) uniform Material {
    vec4 diffuse;
    vec4 paletteTransform;
};
const int palette = 6;
#else
layout(location = 16) in vec4 tint;
const int palette = 1;
#endif
layout(location = 0) out vec4 color;

#define TEX(slot) sampler2D(images[imageIndex[(slot)/4][(slot)%4]], filters[samplerIndex[(slot)/4][(slot)%4]])

vec4 premultiply(vec4 c) {
    return vec4(c.rgb * c.a, c.a);
}

#ifndef RGBA_UI
vec4 lookup(float index) {
#ifdef CHARACTER
    float coord = index * paletteTransform.x + paletteTransform.y;
#else
    float coord = (index * 255.0 + 0.5) / 256.0;
#endif
    return premultiply(textureLod(TEX(palette), vec2(coord), 0.0));
}
#endif

void main() {
    vec2 size = vec2(textureSize(TEX(0), 0));
    vec2 p = uv.xy * size;
    // Bound the transition to roughly one screen pixel under magnification.
    // Keep enlarged texel interiors sharp. Preserve the game's addressing mode.
    vec2 width = clamp(1.25 * fwidth(p), vec2(0.35), vec2(1.0));
    vec2 origin = floor(p - 0.5);
    vec2 weight = clamp((fract(p - 0.5) - 0.5) / width + 0.5, 0.0, 1.0);
    vec4 sampleColor;
#ifdef RGBA_UI
    vec2 base = origin + 0.5;
    vec4 a = premultiply(textureLod(TEX(0), base / size, 0.0));
    vec4 b = premultiply(textureLod(TEX(0), (base + vec2(1, 0)) / size, 0.0));
    vec4 c = premultiply(textureLod(TEX(0), (base + vec2(0, 1)) / size, 0.0));
    vec4 d = premultiply(textureLod(TEX(0), (base + vec2(1, 1)) / size, 0.0));
    sampleColor = mix(mix(a, b, weight.x), mix(c, d, weight.x), weight.y);
#else
    // Gather returns BL, BR, TR, TL. Never interpolate palette indices.
    // Center the gather on the exact quad used for the weights, even when
    // the texture unit rounds an interpolated UV to a texel boundary.
    vec4 ids = textureGather(TEX(0), (origin + 1.0) / size, 0).wzxy;
    sampleColor = lookup(ids.x);
    if (any(notEqual(ids.yzw, ids.xxx))) {
        vec4 top = mix(sampleColor, lookup(ids.y), weight.x);
        vec4 bottom = mix(lookup(ids.z), lookup(ids.w), weight.x);
        sampleColor = mix(top, bottom, weight.y);
    }
#endif
    if (sampleColor.a <= 0.0) discard;
    color = vec4(sampleColor.rgb / sampleColor.a, sampleColor.a) * tint;
#ifdef CHARACTER
    color *= diffuse;
#endif
    if (!(color.a > 0.0)) discard;
}
