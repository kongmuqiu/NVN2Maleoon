#version 450
layout(set=0,binding=2) uniform sampler2D pattern;
layout(location=0) in vec4 mask;
layout(location=0) out vec4 result;
void main() {
    result=textureLod(pattern,gl_FragCoord.xy/vec2(64.0,32.0),0.0)*mask;
}
