#version 460
// banjo-dk ubo=0x0 ssbo=0x0 tex=0 vin=0
// SwitchLsfgSceneOnly (gpu/scene_only.inl): one rectangle of the interface's an instance, a strip of four corners. The rectangles are written after
// the list is recorded (in clip space; the pixel shader goes by gl_FragCoord), those that are not needed with no size.
layout(location = 0) in vec4 corners; // left, top, right, bottom
out gl_PerVertex { vec4 gl_Position; };
void main()
{
    gl_Position = vec4((gl_VertexID & 1) == 0 ? corners.x : corners.z, (gl_VertexID & 2) == 0 ? corners.y : corners.w, 0.0, 1.0);
}
