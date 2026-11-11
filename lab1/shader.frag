#version 450

layout (location = 0) in vec3 v_normal;
layout (location = 0) out vec4 out_color;

void main() {
	vec3 n = normalize(v_normal);
	vec3 light = normalize(vec3(0.4, 0.7, -1.0));
	float diffuse = max(dot(n, light), 0.0);
	vec3 base = vec3(0.75, 0.82, 0.95);
	out_color = vec4(base * (0.25 + 0.75 * diffuse), 1.0);
}
