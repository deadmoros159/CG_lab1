#version 450

layout (location = 0) in vec3 in_position;
layout (location = 1) in vec3 in_normal;

layout (location = 0) out vec3 v_normal;

layout (binding = 0, std140) uniform Uniforms {
	mat4 model;
	mat4 view_projection;
};

void main() {
	gl_Position = view_projection * model * vec4(in_position, 1.0);
	v_normal = mat3(model) * in_normal;
}
