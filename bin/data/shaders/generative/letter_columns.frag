#pragma include "../common.frag"

// Letter columns — bind img/letters/letra_1.jpg … letra_9.jpg → u_tex0 … u_tex8 (DISREGULA order D…A).
// Grid: `columnas` sets column count; row count is derived so each tile is ~square (1:1 in pixels).
// Glitch: `croma` RGB split · `parpadeo` flicker · `temblor` UV jitter · `ruido` digital noise.
// `pulse` — random fade + occasional swap to another bound letter (u_tex0…8).
uniform sampler2D u_tex0;
uniform sampler2D u_tex1;
uniform sampler2D u_tex2;
uniform sampler2D u_tex3;
uniform sampler2D u_tex4;
uniform sampler2D u_tex5;
uniform sampler2D u_tex6;
uniform sampler2D u_tex7;
uniform sampler2D u_tex8;

uniform float variacion = 0.5 ;
uniform float pulse = 0.0 ;
uniform float parpadeo;
uniform float temblor;
uniform float ruido;
uniform float brillo;
uniform float matiz;
uniform float saturacion;
// bank 2
uniform float croma;
uniform float columnas = 0.06 ;
uniform float speed = 0.42 ;
uniform float grosor = 0.8 ;
uniform float hueco = 0.0 ;

#define NLET 9

float colHash(int c, float salt) {
    return fract(sin(float(c) * 12.9898 + salt * 37.719) * 43758.5453123);
}

float hash21(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453123);
}

float glitchClock(int col, int row, float rate) {
    float h = hash21(vec2(float(col) + 0.41, float(row) + 0.73));
    float tickRate = rate * mix(0.5, 3.0, h);
    tickRate = max(tickRate, 0.15);
    return floor(time * tickRate) / tickRate;
}

vec2 chromaOffset(int col, int row, float strength) {
    float t = glitchClock(col, row, 8.0);
    float rnd = hash21(vec2(float(col) * 0.37 + float(row) * 1.63, t));
    float burst = step(0.72, rnd);
    float shift = (rnd * 2.0 - 1.0) * strength * burst;
    return vec2(shift, 0.0);
}

float flickerAlpha(int col, int row, float intensity) {
    if (intensity <= 1e-6) {
        return 1.0;
    }
    float t = glitchClock(col, row, 6.0);
    float rnd = hash21(vec2(float(col) * 1.73 + float(row) * 2.29, t * 0.5));
    float blackout = step(rnd, 0.12 * intensity);
    float dim = mix(1.0, 0.3, step(rnd, 0.35 * intensity));
    return (1.0 - blackout) * dim;
}

float vertJitter(int col, int row, float intensity) {
    float t = glitchClock(col, row, 14.0);
    float rnd = hash21(vec2(float(col) * 2.91 + float(row) * 3.47, t));
    float burst = step(0.8, rnd);
    return (rnd - 0.5) * intensity * burst;
}

vec3 digitalNoise(vec2 tileUV, int col, int row, float intensity) {
    vec2 cell = vec2(float(col) * 9.31 + float(row) * 3.77, float(row) * 11.17 + float(col) * 5.03);
    float t = floor(time * 20.0) / 20.0;
    float n = hash21(floor(tileUV * vec2(80.0, 45.0)) + cell * 0.02 + vec2(t * 13.0, 0.0));
    float ln = step(0.5, fract(tileUV.y * 180.0));
    return vec3(n * ln * intensity);
}

vec4 sampleLetter(int idx, vec2 uv) {
    vec2 tuv = vec2(uv.x, 1.0 - uv.y);
    if (idx == 0) {
        return texture(u_tex0, tuv);
    }
    if (idx == 1) {
        return texture(u_tex1, tuv);
    }
    if (idx == 2) {
        return texture(u_tex2, tuv);
    }
    if (idx == 3) {
        return texture(u_tex3, tuv);
    }
    if (idx == 4) {
        return texture(u_tex4, tuv);
    }
    if (idx == 5) {
        return texture(u_tex5, tuv);
    }
    if (idx == 6) {
        return texture(u_tex6, tuv);
    }
    if (idx == 7) {
        return texture(u_tex7, tuv);
    }
    return texture(u_tex8, tuv);
}

