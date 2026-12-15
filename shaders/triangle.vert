#version 450
layout(location=0) in vec2 position;
layout(location=1) in vec3 color;
layout(location=2) in vec2 uv;
layout(location=0) out vec3 outColor;
layout(location=1) out vec2 outUv;
layout(push_constant) uniform Draw { vec2 offset; float depth; uint textureIndex; vec4 tint; vec2 scale; vec2 padding; } draw;
void main() { gl_Position=vec4(position*draw.scale+draw.offset,draw.depth,1);outColor=color;outUv=uv; }
