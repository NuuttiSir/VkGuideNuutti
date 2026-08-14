#include <vk_pipelines.h>
#include <vulkan/vulkan_core.h>

bool vkutil::load_shader_module(const char *filePath, VkDevice device, VkShaderModule *outShaderModule) {
  // Open file. With cursor at the end
  std::ifstream file(filePath, std::ios::ate | std::ios::binary);
  if (!file.is_open()) {
    return false;
  }

  // Find what the size of the file is by looking up the location of the cursr
  // because the cursor is at the end, it gives the size directly in bytes
  size_t fileSize = (size_t)file.tellg();

  // spirv expects the buffer to be on uint32, so make sure to reserve a int
  // vector big enough for the entire file
  std::vector<uint32_t> buffer(fileSize / sizeof(uint32_t));

  // Put file cursor at beginning
  file.seekg(0);

  // Load the entire file into the buffer
  file.read((char *)buffer.data(), fileSize);

  // File is loaded into buffer we can close the file
  // Hopefully someday defer comes
  file.close();

  // Create a new shader module, using the buffer we loaded
  VkShaderModuleCreateInfo shaderCI{
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .pNext = nullptr,

      // CodeSize has to be in bytes, so multiply the ints in the buffer by size of
      // int to know the real size of the buffer
      .codeSize = buffer.size() * sizeof(uint32_t),
      .pCode = buffer.data(),
  };

  // Check that the creation goes well
  VkShaderModule shaderModule;
  if (vkCreateShaderModule(device, &shaderCI, nullptr, &shaderModule) != VK_SUCCESS) {
    return false;
  }

  *outShaderModule = shaderModule;
  return true;
}
