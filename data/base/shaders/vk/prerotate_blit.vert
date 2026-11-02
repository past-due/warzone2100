#version 450

#include "wz_clip_space.glsl"

// Vulkan surface pre-rotation (Android): draws the frame, rendered at the window's (current
// orientation) size, rotated into a swapchain image in the display's natural orientation.
// Used by the backend itself (lib/ivis_opengl/vk/prerotation_presenter.cpp), not by the render graph.

layout(push_constant) uniform PushConstants {
	int rotation;	// clockwise degrees the content must be rotated by: 0, 90, 180 or 270
} pc;

layout(location = 0) out vec2 sourceCoords;

void main()
{
	// Fullscreen triangle: t is (0,0) at the top-left corner of the output image and (1,1) at its bottom-right
	vec2 t = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));

	// Where an output position comes from in the source image (inverse of the clockwise rotation)
	if (pc.rotation == 90)
	{
		sourceCoords = vec2(t.y, 1.0 - t.x);
	}
	else if (pc.rotation == 180)
	{
		sourceCoords = vec2(1.0 - t.x, 1.0 - t.y);
	}
	else if (pc.rotation == 270)
	{
		sourceCoords = vec2(1.0 - t.y, t.x);
	}
	else
	{
		sourceCoords = t;
	}

	gl_Position = vec4(t * 2.0 - 1.0, 0.0, 1.0);
	gl_Position = wzFinalizeClip(gl_Position);
}
