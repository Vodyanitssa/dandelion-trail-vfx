#version 330 core

in vec2 vUV;
in float vLifeRatio;

uniform float     uTime;
uniform sampler2D uNoiseTex;
uniform float     uNoiseScale;
uniform float     uNoiseStrength;
uniform float     uDissolve;
uniform vec3      uColorHot;
uniform float     uFlowSpeed;
uniform float     uTiling;
uniform float     uCorePower;
uniform float     uEdgeSoftness;
uniform float     uGlowIntensity;
uniform float     uGlobalAlpha;
uniform float     uLifePower;

out vec4 fragment_color;

float noise1(vec2 p)
{
    return texture(uNoiseTex, p).r;
}

// 三个倍频的湍流，叠加出大尺度翻涌与细碎扰动。
float fbm(vec2 p)
{
    float value     = 0.0;
    float amplitude = 0.5;
    for (int i = 0; i < 3; ++i) {
        value += amplitude * noise1(p);
        p = p * 2.02 + vec2(17.3, 9.1);
        amplitude *= 0.5;
    }
    return value;
}

void main()
{
    // u = 0 为头部（贴模型/发射源），u = 1 为尾部；火焰由头部向尾部扩散。
    float u    = vUV.x;
    float life = clamp(vLifeRatio, 0.0, 1.0);

    // spread: 头部 1 -> 尾部 0；away: 离头部距离，用于控制尾部形态显现程度。
    float spread = pow(life, max(uLifePower, 0.0001) * 0.5);
    float away   = 1.0 - spread;

    float lateral = clamp(1.0 - abs(2.0 * vUV.y - 1.0), 0.0, 1.0);
    float rim     = smoothstep(0.0, max(uEdgeSoftness, 0.0001), min(vUV.y, 1.0 - vUV.y));

    float adv = u * max(uTiling, 0.05) - uTime * uFlowSpeed * 0.3;
    float ns  = uNoiseScale * 0.5;

    // 主湍流：低频大团翻涌，构成火焰整体轮廓。
    vec2  fq   = vec2(adv * 1.6, vUV.y * 1.4) * ns;
    vec2  warp = vec2(
                    fbm(fq + vec2(0.0, uTime * 0.10)),
                    fbm(fq + vec2(2.7, -uTime * 0.08))
                ) - 0.5;
    float flame   = fbm(fq + warp * 0.5);
    float flame_n = (flame - 0.4375) * 2.0;

    // 边缘抖动：沿长度变化的横向偏移，让火焰轮廓呈毛糙火舌而非平滑条带。
    float edge_jit    = (fbm(vec2(adv * 2.6 * ns, vUV.y * 0.7 * ns) + vec2(0.0, uTime * 0.15))
                         - 0.4375) * 2.0;
    float lateral_eff = clamp(lateral + edge_jit * away * uNoiseStrength * 2.0, 0.0, 1.0);
    float body        = pow(smoothstep(0.0, 1.0, lateral_eff), max(uCorePower * 0.3, 0.15));

    // 连续火体：头部几乎不受噪声影响，保持整片炽热。
    float temp = spread * body * (1.0 + flame_n * uNoiseStrength * (0.2 + 0.8 * away) * 1.5);

    // 纵向火舌：沿宽度方向分股、沿长度方向拉长；仅在远离头部处显现。
    float strand      = fbm(vec2(adv * 0.9 * ns, vUV.y * 3.2 * ns) + vec2(0.0, -uTime * 0.25));
    float strand_mix  = clamp(away * 1.1, 0.0, 1.0);
    temp *= mix(1.0, smoothstep(0.30, 0.60, strand), strand_mix);

    // 末端镂空：尾部按湍流真正打洞，使火舌之间露出空隙并断裂。
    float erode = smoothstep(0.30, 0.72, flame + (away - 0.5) * 0.25);
    temp *= 1.0 - erode * strand_mix;
    temp = clamp(temp, 0.0, 1.0);

    // 手动烧除：dissolve 为 0 时完全不侵蚀，拉高后按湍流阈值烧出空洞。
    float burn = (uDissolve <= 0.0001)
                     ? 1.0
                     : smoothstep(uDissolve * 1.1, uDissolve * 1.1 + 0.06, flame);
    temp *= burn;

    // 黑体式色阶（三段）：尾部深红余烬 -> 中段明橙 -> 头部白黄热核。
    vec3 ember      = vec3(0.22, 0.015, 0.00);
    vec3 mid_orange = uColorHot;
    vec3 white_hot  = vec3(1.00, 0.93, 0.72);
    vec3 color      = mix(ember, mid_orange, smoothstep(0.08, 0.50, temp));
    color           = mix(color, white_hot, smoothstep(0.62, 0.95, temp));

    // 头部高亮核心叠加超亮增益：加色混合下形成白炽发光。若管线日后接入
    // HDR/Bloom，这里超过 1.0 的分量会被亮部提取放大。
    color *= 1.0 + uGlowIntensity * smoothstep(0.55, 1.0, temp) * smoothstep(0.3, 1.0, lateral);

    // 沿长度方向：尾部额外降低透明度，让火舌末端自然破碎消散。
    float tail_fade = mix(1.0, 0.55, smoothstep(0.6, 1.0, u));

    float alpha = temp * rim * tail_fade * uGlobalAlpha;
    alpha = clamp(alpha, 0.0, 1.0);

    fragment_color = vec4(color, alpha);
}
