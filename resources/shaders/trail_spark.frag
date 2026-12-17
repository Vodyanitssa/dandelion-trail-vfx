#version 330 core

in vec2 vUV;
in float vLifeRatio;

uniform sampler2D uSparkTex;
uniform vec3      uColorStart;
uniform vec3      uColorEnd;
uniform float     uGlobalAlpha;
uniform float     uLifePower;
uniform float     uTime;

out vec4 fragment_color;

// 火星片元：加法混合下的细小圆点。沿速度方向已由几何拉伸成长条火星，
// 这里用径向衰减把它收成中心最亮的细圆点，颜色由橙黄冷却到暗红。
void main()
{
    vec2  centered = vUV - 0.5;
    float dist     = length(centered) * 2.0;

    // 径向硬衰减：中心 1 -> 边缘 0，构成细圆点而非方块。
    float point = smoothstep(1.0, 0.0, dist);
    // 叠加光晕纹理 alpha，进一步柔化边缘。
    float halo  = texture(uSparkTex, vUV).a;
    float mask  = point * mix(0.5, 1.0, halo);

    // vLifeRatio: 1 = 新生，0 = 死亡。
    float life = clamp(vLifeRatio, 0.0, 1.0);
    float age  = 1.0 - life;

    // 颜色随寿命冷却：新生橙黄，末尾暗红。
    vec3 color = mix(uColorStart, uColorEnd, age);
    // 核心叠加白热高光（加法混合下会更亮）。
    color += vec3(0.55, 0.45, 0.30) * smoothstep(0.55, 0.0, dist);

    // 轻微闪烁让火星活跃。
    float twinkle = 0.8 + 0.2 * sin(uTime * 12.0 + vUV.x * 30.0);

    float fade  = pow(life, max(uLifePower, 0.0001));
    float alpha = mask * fade * twinkle * uGlobalAlpha;
    fragment_color = vec4(color, clamp(alpha, 0.0, 1.0));
}
