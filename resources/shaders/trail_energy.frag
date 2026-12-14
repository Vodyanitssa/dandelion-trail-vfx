#version 330 core

in vec2 vUV;
in float vLifeRatio;

uniform float uTime;
uniform vec3 uColorHead;
uniform vec3 uColorTail;
uniform float uSpeed;
uniform float uCorePower;
uniform float uEdgeSoftness;
uniform float uGlobalAlpha;

out vec4 fragment_color;

void main()
{
    float flow  = fract(vUV.x - uTime * uSpeed);
    float pulse = 1.0 - abs(2.0 * flow - 1.0);

    float center = 1.0 - abs(2.0 * vUV.y - 1.0);
    float core   = pow(clamp(center, 0.0, 1.0), uCorePower);

    float edge_distance = min(vUV.y, 1.0 - vUV.y);
    float edge_fade     = smoothstep(0.0, max(uEdgeSoftness, 0.0001), edge_distance);

    vec3 color = mix(uColorHead, uColorTail, vUV.x);
    color *= mix(0.65, 1.0, pulse);
    color += vec3(core) * 0.6;

    float alpha = uGlobalAlpha * vLifeRatio * edge_fade;
    alpha *= mix(0.7, 1.0, core);
    alpha  = clamp(alpha, 0.0, 1.0);

    fragment_color = vec4(color, alpha);
}