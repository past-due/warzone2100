#version 450

// See prerotate_blit.vert

layout(set = 0, binding = 0) uniform sampler2D sourceImage;

layout(location = 0) in vec2 sourceCoords;

layout(location = 0) out vec4 outColor;

void main()
{
	// 1:1 texel mapping (only the orientation changes), so nearest sampling copies texels exactly
	outColor = texture(sourceImage, sourceCoords);
}
