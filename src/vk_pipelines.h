#pragma once
#include <fstream>
#include <vk_initializers.h>
#include <vk_pipelines.h>
#include <vk_types.h>

namespace vkutil {
bool load_shader_module(const char *filePath, VkDevice device, VkShaderModule *outShaderModule);
};
