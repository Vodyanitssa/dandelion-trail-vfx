#version 330 core

in vec2 vUV;
in float vLifeRatio;

uniform sampler2D uSmokeTex;
uniform vec3      uColorStart;
uniform vec3      uColorEnd;
uniform float     uGlobalAlpha;
uniform float     uLifePower;
uniform float     uTime;

out vec4 fragment_color;

// 烟雾片元：常规 Alpha 混合，靠柔和的圆形遮罩维持体积遮挡感。
// 颜色随寿命由深灰过渡到暗红余烬色，透明度先淡入后平滑衰减。
void main()
{
    // 圆形遮罩：中心 (0.5,0.5) 不透明，边缘柔和淡出到 0。
    float radial = smoothstep(0.5, 0.08, length(vUV - 0.5));
    // 叠加柔和光晕纹理的 alpha，让烟团边缘呈棉絮状而非硬边。
    float puff = texture(uSmokeTex, vUV).a;
    float mask = radial * mix(0.65, 1.0, puff);

    // vLifeRatio: 1 = 新生，0 = 死亡。
    float life = clamp(vLifeRatio, 0.0, 1.0);
    float age  = 1.0 - life;

    // 烟团刚出生时快速淡入，避免突然冒出。
    float born = smoothstep(0.0, 0.18, age);
    // 之后随寿命平滑衰减，life_power 越大尾段消散越慢。
    float fade = pow(life, max(uLifePower, 0.0001));

    // 颜色：年轻偏深灰，年老偏暗红余烬。
    vec3 color = mix(uColorStart, uColorEnd, age);

    // 缓慢的整体明暗呼吸，让烟团有翻涌感。
    float breath = 0.9 + 0.1 * sin(uTime * 1.7 + vUV.x * 6.0 + vUV.y * 4.0);
    color *= breath;

    float alpha = mask * fade * born * uGlobalAlpha;
    fragment_color = vec4(color, clamp(alpha, 0.0, 1.0));
}
