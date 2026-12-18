#version 330 core

in vec2  vUV;
in float vLifeRatio;

uniform float     uTime;
uniform vec3      uColorHead;
uniform vec3      uColorMid;
uniform vec3      uColorTail;
uniform float     uSpeed;
uniform float     uCorePower;
uniform float     uEdgeSoftness;
uniform float     uGlobalAlpha;
uniform float     uBreathSpeed;
uniform float     uGlowIntensity;
uniform float     uTiling;
uniform int       uStrands;
uniform float     uWave;
uniform float     uTrailLength;
uniform float     uArcHead;
uniform float     uRibbonWidth;
uniform int       uPremultiplied;
uniform sampler2D uNoiseTex;
uniform float     uNoiseScale;
uniform float     uNoiseStrength;

out vec4 fragment_color;

const int MAX_STRANDS = 8;

float hash21(vec2 p)
{
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

vec2 hash22(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
}

// Columbina-style celestial silk streamer:
//   1) Sheer translucent organza mist veil with luminous silky edge folds;
//   2) World-space anchored braided starlight bead filaments (no rubber-band stretching);
//   3) Subtle twinkling starlight dust.
// Outputs premultiplied alpha when uPremultiplied != 0 so the veil stays sheer
// while the beaded filaments glow additively on top in a single draw call.
void main()
{
    float u    = clamp(vUV.x, 0.0, 1.0);
    float v    = clamp(vUV.y, 0.0, 1.0);
    float life = clamp(vLifeRatio, 0.0, 1.0);

    // World-space arc coordinate anchored to the trail so patterns do not stretch
    // or compress as the ribbon grows or shrinks.
    float trail_len = max(uTrailLength, 0.25);
    float s         = uArcHead - u * trail_len;
    float tiling    = max(uTiling, 0.25);

    // Flow noise sampled in world-space arc length.
    vec2  flow_uv = vec2(s * 0.42 * tiling - uTime * uSpeed * 0.22, v * tiling);
    vec2  fine_uv = vec2(s * 0.85 * max(uNoiseScale, 0.25) - uTime * uSpeed * 0.45,
                         v * max(uNoiseScale, 0.25));
    float raw_a   = texture(uNoiseTex, flow_uv).r;
    float raw_b   = texture(uNoiseTex, fine_uv).r;
    float blend   = clamp(uNoiseStrength * 4.0, 0.0, 1.0);
    float noise_a = mix(0.5, raw_a, blend);
    float noise_b = mix(0.5, raw_b, blend);

    // Three-stop celestial gradient: icy white-cyan -> azure -> twilight periwinkle.
    vec3 base_color = (u < 0.45)
                    ? mix(uColorHead, uColorMid, u / 0.45)
                    : mix(uColorMid, uColorTail, (u - 0.45) / 0.55);

    // Soft head fade-in and continuous time-driven fade-out so the trail melts
    // away smoothly over its entire lifetime instead of staying flat until expiry.
    float head_in    = smoothstep(0.0, 0.05, u);
    float life_fade  = pow(life, 1.35);
    float erosion    = smoothstep(0.0, 0.45, life + (noise_a - 0.5) * uNoiseStrength * 1.2);
    float tail_fade  = smoothstep(1.0, 0.65, u);
    float envelope   = head_in * life_fade * erosion * tail_fade;
    if (envelope <= 0.0005) {
        fragment_color = vec4(0.0);
        return;
    }

    // Soft outer border feathering across strip width.
    float edge_soft  = mix(0.08, 0.22, clamp(uEdgeSoftness, 0.0, 1.0));
    float outer_mask = smoothstep(0.0, edge_soft, v) * smoothstep(1.0, 1.0 - edge_soft, v);

    // ---- Layer 1: Sheer translucent organza veil with silky edge folds ----
    float wave_top = 0.21 + sin(s * 2.1 - uTime * uSpeed * 1.3) * uWave * 0.09
                   + (noise_a - 0.5) * uNoiseStrength * 0.16;
    float wave_bot = 0.79 + sin(s * 1.9 - uTime * uSpeed * 1.1 + 2.2) * uWave * 0.09
                   + (noise_b - 0.5) * uNoiseStrength * 0.16;
    float wave_mid = 0.50 + sin(s * 1.5 - uTime * uSpeed * 0.8 + 1.0) * uWave * 0.11;

    float fold_top = exp(-pow((v - wave_top) / 0.105, 2.0));
    float fold_bot = exp(-pow((v - wave_bot) / 0.105, 2.0));
    float fold_mid = exp(-pow((v - wave_mid) / 0.26, 2.0));

    // Sheer interior (~0.16) with slightly brighter, silkier upper/lower edge folds.
    float veil_body  = fold_mid * (0.14 + 0.14 * noise_a);
    float veil_edges = (fold_top + fold_bot) * (0.20 + 0.16 * noise_b);
    float veil_alpha = clamp((veil_body + veil_edges) * outer_mask, 0.0, 0.62);

    vec3 veil_rgb = mix(base_color, uColorTail, 0.28);
    // Subtle translucent highlight along the silky edge folds.
    vec3 edge_glow = mix(uColorMid, uColorHead, 0.45) * (fold_top + fold_bot)
                   * (0.18 + 0.12 * noise_b) * outer_mask;

    // ---- Layer 1.5: Sinuous deep-blue sine-wave satin ribbons ----
    // Primary bold S-curve ribbon + a thinner counter-phased companion ribbon,
    // with twist-modulated width (wider at crests, pinched at crossings) like
    // a 3D silk sash weaving through the lunar trail.
    float sine_freq    = 2.15 * tiling;
    float sine_phase_1 = s * sine_freq - uTime * uSpeed * 1.15;
    float sine_phase_2 = s * (sine_freq * 1.18) - uTime * uSpeed * 0.95 + 2.65;

    float amp_1 = clamp(0.16 + uWave * 0.42, 0.10, 0.34);
    float amp_2 = clamp(0.12 + uWave * 0.34, 0.08, 0.28);

    float y_band_1 = 0.50 + sin(sine_phase_1) * amp_1 + (noise_a - 0.5) * uNoiseStrength * 0.08;
    float y_band_2 = 0.50 + sin(sine_phase_2) * amp_2 + (noise_b - 0.5) * uNoiseStrength * 0.08;

    float twist_1 = 0.58 + 0.42 * abs(sin(sine_phase_1 + 0.45));
    float twist_2 = 0.50 + 0.50 * abs(cos(sine_phase_2));

    float half_w_1 = mix(0.085, 0.028, pow(u, 1.25)) * twist_1;
    float half_w_2 = mix(0.052, 0.016, pow(u, 1.30)) * twist_2;

    float d_band_1 = abs(v - y_band_1) / max(half_w_1, 0.004);
    float d_band_2 = abs(v - y_band_2) / max(half_w_2, 0.004);

    float body_1 = smoothstep(1.15, 0.15, d_band_1) * (0.72 + 0.28 * noise_a);
    float body_2 = smoothstep(1.15, 0.18, d_band_2) * (0.52 + 0.28 * noise_b);
    float rim_1  = exp(-d_band_1 * d_band_1 * 4.2) * twist_1;
    float rim_2  = exp(-d_band_2 * d_band_2 * 5.0) * twist_2;

    // Extra gradual time decay for the deep-blue sine-wave satin ribbons so
    // they dissolve softly into the background as they age.
    float band_time_fade = pow(life, 0.75) * smoothstep(1.0, 0.15, u);
    float band_mask      = clamp(body_1 * 0.68 + body_2 * 0.42, 0.0, 0.85)
                         * outer_mask * band_time_fade;

    vec3 deep_blue = mix(vec3(0.16, 0.44, 0.96), uColorTail, 0.45);
    vec3 sheen_col = mix(uColorMid, uColorHead, 0.45);
    vec3 band_rgb  = mix(
        deep_blue, vec3(0.24, 0.58, 1.00), clamp(rim_1 * 0.55 + rim_2 * 0.35, 0.0, 1.0)
    );

    float combined_alpha = clamp(veil_alpha + band_mask * (1.0 - veil_alpha * 0.65), 0.0, 0.88);
    veil_rgb   = mix(veil_rgb, band_rgb, clamp(band_mask / max(combined_alpha, 0.001), 0.0, 1.0));
    veil_alpha = combined_alpha;

    vec3 band_glow = (deep_blue * (body_1 * 0.32 + body_2 * 0.20)
                      + sheen_col * (rim_1 * 0.38 + rim_2 * 0.22))
                   * outer_mask * band_time_fade;

    // ---- Layer 2: Braided beaded starlight filaments (world-space circular pearls) ----
    int   strand_count = clamp(uStrands, 1, MAX_STRANDS);
    float ribbon_w     = max(uRibbonWidth, 0.08) * mix(1.0, 0.35, pow(u, 1.45));
    float bead_step    = 0.095 / tiling;

    vec3 glow_rgb = edge_glow + band_glow;

    for (int k = 0; k < MAX_STRANDS; ++k) {
        if (k >= strand_count)
            break;

        float fk = float(k);
        // Place outer strands gracefully along the top/bottom edges of the veil,
        // and intermediate strands gently weaving through the interior.
        float base_y;
        if (strand_count == 1) {
            base_y = 0.50;
        } else if (strand_count == 2) {
            base_y = (k == 0) ? 0.22 : 0.78;
        } else if (strand_count == 3) {
            base_y = (k == 0) ? 0.18 : ((k == 1) ? 0.78 : 0.44);
        } else {
            base_y = mix(0.16, 0.84, fk / float(strand_count - 1));
        }

        float phase    = fk * 2.0943951;
        float sway     = sin(s * (1.75 + 0.30 * fk) - uTime * uSpeed * 0.85 + phase)
                       * uWave * 0.12;
        sway          += (noise_a - 0.5) * uNoiseStrength * 0.10;
        float strand_y = clamp(base_y + sway, 0.06, 0.94);

        float dy_uv    = v - strand_y;
        float dy_world = dy_uv * ribbon_w;

        // Ultra-delicate continuous light filament connecting the beads.
        float thread_w = mix(0.0085, 0.0035, u);
        float thread   = exp(-pow(dy_world / max(thread_w, 0.001), 2.0)) * 0.24;

        // World-space evenly spaced circular glowing pearls along the curve.
        float bead_coord = (s + fk * 0.037) / bead_step - uTime * uSpeed * 0.35;
        float bead_cell  = floor(bead_coord);
        float bead_fx    = (fract(bead_coord) - 0.5) * bead_step;

        float rnd     = hash21(vec2(bead_cell, fk + 3.1));
        float twinkle = 0.72 + 0.28 * sin(uTime * 6.5 + rnd * 37.0);

        float bead_r    = mix(0.0145, 0.0060, u) * (0.85 + 0.30 * rnd);
        float bead_dist = length(vec2(bead_fx, dy_world)) / max(bead_r, 0.002);
        float bead_core = exp(-bead_dist * bead_dist * max(uCorePower, 0.8));
        float bead_halo = exp(-bead_dist * 1.55) * 0.36;

        // Bright white-cyan pearls near the head, cooling to azure toward the tail.
        float head_boost = mix(1.35, 0.45, u);
        vec3  pearl_col  = mix(uColorMid, vec3(0.96, 0.99, 1.00), mix(0.85, 0.30, u));
        vec3  thread_col = mix(uColorMid, uColorHead, 0.55);

        glow_rgb += pearl_col * (bead_core * 1.15 + bead_halo) * twinkle * head_boost;
        glow_rgb += thread_col * thread * head_boost;
    }

    // ---- Layer 3: Wide glowing stardust particle ribbon (two jittered world-space scales) ----
    vec2 wide_pos = vec2(s, (v - 0.5) * max(uRibbonWidth, 0.18));

    // Scale A: dense fine twinkling stardust specks spanning the full band width.
    float fine_step  = 0.028 / tiling;
    vec2  fine_p     = (wide_pos + vec2(-uTime * uSpeed * 0.14, 0.0)) / fine_step;
    vec2  fine_cell  = floor(fine_p);
    vec2  fine_frac  = fract(fine_p) - 0.5;
    vec2  fine_jit   = (hash22(fine_cell + 11.7) - 0.5) * 0.76;
    float fine_rnd   = hash21(fine_cell + 29.3);
    float fine_dist  = length(fine_frac - fine_jit);
    float fine_tw    = 0.45 + 0.55 * sin(uTime * 8.5 + fine_rnd * 53.0);
    float fine_r     = mix(0.06, 0.11, fine_rnd);
    float fine_spark = smoothstep(fine_r, 0.008, fine_dist)
                     * smoothstep(0.45, 0.88, fine_rnd) * fine_tw;

    // Scale B: medium glowing starlight motes with soft halo and slight parallax drift.
    float med_step  = 0.058 / tiling;
    vec2  med_p     = (wide_pos + vec2(-uTime * uSpeed * 0.24, 0.13)) / med_step;
    vec2  med_cell  = floor(med_p);
    vec2  med_frac  = fract(med_p) - 0.5;
    vec2  med_jit   = (hash22(med_cell + 47.1) - 0.5) * 0.74;
    float med_rnd   = hash21(med_cell + 73.9);
    float med_dist  = length(med_frac - med_jit);
    float med_tw    = 0.55 + 0.45 * sin(uTime * 6.0 + med_rnd * 41.0);
    float med_exist = smoothstep(0.58, 0.93, med_rnd);
    float med_core  = exp(-med_dist * med_dist * 110.0) * med_exist * med_tw;
    float med_halo  = exp(-med_dist * 11.0) * 0.26 * med_exist * med_tw;

    // Subtle milky starry-mist base tying the particles into a cohesive wide glowing band.
    float wide_band_shape = outer_mask * (0.55 + 0.45 * (0.5 * noise_a + 0.5 * noise_b));
    vec3  stardust_col    = mix(uColorMid, vec3(0.92, 0.98, 1.00), 0.72);
    glow_rgb += stardust_col * (fine_spark * 0.95 + med_core * 1.15 + med_halo) * wide_band_shape;
    glow_rgb += mix(uColorMid, uColorHead, 0.35) * 0.14 * wide_band_shape;

    // Gentle breathing pulse.
    float breath = 0.93 + 0.07 * sin(uTime * uBreathSpeed * 6.2831853 + s * 1.2);

    float final_veil_alpha = clamp(veil_alpha * envelope * breath * uGlobalAlpha, 0.0, 1.0);
    vec3  final_glow       = glow_rgb * envelope * breath * uGlowIntensity * uGlobalAlpha;

    if (uPremultiplied != 0) {
        // Premultiplied alpha: veil blends smoothly while beaded filaments glow additively.
        fragment_color = vec4(veil_rgb * final_veil_alpha + final_glow, final_veil_alpha);
    } else {
        float glow_lum = max(final_glow.r, max(final_glow.g, final_glow.b));
        float out_a    = clamp(final_veil_alpha + glow_lum * 0.70, 0.0, 1.0);
        vec3  out_rgb  = veil_rgb * (final_veil_alpha / max(out_a, 0.0001)) + final_glow;
        fragment_color = vec4(out_rgb, out_a);
    }
}
