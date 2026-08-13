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
  descriptorLayoutCI.flags = flags;

  VkDescriptorSetLayout set;
  VK_CHECK(vkCreateDescriptorSetLayout(device, &descriptorLayoutCI, nullptr, &set));

  return set;
}
