#pragma include "../common.frag"
// Guipper ASCII. Based on Bitmap to ASCII by movAX13h, September 2013.
// Keep the original inlet and first control for saved patches and MIDI maps.
uniform sampler2D iChannel0;
uniform float tile = 0.25;
uniform float amount = 1.0;
uniform float exposure = 0.58;
uniform float contrast = 0.5;
uniform float edges = 0.32;     // Boost local detail; above 0.5, draw contour marks.
uniform float weight = 0.5;
uniform float color_mix = 1.0; // 0 = tint, 1 = colours from the input.
uniform float dither = 0.12;
uniform bool invert = false;
uniform vec3 tint = vec3(1.0, 1.0, 1.0);

// Hand-drawn 5x7 font. One byte per row, top first, with a blank eighth row.
// 0..20 increase in ink coverage; 21..24 trace the tangent of a strong edge.
const uvec2 glyphs[25] = uvec2[25](
    uvec2(0x00000000u, 0x00000000u),  // space
    uvec2(0x00000000u, 0x00000400u),  // .
    uvec2(0x00000400u, 0x00040000u),  // :
    uvec2(0x0000000eu, 0x00000000u),  // -
    uvec2(0x00040000u, 0x04040800u),  // ;
    uvec2(0x00000009u, 0x16000000u),  // ~
    uvec2(0x00000e00u, 0x0e000000u),  // =
    uvec2(0x0004040eu, 0x04040000u),  // +
    uvec2(0x0000110au, 0x040a1100u),  // x
    uvec2(0x11110a04u, 0x04040400u),  // Y
    uvec2(0x0004150eu, 0x15040000u),  // *
    uvec2(0x00000e11u, 0x11110e00u),  // o
    uvec2(0x11110a04u, 0x0a111100u),  // X
    uvec2(0x0e110102u, 0x04081f00u),  // 2
    uvec2(0x191a0204u, 0x080b1300u),  // %
    uvec2(0x0e111111u, 0x11110e00u),  // O
    uvec2(0x0e11110eu, 0x11110e00u),  // 8
    uvec2(0x0e11111fu, 0x11111100u),  // A
    uvec2(0x0e111315u, 0x19110e00u),  // 0
    uvec2(0x0a0a1f0au, 0x1f0a0a00u),  // #
    uvec2(0x0e111715u, 0x17100f00u),  // @
    uvec2(0x0000001fu, 0x00000000u),  // horizontal
    uvec2(0x04040404u, 0x04040400u),  // |
    uvec2(0x01010204u, 0x08101000u),  // /
    uvec2(0x10100804u, 0x02010100u)   // backslash
);

float glyphBit(uvec2 glyph, ivec2 p)
{
    // Neighbours outside the 5x7 drawing land on the blank padding bits.
    int y = p.y & 7;
    int shift = (3 - (y & 3)) * 8 + ((4 - p.x) & 7);
    return float((glyph[y / 4] >> shift) & 1u);
}

float stroke(float a, float b, float distancePx, float grow)
{
    return mix(a, b, clamp(distancePx + 0.5 + (b - a) * grow, 0.0, 1.0));
}

float glyphMask(uvec2 glyph, vec2 p, float pitch)
{
    // Filter only the nearest bitmap boundaries over one output pixel.
    // At integer scales and neutral weight every stroke stays pixel sharp.
    vec2 boundary = floor(p + 0.5);
    vec2 delta = (p - boundary) * pitch;
    ivec2 i = ivec2(boundary);
    float grow = (weight - 0.5) * 0.7 * pitch;
    float top = stroke(glyphBit(glyph, i - ivec2(1, 1)),
                       glyphBit(glyph, i - ivec2(0, 1)), delta.x, grow);
    float bottom = stroke(glyphBit(glyph, i - ivec2(1, 0)),
                          glyphBit(glyph, i), delta.x, grow);
    return stroke(top, bottom, delta.y, grow);
}

vec4 cellTap(vec2 pixel, ivec2 size)
{
    // Premultiply before averaging so hidden RGB in transparent PNGs cannot
    // bleed into the colour or change the character at a silhouette.
    ivec2 at = clamp(ivec2(pixel * vec2(size) / resolution), ivec2(0), size - 1);
    vec4 c = texelFetch(iChannel0, at, 0);
    return vec4(c.rgb * c.a, c.a);
}

