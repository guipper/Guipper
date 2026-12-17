#pragma include "../common.frag"

// Original inlet and controls. The displacement axes are centred at 0.5.
uniform sampler2D texture1;
uniform float sc = 0.38;
uniform float limit = 0.24;
uniform float force = 0.68;
uniform float speedx = 0.5;
uniform float speedy = 0.5;
uniform float sctx1 = 0.5;
uniform float scty1 = 0.5;
uniform float ttx1 = 0.5;
uniform float tty1 = 0.5;

uniform float effect_mix = 1.0;
uniform float rotation = 0.5;
uniform float flow = 0.24;
uniform float flow_scale = 0.33;
uniform float softness = 0.25;
uniform float trail_tint = 0.0;
uniform float trail_hue = 0.56;

vec2 historyUV(vec2 uv, float level)
{
    vec2 offset = (vec2(speedx, speedy) - 0.5) * 0.02;
    offset += (vec2(ttx1, tty1) - 0.5) * level;
    vec2 zoom = vec2(mix(0.99, 1.01, sc)) + (vec2(sctx1, scty1) - 0.5) * 7.0 * level;

    // Rotate and advect in square pixels, including on portrait outputs.
    vec2 aspect = resolution / resolution.y;
    vec2 p = (uv - 0.5 + offset) * zoom * aspect;
    p = rotate2d((rotation - 0.5) * 0.07) * p;
    if (flow > 0.0) {
        // Crossed waves and a diagonal shear form a continuous swirling field.
        vec2 q = p * mix(3.0, 22.0, flow_scale);
        vec2 drift = vec2(sin(q.y + time * 0.54), cos(q.x - time * 0.41));
        drift += vec2(0.5, -0.5) * sin(q.x + q.y + time * 0.68);
        p += drift * (0.012 * flow * flow);
    }
    return p / aspect + 0.5;
}

// Filter the previous frame in premultiplied space. Sampling straight RGBA
// would darken moving cutouts on every pass. Outside the canvas is empty.
vec4 historyPixel(ivec2 at, ivec2 size)
{
    if (any(lessThan(at, ivec2(0))) || any(greaterThanEqual(at, size))) return vec4(0.0);
    vec4 c = texelFetch(feedback, at, 0);
    return vec4(c.rgb * c.a, c.a);
}

vec4 trailAt(vec2 uv)
{
    ivec2 size = textureSize(feedback, 0);
    vec2 pixel = uv * vec2(size) - 0.5;
    ivec2 p = ivec2(floor(pixel));
    vec2 f = fract(pixel);
    vec4 a = mix(historyPixel(p, size), historyPixel(p + ivec2(1, 0), size), f.x);
    vec4 b = mix(historyPixel(p + ivec2(0, 1), size), historyPixel(p + ivec2(1, 1), size), f.x);
    vec4 old = mix(a, b, f.y);

    // Decay visible energy, including opacity on transparent trails. A small
    // sub-byte loss clears the last RGBA8 levels instead of freezing them.
    // This also discards the opaque black seed on the first frame.
    float energy = max(max(old.r, old.g), old.b);
    if (trail_tint > 0.0) {
        // Dye the history gradually, never the incoming frame. Normalising
        // the peak keeps persistence independent of the chosen hue.
        vec3 dye = 0.52 + 0.48 * cos(TWO_PI * (trail_hue + vec3(0.0, -1.0/3.0, 1.0/3.0)));
        vec3 dyed = mix(old.rgb, energy * dye, 0.18 * trail_tint);
        old.rgb = dyed * (energy / max(max(dyed.r, max(dyed.g, dyed.b)), 0.00001));
    }
    float decay = 1.0 - exp2(-8.0 * force);
    return old * (max(0.0, energy * decay - 0.55 / 255.0) / max(energy, 0.00001));
}

void main()
{
    vec2 uv = gl_FragCoord.xy / resolution;
    vec4 src = texture(texture1, uv);
    if (effect_mix <= 0.0) { fragColor = src; return; }

    vec3 rgb = clamp(src.rgb, 0.0, 1.0);
    float level = dot(rgb, vec3(1.0 / 3.0)) * src.a;
    vec4 trail = trailAt(historyUV(uv, level));

    // A saturated stage light can have two zero channels. Key on its peak,
    // with a soft transition around the threshold to avoid chattering.
    float peak = max(max(rgb.r, rgb.g), rgb.b);
    float knee = mix(0.001, 0.42, softness);
    float gate = smoothstep(limit * (1.0 - knee), limit + (1.0 - limit) * knee, peak);
    float alpha = max(src.a, trail.a);
    float inject = gate * src.a / max(alpha, 0.00001);
    vec3 wet = mix(trail.rgb, rgb * alpha, inject);

    // Repeated semi-transparent input must not accumulate into an opaque box.
    vec4 result = mix(vec4(rgb * src.a, src.a), vec4(wet, alpha), effect_mix);
    fragColor = vec4(result.rgb / max(result.a, 0.00001), result.a);
}