void main() {
    vec2 uv = gl_FragCoord.xy / resolution.xy;
    uv.y = 1.0 - uv.y;

    float rx = resolution.x;
    float ry = max(resolution.y, 1.0);

    float ncols = max(floor(mapr(columnas, 3.0, 48.0) + 0.5), 1.0);
    float nrows = max(round(ncols * ry / rx), 2.0);

    float colF = uv.x * ncols;
    int col = int(min(floor(colF), ncols - 1.0));
    float cellX = fract(colF);

    float h1 = colHash(col, 9.2);
    float v = clamp(mapr(variacion, 0.0, 1.0), 0.0, 1.0);

    // Vertical scroll only — UI 0..1 → 0..0.43 (always downward, no upward columns)
    // Per-column speed: hash21 so adjacent columns (incl. last two) never share a degenerate spread
    float base = mapr(speed, 0.0, 0.43);
    float spread = mix(0.3, 1.8, hash21(vec2(float(col) + 0.17 * ncols, ncols * 0.031 + 41.913)));
    float colSpeed = base * mix(1.0, spread, v);

    // variacion=0: same column phase → rows aligned across the grid
    float colPhaseOff = mix(0.0, h1 * 7.0, v);
    float yScroll = uv.y + time * colSpeed + colPhaseOff;
    float cellH = 1.0 / nrows;
    float rowF = yScroll / cellH;
    int row = int(floor(rowF));
    float cellY = fract(rowF);

    int idxBase = int(floor(mod(float(row + col * 3), float(NLET))));
    float pulseAmt = clamp(mapr(pulse, 0.0, 1.0), 0.0, 1.0);
    float tickP = floor(time * (1.0 + pulseAmt * 8.0));
    vec2 pulseCell = vec2(float(col) + tickP * 0.19, float(row) + tickP * 0.27);
    float swapGate = step(1.0 - pulseAmt * 0.92, hash21(pulseCell + vec2(2.3, 8.1)));
    int off = 1 + int(floor(hash21(pulseCell + vec2(50.0, 11.0)) * float(NLET - 1)));
    int idxAlt = (idxBase + off) % NLET;
    int idx = idxBase;
    if (pulseAmt > 1e-5 && swapGate > 0.5) {
        idx = idxAlt;
    }

    float zoom = clamp(mapr(grosor, 0.32, 1.12), 0.15, 2.0);
    vec2 tileUV = vec2(cellX, cellY);
    tileUV = (tileUV - 0.5) / zoom + 0.5;
    float inside = step(0.0, tileUV.x) * step(tileUV.x, 1.0) * step(0.0, tileUV.y) * step(tileUV.y, 1.0);
    tileUV = clamp(tileUV, 0.0, 1.0);

    float halfGap = clamp(mapr(hueco, 0.0, 0.46) * 0.5, 0.0, 0.23);
    float gapMask = step(halfGap, cellX) * step(cellX, 1.0 - halfGap) * step(halfGap, cellY) * step(cellY, 1.0 - halfGap);

    float efC = clamp(mapr(croma, 0.0, 1.0), 0.0, 1.0);
    float efF = clamp(mapr(parpadeo, 0.0, 0.5), 0.0, 0.5);
    float efT = clamp(mapr(temblor, 0.0, 1.0), 0.0, 1.0);
    float efN = clamp(mapr(ruido, 0.0, 1.0), 0.0, 1.0);

    vec2 baseUV = tileUV;
    baseUV.y += vertJitter(col, row, efT * 0.08);
    baseUV = clamp(baseUV, 0.0, 1.0);

    vec2 chromaOff = chromaOffset(col, row, efC * 0.025);
    vec2 uvR = clamp(baseUV + chromaOff, vec2(0.0), vec2(1.0));
    vec2 uvB = clamp(baseUV - chromaOff * 0.6, vec2(0.0), vec2(1.0));

    vec4 sampC = sampleLetter(idx, baseUV);
    vec4 sampR = sampleLetter(idx, uvR);
    vec4 sampB = sampleLetter(idx, uvB);

    vec3 rgb;
    rgb.r = mix(sampC.r, sampR.r, efC);
    rgb.g = sampC.g;
    rgb.b = mix(sampC.b, sampB.b, efC);

    float mask = max(sampC.a, max(rgb.r, max(rgb.g, rgb.b)));
    mask *= inside * gapMask;

    float flicker = flickerAlpha(col, row, efF);
    mask *= flicker;
    rgb *= flicker;

    float fadePulse = mix(1.0, mix(0.12, 1.0, hash21(pulseCell + vec2(0.7, 3.4))), pulseAmt);
    mask *= fadePulse;
    rgb *= fadePulse;

    vec3 noise = digitalNoise(tileUV, col, row, efN * 0.18);
    rgb = clamp(rgb + noise * mask, 0.0, 1.0);

    float mh = fract(mapr(matiz, 0.0, 1.0) + colHash(col, 4.0) * 0.12);
    float ms = clamp(mapr(saturacion, 0.0, 1.0), 0.0, 1.0);
    vec3 tint = hsb2rgb(vec3(mh, ms, 1.0));
    vec3 graded = rgb * mix(vec3(1.0), tint, ms);

    float b = mapr(brillo, 0.35, 1.65);
    vec3 outRgb = mix(vec3(0.0), graded * b, mask);
    fragColor = vec4(outRgb, 1.0);
}