int contourGlyph(vec2 gradient)
{
    vec2 g = abs(gradient);
    if (g.y > 2.414 * g.x) return 21;
    if (g.x > 2.414 * g.y) return 22;
    return gradient.x * gradient.y > 0.0 ? 23 : 24;
}

void main()
{
    ivec2 size = textureSize(iChannel0, 0);
    if (any(lessThanEqual(size, ivec2(0)))) {
        fragColor = vec4(0.0);
        return;
    }
    vec2 pixel = gl_FragCoord.xy;
    vec2 uv = pixel / resolution;
    if (amount <= 0.0) {
        fragColor = texture(iChannel0, uv);
        return;
    }

    // Each quarter turn doubles the cell, from 6x8 to 96x128 output pixels.
    // Scale about the centre, so the grid doesn't drift towards one corner.
    float pitch = exp2(4.0 * clamp(tile, 0.0, 1.0));
    vec2 cell = vec2(6.0, 8.0) * pitch;
    vec2 origin = floor(resolution * 0.5);
    vec2 id = floor((pixel - origin) / cell);
    vec2 center = origin + (id + 0.5) * cell;

    // One colour and one gradient per cell, from the same nine taps.
    vec2 dx = vec2(cell.x / 3.0, 0.0);
    vec2 dy = vec2(0.0, cell.y / 3.0);
    vec4 tl = cellTap(center - dx - dy, size);
    vec4 tc = cellTap(center - dy, size);
    vec4 tr = cellTap(center + dx - dy, size);
    vec4 ml = cellTap(center - dx, size);
    vec4 mc = cellTap(center, size);
    vec4 mr = cellTap(center + dx, size);
    vec4 bl = cellTap(center - dx + dy, size);
    vec4 bc = cellTap(center + dy, size);
    vec4 br = cellTap(center + dx + dy, size);
    vec4 mean = (tl + tc + tr + ml + mc + mr + bl + bc + br) / 9.0;
    vec3 rgb = clamp(mean.rgb / max(mean.a, 0.00001), 0.0, 1.0);
    float peak = max(rgb.r, max(rgb.g, rgb.b));
    const vec3 luma = vec3(0.299, 0.587, 0.114);
    vec2 gradient = vec2(dot((tr + mr + br - tl - ml - bl).rgb, luma),
                         dot((bl + bc + br - tl - tc - tr).rgb, luma)) / 3.0;
    float edge = edges * smoothstep(0.035, 0.4, length(gradient));

    // Keep saturated stage lights visible, even when their luma is low.
    float level = mix(dot(rgb, luma), peak, 0.25);
    float gain = exp2(6.0 * (exposure - 0.5));
    level = level * gain / (1.0 + level * (gain - 1.0));
    level = clamp((level - 0.5) * exp2(3.0 * (contrast - 0.5)) + 0.5, 0.0, 1.0);
    if (invert) level = 1.0 - level;
    level = mix(level, 1.0, edge);

    // Static per-cell dithering avoids flicker on still images.
    float jitter = fract(dot(id, vec2(0.754878, 0.569840))) - 0.5;
    float index = level * 20.0 + jitter * dither * 4.0 * (4.0 * level * (1.0 - level));
    int symbol = int(clamp(floor(index + 0.5), 0.0, 20.0));
    if (edge > 0.5) symbol = contourGlyph(gradient / cell);
    vec2 local = (pixel - center) / pitch + vec2(3.0, 4.0);
    float mask = glyphMask(glyphs[symbol], local, pitch);

    vec3 hue = peak > 0.001 ? rgb / peak : vec3(1.0);
    vec3 ink = mix(tint, hue, color_mix) * mix(0.45, 1.0, sqrt(level));
    float alpha = mask * mean.a;
    vec4 result = vec4(ink * alpha, alpha);
    if (amount < 1.0) {
        vec4 src = texture(iChannel0, uv);
        result = mix(vec4(src.rgb * src.a, src.a), result, amount);
    }
    // Guipper's output expects straight alpha, including at fractional weights.
    fragColor = vec4(result.rgb / max(result.a, 0.00001), result.a);
}
