add_executable(engine main.cpp)

set_property(TARGET engine PROPERTY CXX_STANDARD 20)

target_link_libraries(engine PUBLIC
  Vulkan::Vulkan
  vk-bootstrap::vk-bootstrap
  GPUOpen::VulkanMemoryAllocator
  SDL2::SDL2
  glm
  stb_image
  tinyobjloader
  imgui
  )
