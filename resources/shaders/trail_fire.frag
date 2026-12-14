#version 330 core

in vec2 vUV;
in float vLifeRatio;

uniform float     uTime;
uniform sampler2D uNoiseTex;
uniform float     uNoiseScale;
uniform float     uNoiseStrength;
uniform float     uDissolve;
uniform vec3      uColorHot;
uniform vec3      uColorCool;

out vec4 fragment_color;

void main()
{
    vec2 base_uv = vUV * uNoiseScale + vec2(uTime * 0.05);
    vec2 noise   = texture(uNoiseTex, base_uv).rg;

    vec2  distort_uv  = vUV + (noise - 0.5) * uNoiseStrength;
    float noise_value = texture(uNoiseTex, distort_uv * uNoiseScale + vec2(uTime * 0.05)).r;

    float threshold = uDissolve + (1.0 - vLifeRatio) * 0.5;
    float mask      = smoothstep(threshold - 0.05, threshold + 0.05, noise_value);
    float edge      = smoothstep(threshold + 0.05, threshold + 0.25, noise_value);

    vec3  color = mix(uColorHot, uColorCool, edge);
    float alpha = clamp(mask * vLifeRatio, 0.0, 1.0);

    fragment_color = vec4(color, alpha);
}