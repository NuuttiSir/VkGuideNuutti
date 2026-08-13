#pragma once

#include <vulkan/vulkan_core.h>

namespace vkutil {
void transition_image(VkCommandBuffer commandBuffer, VkImage image, VkImageLayout currentLayout, VkImageLayout newLayout);
};
