#version 450

// Red from texture 0 and green from texture 7, each scaled by a parameter; blue from the last parameter plus the render origin's x / 4096.
layout(set = 1, binding = 0) uniform sampler2D first;
layout(set = 1, binding = 7) uniform sampler2D last;
layout(set = 1, binding = 8) uniform sampler2D parameters;

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

void main()
{
	outColor = vec4(texture(first, uv).r * texelFetch(parameters, ivec2(0, 0), 0).x,
		texture(last, uv).r * texelFetch(parameters, ivec2(0, 0), 0).y,
		texelFetch(parameters, ivec2(7, 0), 0).w + texelFetch(parameters, ivec2(8, 0), 0).x / 4096.0, 1.0);
}
