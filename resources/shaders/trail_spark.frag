#version 330 core

in vec2  vUV;
in float vLifeRatio;

uniform sampler2D uSparkTex;
uniform vec3      uColorStart;
uniform vec3      uColorEnd;
uniform float     uGlobalAlpha;
uniform float     uLifePower;
uniform float     uTime;

out vec4 fragment_color;

// Additive spark / speed-line fragment: stretched along velocity by the
// billboard geometry. Uses a sharp bright core aligned with the leading edge
// and tints the hot highlight from uColorStart so both fire embers (warm) and
// celestial speed lines (icy blue-white) stay color-accurate.
void main()
{
    vec2  centered = vUV - 0.5;
    float dist     = length(centered) * 2.0;

    // Crisp tapered needle falloff: tight across the short axis, smooth along the streak.
    float radial = smoothstep(1.0, 0.0, dist);
    float core   = exp(-dist * dist * 4.5);
    float halo   = texture(uSparkTex, vUV).a;
    float mask   = radial * mix(0.55, 1.0, halo);

    // vLifeRatio: 1 = newborn, 0 = dead.
    float life = clamp(vLifeRatio, 0.0, 1.0);
    float age  = 1.0 - life;

    vec3 color     = mix(uColorStart, uColorEnd, age);
    vec3 hot_tint  = mix(uColorStart, vec3(1.0), 0.78);
    color         += hot_tint * core * 0.65;

    float twinkle = 0.85 + 0.15 * sin(uTime * 12.0 + vUV.x * 30.0);
    float fade    = pow(life, max(uLifePower, 0.0001));
    float alpha   = clamp((mask + core * 0.35) * fade * twinkle * uGlobalAlpha, 0.0, 1.0);
    fragment_color = vec4(color, alpha);
}
