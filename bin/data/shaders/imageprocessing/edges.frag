#pragma include "../common.frag"

// Keep the original inlet and first five controls in preset order.
uniform sampler2D input_texture;
uniform float effect_mix = 1.0;
uniform float effect_exp = 0.49;
uniform float color_mix = 1.0;
uniform float sample_size = 0.18;
uniform float brightness = 0.36;

uniform float sensitivity = 0.72;
uniform float softness = 0.28;
uniform float glow = 0.42;
uniform float glow_size = 0.28;
uniform float silhouette = 0.0;
uniform float glow_red = 0.12;   // @color r glow
uniform float glow_green = 0.67; // @color g glow
uniform float glow_blue = 1.0;   // @color b glow

// A transparent texel may contain any RGB. Only its coverage is useful for
// the optional inside contour on a cutout. Ignore hidden colour entirely.
vec3 differenceAt(vec2 uv, vec4 center)
{
    vec4 s = textureLod(input_texture, clamp(uv, 0.0, 1.0), 0.0);
    return (s.rgb - center.rgb) * s.a + vec3((s.a - center.a) * silhouette);
}

// Symmetric eight-tap colour gradient. The residual term also catches thin
// lines that have the same colour on both sides and cancel in a gradient.
float edgeField(vec2 uv, vec4 center, float radius)
{
    vec2 d = radius / resolution;
    vec3 l = differenceAt(uv - vec2(d.x, 0.0), center);
    vec3 r = differenceAt(uv + vec2(d.x, 0.0), center);
    vec3 t = differenceAt(uv - vec2(0.0, d.y), center);
    vec3 b = differenceAt(uv + vec2(0.0, d.y), center);
    d *= 0.707107;
    vec3 tl = differenceAt(uv - d, center);
    vec3 tr = differenceAt(uv + vec2(d.x, -d.y), center);
    vec3 bl = differenceAt(uv + vec2(-d.x, d.y), center);
    vec3 br = differenceAt(uv + d, center);
    vec3 gx = (r - l) * 0.5 + (tr + br - tl - bl) * 0.25;
    vec3 gy = (b - t) * 0.5 + (bl + br - tl - tr) * 0.25;
    vec3 residual = (l + r + t + b + tl + tr + bl + br) * 0.125;
    return sqrt((dot(gx, gx) + dot(gy, gy) + dot(residual, residual)) / 3.0);
}

float edgeResponse(float strength)
{
    float cut = 0.24 * (1.0 - sensitivity) * (1.0 - sensitivity);
    float knee = mix(0.008, 0.16, softness);
    float gate = smoothstep(cut, cut + knee, strength);
    return gate * pow(clamp(strength, 0.0, 1.0), mix(0.32, 2.4, effect_exp));
}

void main()
{
    vec2 uv = gl_FragCoord.xy / resolution;
    vec4 src = texture(input_texture, uv);
    if (effect_mix <= 0.0) { fragColor = src; return; }
    if (src.a <= 0.0) { fragColor = vec4(0.0); return; }

    float width = 0.8 + 6.2 * sample_size;
    float gain = exp2(0.35 + 5.5 * brightness);
    float core = edgeResponse(edgeField(uv, src, width)) * gain;
    float halo = 0.0;
    if (glow > 0.0) {
        float span = 2.0 + glow_size * glow_size * 34.0;
        float middle = edgeField(uv, src, width + span * 0.38);
        float outer = edgeField(uv, src, width + span);
        halo = edgeResponse(mix(middle, outer, 0.28)) * gain * glow;
    }

    // A bright filament against a softer, independently coloured halo.
    // Compress highlights so that raising brightness doesn't erase the tint.
    vec3 ink = mix(vec3(1.0), sqrt(clamp(src.rgb, 0.0, 1.0)), color_mix);
    vec3 lines = ink * core + vec3(glow_red, glow_green, glow_blue) * halo;
    vec3 neon = 1.0 - exp(-lines);
    fragColor = vec4(mix(src.rgb, neon, effect_mix), src.a);
}
