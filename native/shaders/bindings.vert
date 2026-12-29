#version 450
layout(location=0) in vec2 position;
layout(location=1) in vec4 tint;
layout(set=0, binding=3, std140) uniform Transform { vec4 offset; } transform;
layout(location=0) out vec4 color;
void main() {
    gl_Position = vec4(position + transform.offset.xy, 0.0, 1.0);
    color = tint;
}
