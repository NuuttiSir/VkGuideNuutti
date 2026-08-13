#pragma once

#include <vulkan/vulkan_core.h>

namespace vkutil {
void transition_image(VkCommandBuffer commandBuffer, VkImage image, VkImageLayout currentLayout, VkImageLayout newLayout);
void copy_image_to_image(VkCommandBuffer commandBuffer, VkImage source, VkImage destination, VkExtent2D sourceSize, VkExtent2D destinationSize);
}; // namespace vkutil
