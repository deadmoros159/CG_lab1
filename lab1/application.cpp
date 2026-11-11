#include "application.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <vector>

#include <imgui.h>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

namespace application {
namespace {

struct vec3 {
	float x, y, z;
};

struct mat4 {
	float m[16]{};
};

struct Vertex {
	vec3 position;
	vec3 normal;
};

struct Uniforms {
	mat4 model;
	mat4 view_projection;
};

struct Mesh {
	VkBuffer vertex_buffer = VK_NULL_HANDLE;
	VmaAllocation vertex_allocation = VK_NULL_HANDLE;
	VkBuffer index_buffer = VK_NULL_HANDLE;
	VmaAllocation index_allocation = VK_NULL_HANDLE;
	uint32_t index_count = 0;
	uint32_t vertex_count = 0;
};

mat4 identity() {
	mat4 r{};
	r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
	return r;
}

mat4 mul(const mat4& a, const mat4& b) {
	mat4 r{};
	for (int col = 0; col < 4; ++col) {
		for (int row = 0; row < 4; ++row) {
			float sum = 0.0f;
			for (int k = 0; k < 4; ++k) {
				sum += a.m[k * 4 + row] * b.m[col * 4 + k];
			}
			r.m[col * 4 + row] = sum;
		}
	}
	return r;
}

mat4 translation(vec3 t) {
	mat4 r = identity();
	r.m[12] = t.x;
	r.m[13] = t.y;
	r.m[14] = t.z;
	return r;
}

mat4 scaling(vec3 s) {
	mat4 r{};
	r.m[0] = s.x;
	r.m[5] = s.y;
	r.m[10] = s.z;
	r.m[15] = 1.0f;
	return r;
}

mat4 rotation_axis(vec3 axis, float radians) {
	const float len = std::sqrt(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
	axis.x /= len;
	axis.y /= len;
	axis.z /= len;

	const float c = std::cos(radians);
	const float s = std::sin(radians);
	const float ic = 1.0f - c;

	mat4 r = identity();
	r.m[0] = axis.x * axis.x * ic + c;
	r.m[1] = axis.x * axis.y * ic + axis.z * s;
	r.m[2] = axis.x * axis.z * ic - axis.y * s;
	r.m[4] = axis.y * axis.x * ic - axis.z * s;
	r.m[5] = axis.y * axis.y * ic + c;
	r.m[6] = axis.y * axis.z * ic + axis.x * s;
	r.m[8] = axis.z * axis.x * ic + axis.y * s;
	r.m[9] = axis.z * axis.y * ic - axis.x * s;
	r.m[10] = axis.z * axis.z * ic + c;
	return r;
}

mat4 perspective(float fov_deg, float aspect, float near_plane, float far_plane) {
	const float cot = 1.0f / std::tan(fov_deg * float(M_PI) / 360.0f);
	mat4 r{};
	r.m[0] = cot / aspect;
	r.m[5] = cot;
	r.m[10] = far_plane / (far_plane - near_plane);
	r.m[11] = 1.0f;
	r.m[14] = (-near_plane * far_plane) / (far_plane - near_plane);
	return r;
}

mat4 orthographic(float width, float height, float near_plane, float far_plane) {
	mat4 r{};
	r.m[0] = 2.0f / width;
	r.m[5] = 2.0f / height;
	r.m[10] = 1.0f / (far_plane - near_plane);
	r.m[14] = -near_plane / (far_plane - near_plane);
	r.m[15] = 1.0f;
	return r;
}

float to_radians(float degrees) {
	return degrees * float(M_PI) / 180.0f;
}

bool create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, const void* data,
		VkBuffer& buffer, VmaAllocation& allocation, void** mapped_out = nullptr) {
	auto& ctx = graphics::internal::context;

	const VkBufferCreateInfo buffer_info{
		.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
		.size = size,
		.usage = usage,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
	};

	const VmaAllocationCreateInfo alloc_info{
		.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
			VMA_ALLOCATION_CREATE_MAPPED_BIT,
		.usage = VMA_MEMORY_USAGE_AUTO,
	};

	VmaAllocationInfo mapped{};
	if (vmaCreateBuffer(ctx.allocator, &buffer_info, &alloc_info, &buffer, &allocation, &mapped) != VK_SUCCESS) {
		std::cerr << "Failed to create Vulkan buffer\n";
		return false;
	}

	if (data != nullptr) {
		std::memcpy(mapped.pMappedData, data, static_cast<size_t>(size));
	}
	if (mapped_out != nullptr) {
		*mapped_out = mapped.pMappedData;
	}
	return true;
}

VkShaderModule load_shader(const char* path) {
	std::ifstream file(path, std::ios::binary | std::ios::ate);
	if (!file) {
		std::cerr << "Failed to open shader file: " << path << '\n';
		return VK_NULL_HANDLE;
	}

	const size_t size = static_cast<size_t>(file.tellg());
	std::vector<uint32_t> code(size / sizeof(uint32_t));
	file.seekg(0);
	file.read(reinterpret_cast<char*>(code.data()), static_cast<std::streamsize>(size));

	const VkShaderModuleCreateInfo info{
		.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
		.codeSize = size,
		.pCode = code.data(),
	};

	VkShaderModule module = VK_NULL_HANDLE;
	if (vkCreateShaderModule(graphics::internal::context.device, &info, nullptr, &module) != VK_SUCCESS) {
		std::cerr << "Failed to create shader module: " << path << '\n';
		return VK_NULL_HANDLE;
	}
	return module;
}

Mesh create_uv_sphere(float radius, uint32_t stacks, uint32_t slices) {
	std::vector<Vertex> vertices;
	vertices.reserve((stacks + 1) * (slices + 1));

	for (uint32_t stack = 0; stack <= stacks; ++stack) {
		const float v = float(stack) / float(stacks);
		const float phi = float(M_PI) * v;
		const float sin_phi = std::sin(phi);
		const float cos_phi = std::cos(phi);

		for (uint32_t slice = 0; slice <= slices; ++slice) {
			const float u = float(slice) / float(slices);
			const float theta = 2.0f * float(M_PI) * u;

			vec3 position{
				radius * sin_phi * std::cos(theta),
				radius * cos_phi,
				radius * sin_phi * std::sin(theta),
			};
			vertices.push_back(Vertex{.position = position, .normal = {
				position.x / radius, position.y / radius, position.z / radius
			}});
		}
	}

	std::vector<uint32_t> indices;
	const uint32_t stride = slices + 1;
	for (uint32_t stack = 0; stack < stacks; ++stack) {
		for (uint32_t slice = 0; slice < slices; ++slice) {
			const uint32_t i0 = stack * stride + slice;
			const uint32_t i1 = i0 + stride;
			const uint32_t i2 = i0 + 1;
			const uint32_t i3 = i1 + 1;
			indices.push_back(i0);
			indices.push_back(i2);
			indices.push_back(i3);
			indices.push_back(i0);
			indices.push_back(i3);
			indices.push_back(i1);
		}
	}

	Mesh mesh{};
	mesh.vertex_count = uint32_t(vertices.size());
	mesh.index_count = uint32_t(indices.size());

	create_buffer(vertices.size() * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
		vertices.data(), mesh.vertex_buffer, mesh.vertex_allocation);
	create_buffer(indices.size() * sizeof(uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
		indices.data(), mesh.index_buffer, mesh.index_allocation);
	return mesh;
}

Mesh sphere{};

VkShaderModule vert_module = VK_NULL_HANDLE;
VkShaderModule frag_module = VK_NULL_HANDLE;

VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
VkDescriptorPool descriptor_pool = VK_NULL_HANDLE;
VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
VkPipeline pipeline = VK_NULL_HANDLE;

VkBuffer uniform_buffer = VK_NULL_HANDLE;
VmaAllocation uniform_allocation = VK_NULL_HANDLE;
void* uniform_mapped = nullptr;

vec3 position{0.0f, 0.0f, 0.0f};
vec3 rotation_deg{0.0f, 0.0f, 0.0f};
vec3 scale{1.0f, 1.0f, 1.0f};
bool use_ortho = false;
float fov = 60.0f;
float ortho_size = 4.0f;
vec3 camera_position{0.0f, 0.0f, -5.0f};

} // namespace

bool initialize() {
	auto& ctx = graphics::internal::context;

	vert_module = load_shader("./shaders/shader.vert.spv");
	frag_module = load_shader("./shaders/shader.frag.spv");
	if (vert_module == VK_NULL_HANDLE || frag_module == VK_NULL_HANDLE) {
		return false;
	}

	const VkDescriptorSetLayoutBinding binding{
		.binding = 0,
		.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
		.descriptorCount = 1,
		.stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
	};

	const VkDescriptorSetLayoutCreateInfo layout_info{
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
		.bindingCount = 1,
		.pBindings = &binding,
	};
	if (vkCreateDescriptorSetLayout(ctx.device, &layout_info, nullptr, &set_layout) != VK_SUCCESS) {
		std::cerr << "Failed to create descriptor set layout\n";
		return false;
	}

	const VkDescriptorPoolSize pool_size{
		.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
		.descriptorCount = 1,
	};
	const VkDescriptorPoolCreateInfo pool_info{
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
		.maxSets = 1,
		.poolSizeCount = 1,
		.pPoolSizes = &pool_size,
	};
	if (vkCreateDescriptorPool(ctx.device, &pool_info, nullptr, &descriptor_pool) != VK_SUCCESS) {
		std::cerr << "Failed to create descriptor pool\n";
		return false;
	}

	if (!create_buffer(sizeof(Uniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, nullptr,
			uniform_buffer, uniform_allocation, &uniform_mapped)) {
		return false;
	}

	VkDescriptorSetAllocateInfo alloc_info{
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
		.descriptorPool = descriptor_pool,
		.descriptorSetCount = 1,
		.pSetLayouts = &set_layout,
	};
	if (vkAllocateDescriptorSets(ctx.device, &alloc_info, &descriptor_set) != VK_SUCCESS) {
		std::cerr << "Failed to allocate descriptor set\n";
		return false;
	}

	const VkDescriptorBufferInfo buffer_info{
		.buffer = uniform_buffer,
		.offset = 0,
		.range = sizeof(Uniforms),
	};
	const VkWriteDescriptorSet write{
		.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
		.dstSet = descriptor_set,
		.dstBinding = 0,
		.dstArrayElement = 0,
		.descriptorCount = 1,
		.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
		.pBufferInfo = &buffer_info,
	};
	vkUpdateDescriptorSets(ctx.device, 1, &write, 0, nullptr);

	const VkPipelineLayoutCreateInfo pipeline_layout_info{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
		.setLayoutCount = 1,
		.pSetLayouts = &set_layout,
	};
	if (vkCreatePipelineLayout(ctx.device, &pipeline_layout_info, nullptr, &pipeline_layout) != VK_SUCCESS) {
		std::cerr << "Failed to create pipeline layout\n";
		return false;
	}

	const VkPipelineShaderStageCreateInfo stages[] = {
		{
			.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
			.stage = VK_SHADER_STAGE_VERTEX_BIT,
			.module = vert_module,
			.pName = "main",
		},
		{
			.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
			.stage = VK_SHADER_STAGE_FRAGMENT_BIT,
			.module = frag_module,
			.pName = "main",
		},
	};

	const VkVertexInputBindingDescription vertex_binding{
		.binding = 0,
		.stride = sizeof(Vertex),
		.inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
	};
	const VkVertexInputAttributeDescription vertex_attrs[] = {
		{.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(Vertex, position)},
		{.location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(Vertex, normal)},
	};
	const VkPipelineVertexInputStateCreateInfo vertex_input{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
		.vertexBindingDescriptionCount = 1,
		.pVertexBindingDescriptions = &vertex_binding,
		.vertexAttributeDescriptionCount = 2,
		.pVertexAttributeDescriptions = vertex_attrs,
	};

	const VkPipelineInputAssemblyStateCreateInfo input_assembly{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
		.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
	};

	const VkPipelineRasterizationStateCreateInfo raster{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
		.polygonMode = VK_POLYGON_MODE_FILL,
		.cullMode = VK_CULL_MODE_NONE,
		.frontFace = VK_FRONT_FACE_CLOCKWISE,
		.lineWidth = 1.0f,
	};

	const VkPipelineMultisampleStateCreateInfo multisample{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
		.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
	};

	VkViewport viewport{
		.x = 0.0f,
		.y = 0.0f,
		.width = float(ctx.swapchain_extent.width),
		.height = float(ctx.swapchain_extent.height),
		.minDepth = 0.0f,
		.maxDepth = 1.0f,
	};
	VkRect2D scissor{.offset = {0, 0}, .extent = ctx.swapchain_extent};
	const VkPipelineViewportStateCreateInfo viewport_state{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
		.viewportCount = 1,
		.pViewports = &viewport,
		.scissorCount = 1,
		.pScissors = &scissor,
	};

	const VkDynamicState dynamic_states[] = {
		VK_DYNAMIC_STATE_VIEWPORT,
		VK_DYNAMIC_STATE_SCISSOR,
	};
	const VkPipelineDynamicStateCreateInfo dynamic_state{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
		.dynamicStateCount = 2,
		.pDynamicStates = dynamic_states,
	};

	const VkPipelineDepthStencilStateCreateInfo depth{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
		.depthTestEnable = VK_TRUE,
		.depthWriteEnable = VK_TRUE,
		.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
	};

	const VkPipelineColorBlendAttachmentState blend_attachment{
		.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
			VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
	};
	const VkPipelineColorBlendStateCreateInfo blend{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
		.attachmentCount = 1,
		.pAttachments = &blend_attachment,
	};

	const VkGraphicsPipelineCreateInfo pipeline_info{
		.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
		.stageCount = 2,
		.pStages = stages,
		.pVertexInputState = &vertex_input,
		.pInputAssemblyState = &input_assembly,
		.pViewportState = &viewport_state,
		.pRasterizationState = &raster,
		.pMultisampleState = &multisample,
		.pDepthStencilState = &depth,
		.pColorBlendState = &blend,
		.pDynamicState = &dynamic_state,
		.layout = pipeline_layout,
		.renderPass = ctx.render_pass,
	};
	if (vkCreateGraphicsPipelines(ctx.device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &pipeline) != VK_SUCCESS) {
		std::cerr << "Failed to create graphics pipeline\n";
		return false;
	}

	// ~100 vertices: (8 + 1) * (12 + 1) = 117
	sphere = create_uv_sphere(1.0f, 8, 12);
	return sphere.vertex_buffer != VK_NULL_HANDLE;
}

void shutdown() {
	auto& ctx = graphics::internal::context;
	vkQueueWaitIdle(ctx.graphics_queue);

	vmaDestroyBuffer(ctx.allocator, sphere.vertex_buffer, sphere.vertex_allocation);
	vmaDestroyBuffer(ctx.allocator, sphere.index_buffer, sphere.index_allocation);
	vmaDestroyBuffer(ctx.allocator, uniform_buffer, uniform_allocation);

	vkDestroyPipeline(ctx.device, pipeline, nullptr);
	vkDestroyPipelineLayout(ctx.device, pipeline_layout, nullptr);
	vkDestroyDescriptorPool(ctx.device, descriptor_pool, nullptr);
	vkDestroyDescriptorSetLayout(ctx.device, set_layout, nullptr);
	vkDestroyShaderModule(ctx.device, frag_module, nullptr);
	vkDestroyShaderModule(ctx.device, vert_module, nullptr);
}

void update(double /*time*/) {
	ImGui::Begin("Lab 1, variant 5 (grade 3)");
	ImGui::Text("UV-sphere: %u vertices, %u indices", sphere.vertex_count, sphere.index_count);

	ImGui::SeparatorText("Projection");
	int mode = use_ortho ? 1 : 0;
	if (ImGui::RadioButton("Perspective", mode == 0)) use_ortho = false;
	ImGui::SameLine();
	if (ImGui::RadioButton("Orthographic", mode == 1)) use_ortho = true;
	ImGui::SliderFloat("FOV", &fov, 20.0f, 120.0f);
	ImGui::SliderFloat("Ortho height", &ortho_size, 1.0f, 10.0f);

	ImGui::SeparatorText("Transform");
	ImGui::DragFloat3("Position", &position.x, 0.05f);
	ImGui::DragFloat3("Rotation (deg)", &rotation_deg.x, 0.5f);
	ImGui::DragFloat3("Scale", &scale.x, 0.02f, 0.05f, 5.0f);
	ImGui::DragFloat3("Camera", &camera_position.x, 0.05f);
	ImGui::End();

	const auto& extent = graphics::internal::context.swapchain_extent;
	const float aspect = float(extent.width) / float(extent.height);

	const mat4 model = mul(translation(position),
		mul(rotation_axis({0.0f, 1.0f, 0.0f}, to_radians(rotation_deg.y)),
		mul(rotation_axis({1.0f, 0.0f, 0.0f}, to_radians(rotation_deg.x)),
		mul(rotation_axis({0.0f, 0.0f, 1.0f}, to_radians(rotation_deg.z)),
			scaling(scale)))));

	const mat4 view = translation({-camera_position.x, -camera_position.y, -camera_position.z});
	const mat4 projection = use_ortho
		? orthographic(ortho_size * aspect, ortho_size, 0.01f, 100.0f)
		: perspective(fov, aspect, 0.01f, 100.0f);

	Uniforms uniforms{
		.model = model,
		.view_projection = mul(projection, view),
	};
	std::memcpy(uniform_mapped, &uniforms, sizeof(uniforms));
}

void render(const graphics::internal::FrameData& fd) {
	auto& ctx = graphics::internal::context;
	VkCommandBuffer cmd = fd.command_buffer;

	vkResetCommandBuffer(cmd, 0);
	const VkCommandBufferBeginInfo begin{
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
		.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
	};
	vkBeginCommandBuffer(cmd, &begin);

	VkClearValue clears[2]{};
	clears[0].color = {{0.08f, 0.08f, 0.1f, 1.0f}};
	clears[1].depthStencil = {1.0f, 0};

	const VkRenderPassBeginInfo rp{
		.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
		.renderPass = ctx.render_pass,
		.framebuffer = fd.framebuffer,
		.renderArea = {.offset = {0, 0}, .extent = ctx.swapchain_extent},
		.clearValueCount = 2,
		.pClearValues = clears,
	};
	vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);

	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

	const VkViewport viewport{
		.x = 0.0f,
		.y = 0.0f,
		.width = float(ctx.swapchain_extent.width),
		.height = float(ctx.swapchain_extent.height),
		.minDepth = 0.0f,
		.maxDepth = 1.0f,
	};
	const VkRect2D scissor{.offset = {0, 0}, .extent = ctx.swapchain_extent};
	vkCmdSetViewport(cmd, 0, 1, &viewport);
	vkCmdSetScissor(cmd, 0, 1, &scissor);

	vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout,
		0, 1, &descriptor_set, 0, nullptr);

	const VkDeviceSize offset = 0;
	vkCmdBindVertexBuffers(cmd, 0, 1, &sphere.vertex_buffer, &offset);
	vkCmdBindIndexBuffer(cmd, sphere.index_buffer, 0, VK_INDEX_TYPE_UINT32);
	vkCmdDrawIndexed(cmd, sphere.index_count, 1, 0, 0, 0);

	vkCmdEndRenderPass(cmd);
	vkEndCommandBuffer(cmd);
}

} // namespace application
