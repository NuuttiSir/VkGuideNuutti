add_executable(engine
  main.cpp
  vk_types.h
  vk_initializers.cpp
  vk_initializers.h
  vk_images.h
  vk_images.cpp
  vk_descriptors.h
  vk_descriptors.cpp
  vk_pipelines.h
  vk_pipelines.cpp
  vk_engine.h
  vk_engine.cpp
  vk_loader.h
  vk_loader.cpp
  camera.cpp
  camera.h
  )

add_dependencies(engine shaders)

set_property(TARGET engine PROPERTY CXX_STANDARD 20)
target_compile_definitions(engine PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE)
target_include_directories(engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(engine PUBLIC
  Vulkan::Vulkan
  vk-bootstrap::vk-bootstrap
  GPUOpen::VulkanMemoryAllocator
  SDL2::SDL2
  glm
  stb_image
  tinyobjloader
  imgui
  fmt::fmt
  fastgltf::fastgltf
  )

# Treat vendored third_party headers as system headers so our warning flags
# (below) don't produce noise inside glm/vma/vkbootstrap/SDL/etc.
target_include_directories(engine SYSTEM PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/fastgltf/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/fmt/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/glm"
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/imgui"
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/imgui/backends"
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/stb_image"
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/tinyobjloader"
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/vkbootstrap/src"
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/vma/include"
)

# Enable a comprehensive warning set on our own code only (third_party stays quiet)
if(MSVC)
  target_compile_options(engine PRIVATE /W4 /permissive-)
else()
  target_compile_options(engine PRIVATE
    # -Wall -Wextra -Wpedantic
    # -Wconversion -Wsign-conversion -Wshadow -Wundef -Wcast-align
    # -Wdouble-promotion -Wformat=2 -Wnull-dereference
  )
endif()

# Keep frame pointers so gdb backtraces are readable in Debug builds
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  target_compile_options(engine PRIVATE -fno-omit-frame-pointer)
endif()

# opt-in memory/UB sanitizers: cmake -B build -DENABLE_SANITIZERS=ON
option(ENABLE_SANITIZERS "Enable AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
if(ENABLE_SANITIZERS)
  target_compile_options(engine PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(engine PRIVATE -fsanitize=address,undefined)
endif()
