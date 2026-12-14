#version 330 core

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec2 aUV;
layout (location = 2) in float aLifeRatio;

uniform mat4 view_projection;
uniform mat4 model;

out vec2 vUV;
out float vLifeRatio;

void main()
{
    gl_Position = view_projection * model * vec4(aPos, 1.0);
    vUV = aUV;
    vLifeRatio = aLifeRatio;
}