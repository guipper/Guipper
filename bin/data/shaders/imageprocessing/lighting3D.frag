#pragma include "../common.frag"

// Original light and material controls. Height 0.5 is flat; below it the
// relief is engraved instead of embossed.
uniform float height = 0.73;
uniform float light_dir_x = 0.78;
uniform float light_dir_y = 0.19;
uniform float light_dir_z = 0.39;
uniform float ambient = 0.30;
uniform float diffuse = 0.52;
uniform float specular_red = 0.80;   // @color r
uniform float specular_green = 0.91; // @color g
uniform float specular_blue = 1.0;   // @color b
uniform float specular_size = 0.46;
uniform sampler2D texture1;

uniform float effect_mix = 1.0;
uniform float relief_size = 0.26;
uniform float metallic = 0.55;
uniform float rim = 0.32;
uniform float orbit = 0.0;
uniform float liquid = 0.0;

float surfaceHeight(vec2 uv)
{
    vec4 s = textureLod(texture1, clamp(uv, 0.0, 1.0), 0.0);
    // A cutout bevel follows coverage, never the RGB hidden under the mask.
    return dot(s.rgb, vec3(0.299, 0.587, 0.114)) * s.a;
}

vec2 heightGradient(vec2 uv, vec2 d)
{
    float tl = surfaceHeight(uv - d);
    float tr = surfaceHeight(uv + vec2(d.x, -d.y));
    float bl = surfaceHeight(uv + vec2(-d.x, d.y));
    float br = surfaceHeight(uv + d);
    float x = surfaceHeight(uv + vec2(d.x, 0.0)) - surfaceHeight(uv - vec2(d.x, 0.0));
    float y = surfaceHeight(uv + vec2(0.0, d.y)) - surfaceHeight(uv - vec2(0.0, d.y));
    return vec2(2.0 * x + tr + br - tl - bl, 2.0 * y + bl + br - tl - tr) * 0.25;
}

vec3 surfaceNormal(vec2 uv, float level)
{
    // Smooth the height derivatives before lighting. Otherwise isolated
    // speckles in camera footage turn into full-strength chrome highlights.
    vec2 d = (1.0 + 12.0 * relief_size * relief_size) / resolution;
    vec2 slope = mix(heightGradient(uv, 0.65 * d), heightGradient(uv, 1.35 * d), 0.5);
    slope *= mix(0.38, 1.0, smoothstep(0.01, 0.18, length(slope)));
    if (liquid > 0.0) {
        // Perturb the reflection, leaving the source silhouette in place.
        vec2 q = (uv - 0.5) * resolution / resolution.y;
        vec2 wave = sin(q.yx * vec2(9.0, 12.0) + time * vec2(0.72, -0.51));
        slope += liquid * 0.095 * sin(q * 17.0 + 2.4 * wave + level * 5.0);
    }
    return normalize(vec3(slope * ((height - 0.5) * 38.0), 1.0));
}

// Studio strips reflected by the relief. Keep a dark band between the
// broad softbox and the narrow strip to give chrome its characteristic cut.
vec3 studio(vec3 ray, vec3 light)
{
    vec2 q = ray.xy - 0.36 * light.xy;
    float line = q.y + 0.28 * q.x + 0.19 * q.x * q.x;
    float width = mix(0.26, 0.055, specular_size);
    float softbox = 1.0 - smoothstep(width * 0.45, width, abs(line - 0.48));
    float strip = 1.0 - smoothstep(0.0, width * 0.46, abs(line + 0.28));
    float side = 1.0 - smoothstep(0.0, width, abs(q.x + 0.66 + q.y * 0.28));
    return (vec3(0.68, 0.85, 1.0) * softbox + vec3(1.0, 0.79, 0.62) * strip
          + vec3(0.43, 0.67, 0.94) * side) * (0.68 + 0.32 * ray.z);
}

void main()
{
    vec2 uv = gl_FragCoord.xy / resolution;
    vec4 src = texture(texture1, uv);
    if (effect_mix <= 0.0) { fragColor = src; return; }
    if (src.a <= 0.0) { fragColor = vec4(0.0); return; }

    float level = dot(src.rgb, vec3(0.299, 0.587, 0.114));
    vec3 n = surfaceNormal(uv, level);
    vec2 xy = rotate2d(time * orbit * 1.25) * (vec2(light_dir_x, light_dir_y) - 0.5);
    vec3 light = normalize(vec3(xy, max(light_dir_z, 0.001)));
    vec3 reflected = reflect(vec3(0.0, 0.0, -1.0), n);
    float lambert = max(dot(n, light), 0.0);
    float glint = pow(clamp(dot(reflected, light), 0.0, 1.0), exp2(1.0 + 6.0 * specular_size));
    float fresnel = pow(1.0 - clamp(n.z, 0.0, 1.0), 2.0);

    vec3 base = src.rgb * (2.0 * ambient + 2.0 * diffuse * lambert);
    vec3 specular = vec3(specular_red, specular_green, specular_blue);
    vec3 coat = studio(reflected, light) * metallic * 1.8 + 1.8 * glint + rim * fresnel;
    // Don't light the whole black background of an upstream effect.
    vec3 lit = base * (1.0 - 0.48 * metallic) + specular * coat * smoothstep(0.0, 0.1, level);
    // Leave the midtones linear, roll bright reflections gently towards white.
    vec3 high = max(lit - 0.7, vec3(0.0));
    lit = min(lit, vec3(0.7)) + 0.3 * high / (0.3 + high);
    fragColor = vec4(mix(src.rgb, lit, effect_mix), src.a);
}
