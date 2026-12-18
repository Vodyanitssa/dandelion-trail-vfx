#version 330 core

in vec2  vUV;
in float vLifeRatio;

uniform vec3  uColorStart;
uniform vec3  uColorEnd;
uniform float uLifePower;
uniform float uGlobalAlpha;
uniform float uTime;
uniform float uInnerOffset;
uniform float uInnerRadius;
uniform int   uPhaseAnim;

out vec4 fragment_color;

// Columbina lunar phase billboard:
//   * When uPhaseAnim != 0, the moon evolves continuously with particle age:
//     Full Moon -> Gibbous -> Half Moon -> Thin Waning Crescent, with a soft
//     celestial halo and faint dark-side earthshine silhouette.
//   * When uPhaseAnim == 0, uses the manual uInnerOffset / uInnerRadius cutout.
void main()
{
    vec2  p = vUV * 2.0 - 1.0;
    float r = length(p);
    if (r >= 1.0) {
        fragment_color = vec4(0.0);
        return;
    }

    float life = clamp(vLifeRatio, 0.0, 1.0);
    float age  = 1.0 - life;

    // Leave generous margin inside the [-1, 1] quad so the soft halo never clips.
    float outer_r = 0.56;
    float inner_r;
    vec2  shadow_center;

    if (uPhaseAnim != 0) {
        // Hold a luminous full moon briefly at birth, then steadily wane into
        // a razor-thin crescent toward the end of the particle lifetime.
        float phase  = smoothstep(0.08, 0.90, age);
        float offset = mix(outer_r * 2.15, outer_r * 0.24, phase);
        inner_r      = outer_r * mix(0.92, 1.02, phase);
        // Slightly tilted celestial eclipse direction.
        shadow_center = vec2(offset, offset * 0.16);
    } else {
        inner_r       = clamp(uInnerRadius * 1.45, 0.05, outer_r * 1.10);
        float offset  = clamp(uInnerOffset * 1.45, 0.0, outer_r * 1.80);
        shadow_center = vec2(offset, 0.0);
    }

    float d_outer = r - outer_r;
    float d_inner = length(p - shadow_center) - inner_r;

    // Crisp anti-aliased lunar disc and lit-side mask.
    float disc = smoothstep(0.032, -0.032, d_outer);
    float lit  = smoothstep(-0.042, 0.042, d_inner);
    float body = disc * lit;

    // Faint dark-side silhouette (earthshine) + delicate rim so waning moons
    // still read as complete lunar spheres against the dark sky.
    float dark_side  = disc * (1.0 - lit);
    float outer_ring = smoothstep(0.055, 0.0, abs(d_outer));
    float earthshine = dark_side * (0.12 + 0.08 * life) + outer_ring * (1.0 - lit) * 0.22;

    // Subtle bright crescent highlight along the terminator edge.
    float rim = smoothstep(0.075, 0.0, abs(d_inner)) * disc * 0.32;

    // Soft outer bloom halo that vanishes smoothly before the quad border.
    float quad_fade = smoothstep(1.0, 0.72, r);
    float halo_base = exp(-max(d_outer, 0.0) * 5.2) * quad_fade;
    float halo_bias = mix(0.65, 1.0, smoothstep(-0.25, 0.35, d_inner));
    float halo      = halo_base * halo_bias * mix(0.58, 0.24, age);

    vec3 lit_color = mix(uColorStart, uColorEnd, smoothstep(0.0, 0.85, age));
    // Pure icy-white core on the lit lunar face.
    vec3 core_color = lit_color + vec3(0.32, 0.40, 0.48) * (1.0 - 0.45 * age);
    vec3 dark_color = uColorEnd * 0.65;

    float lit_mask = clamp(body * 0.96 + rim + halo, 0.0, 1.0);
    vec3  color    = core_color * lit_mask + dark_color * earthshine;
    float mask     = clamp(lit_mask + earthshine, 0.0, 1.0);

    // Keep moons readable through most of their phase progression, then fade cleanly.
    float fade    = pow(life, max(uLifePower * 0.55, 0.25));
    float twinkle = 0.92 + 0.08 * sin(uTime * 5.5 + age * 6.0);
    float alpha   = clamp(mask * fade * twinkle * uGlobalAlpha, 0.0, 1.0);

    fragment_color = vec4(color, alpha);
}
