#version 330 core

in vec2 vUV;
in float vLifeRatio;

out vec4 fragment_color;

void main()
{
    fragment_color = vec4(vUV, vLifeRatio, 1.0);
}