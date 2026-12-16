#version 330 core

in vec2  vUV;
in float vLifeRatio;

uniform sampler2D uGlowTex;
uniform vec3      uColorStart;
uniform vec3      uColorEnd;
uniform float     uLifePower;
uniform float     uGlobalAlpha;
uniform float     uTime;

out vec4 fragment_color;

void main()
{
    float glow = texture(uGlowTex, vUV).a;

    vec3  color = mix(uColorStart, uColorEnd, 1.0 - vLifeRatio);
    float fade  = pow(clamp(vLifeRatio, 0.0, 1.0), uLifePower);
    float pulse = 0.85 + 0.15 * sin(uTime * 5.0 + vLifeRatio * 8.0);
    float alpha = clamp(glow * fade * uGlobalAlpha * pulse, 0.0, 1.0);

    fragment_color = vec4(color, alpha);
}
