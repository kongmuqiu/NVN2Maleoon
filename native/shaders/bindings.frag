#version 450
layout(location=0) in vec4 color;
layout(set=1, binding=1, std140) uniform Material { vec4 value; } material;
layout(set=1, binding=5, std140) uniform Mask { vec4 channels; } mask;
layout(location=0) out vec4 result;
void main() {
    result = color * material.value * mask.channels;
}
