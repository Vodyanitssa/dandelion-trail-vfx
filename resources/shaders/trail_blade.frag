#version 330 core

in vec2 vUV;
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
uniform sampler2D uNoiseTex;
uniform float     uNoiseScale;
uniform float     uNoiseStrength;

out vec4 fragment_color;

void main()
{
    // 横向归一化坐标：边缘为 0，中线为 1。
    float center = 1.0 - abs(2.0 * vUV.y - 1.0);

    // 核心亮线：中线处快速收窄的高亮，构成光刃的锐利中轴。
    float core = pow(clamp(center, 0.0, 1.0), max(uCorePower, 0.0001));

    // 边缘辉光：靠近两侧边缘柔和衰减到 0，形成冷色外发光。
    float edge_distance = min(vUV.y, 1.0 - vUV.y);
    float rim           = smoothstep(0.0, max(uEdgeSoftness, 0.0001), edge_distance);

    // 沿长度方向推进的能量脉冲。
    float flow  = fract(vUV.x - uTime * uSpeed);
    float pulse = 1.0 - abs(2.0 * flow - 1.0);

    // 内部湍流：噪声沿长度方向流动，让能量体内部明暗翻涌。
    vec2  noise_uv = vec2(vUV.x * uNoiseScale - uTime * 0.15, vUV.y * uNoiseScale);
    float turb     = texture(uNoiseTex, noise_uv).r;
    float turb_mod = mix(0.6, 1.4, turb);

    // 三段色带：头 -> 中 -> 尾，比双色过渡更丰富。
    float u     = vUV.x;
    vec3  color = (u < 0.5) ? mix(uColorHead, uColorMid, u * 2.0)
                            : mix(uColorMid, uColorTail, (u - 0.5) * 2.0);

    // 核心叠加冷白高光，让中轴更亮更锐。
    vec3 core_color = vec3(0.85, 0.97, 1.0);
    color = mix(color, core_color, core * 0.8);

    // 流动让整体亮度轻微起伏，模拟能量推进。
    color *= mix(0.75, 1.15, pulse);
    // 湍流主要作用于条带内部，避免边缘噪声过硬。
    color *= mix(1.0, turb_mod, clamp(uNoiseStrength * rim, 0.0, 1.0));
    // 边缘叠加冷青辉光。
    color += vec3(0.10, 0.55, 0.85) * rim * 0.25;

    // 整体呼吸：亮度与透明度随时间低频脉动。
    float breath = 0.88 + 0.12 * sin(uTime * uBreathSpeed * 6.2831853);
    color *= breath;

    // 透明度：寿命衰减 * 边缘软化 * 核心增强 * 呼吸。
    float alpha = uGlobalAlpha * vLifeRatio * rim;
    alpha *= mix(0.75, 1.0, core);
    alpha *= breath;
    alpha  = clamp(alpha, 0.0, 1.0);

    fragment_color = vec4(color, alpha);
}
