#version 450
#extension GL_EXT_nonuniform_qualifier : require
layout(location=0) in vec3 color;
layout(location=1) in vec2 uv;
layout(location=0) out vec4 outColor;
layout(set=0,binding=0) uniform texture2D textures[];
layout(set=0,binding=1) uniform sampler textureSampler;
layout(push_constant) uniform Draw { vec2 offset; float depth; uint textureIndex; vec4 tint; vec2 scale; vec2 padding; } draw;
void main() { outColor=vec4(color,1)*draw.tint*texture(sampler2D(textures[nonuniformEXT(draw.textureIndex)],textureSampler),uv); }
