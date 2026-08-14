#include <vk_descriptors.h>
#include <vulkan/vulkan_core.h>

void DescriptLayoutBuilder::add_binding(uint32_t binding, VkDescriptorType type) {
  VkDescriptorSetLayoutBinding newBind{};
  newBind.binding = binding;
  newBind.descriptorCount = 1;
  newBind.descriptorType = type;

  bindings.push_back(newBind);
}

void DescriptLayoutBuilder::clear() {
  bindings.clear();
}

VkDescriptorSetLayout
DescriptLayoutBuilder::build(VkDevice device, VkShaderStageFlags shaderStages,
                             void *pNext,
                             VkDescriptorSetLayoutCreateFlags flags) {
  for (auto &binding : bindings) {
    binding.stageFlags |= shaderStages;
  }
  VkDescriptorSetLayoutCreateInfo descriptorLayoutCI = {};
  descriptorLayoutCI.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  descriptorLayoutCI.pNext = pNext;
  descriptorLayoutCI.pBindings = bindings.data();
  descriptorLayoutCI.bindingCount = (uint32_t)bindings.size();
  descriptorLayoutCI.flags = flags;

  VkDescriptorSetLayout set;
  VK_CHECK(vkCreateDescriptorSetLayout(device, &descriptorLayoutCI, nullptr, &set));

  return set;
}

void DescriptorAllocator::init_pool(VkDevice device, uint32_t maxSets, std::span<PoolSizeRatio> poolRatios) {
  std::vector<VkDescriptorPoolSize> poolSizes;
  for (PoolSizeRatio ratio : poolRatios) {
    poolSizes.push_back(VkDescriptorPoolSize{
        .type = ratio.type,
        .descriptorCount = uint32_t(ratio.ratio * maxSets),
    });
  }

  VkDescriptorPoolCreateInfo descriptorPoolCI{
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .pNext = nullptr,
      .flags = 0,
      .maxSets = maxSets,
      .poolSizeCount = (uint32_t)poolSizes.size(),
      .pPoolSizes = poolSizes.data(),
  };

  vkCreateDescriptorPool(device, &descriptorPoolCI, nullptr, &pool);
}

void DescriptorAllocator::clear_descriptors(VkDevice device) {
  vkResetDescriptorPool(device, pool, 0);
}
void DescriptorAllocator::destroy_pool(VkDevice device) {
  vkDestroyDescriptorPool(device, pool, 0);
}

VkDescriptorSet DescriptorAllocator::allocate(VkDevice device, VkDescriptorSetLayout layout) {
  VkDescriptorSetAllocateInfo descriptorSetAI{
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .pNext = nullptr,
      .descriptorPool = pool,
      .descriptorSetCount = 1,
      .pSetLayouts = &layout,
  };

  VkDescriptorSet descriptorSet;
  VK_CHECK(vkAllocateDescriptorSets(device, &descriptorSetAI, &descriptorSet));

  return descriptorSet;
}
