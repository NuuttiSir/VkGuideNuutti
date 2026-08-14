//> includes
#include "vk_engine.h"

#include <SDL.h>
#include <SDL_vulkan.h>

#include <fmt/base.h>
#include <imgui_internal.h>
#include <vk_initializers.h>
#include <vk_pipelines.h>
#include <vk_types.h>

// Bootstrap library
// VkBootstrap will remove hundreds of lines of code from our engine,
// simplifying the startup code by a considerable amount.
#include "VkBootstrap.h"
#include "vk_images.h"

// IMGUI
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_vulkan.h"

#include <chrono>
#include <thread>
#include <vulkan/vulkan_core.h>

#define VMA_IMPLEMENTATION
#include "vk_mem_alloc.h"

VulkanEngine *loadedEngine = nullptr;

constexpr bool bUseValidationLayers = true;

VulkanEngine &VulkanEngine::Get() { return *loadedEngine; }

void VulkanEngine::init() {
  // only one engine initialization is allowed with the application.
  assert(loadedEngine == nullptr);
  loadedEngine = this;

  // We initialize SDL and create a window with it.
  SDL_Init(SDL_INIT_VIDEO);

  SDL_WindowFlags window_flags = (SDL_WindowFlags)(SDL_WINDOW_VULKAN);

  _window = SDL_CreateWindow(
      "Vulkan Engine",
      SDL_WINDOWPOS_UNDEFINED,
      SDL_WINDOWPOS_UNDEFINED,
      _windowExtent.width,
      _windowExtent.height,
      window_flags);

  init_vulkan();

  init_swapchain();

  init_commands();

  init_sync_structures();

  init_descriptors();

  init_pipelines();

  init_imgui();

  // everything went fine
  _isInitialized = true;
}

void VulkanEngine::cleanup() {
  if (_isInitialized) {
    vkDeviceWaitIdle(_device);

    for (auto i = 0; i < FRAME_OVERLAP; i++) {
      vkDestroyCommandPool(_device, _frames[i]._commandPool, nullptr);

      // Destroy sync objects
      vkDestroyFence(_device, _frames[i]._renderFence, nullptr);
      vkDestroySemaphore(_device, _frames[i]._swapchainSemaphore, nullptr);
      vkDestroySemaphore(_device, _frames[i]._renderSemaphore, nullptr);

      _frames[i]._deletionQueue.flush();
    }

    // FLush the global deletion queue
    _mainDeletionQueue.flush();

    destroy_swapchain();

    vkDestroySurfaceKHR(_instance, _surface, nullptr);

    vkDestroyDevice(_device, nullptr);
    vkb::destroy_debug_utils_messenger(_instance, _debug_messenger);
    vkDestroyInstance(_instance, nullptr);

    SDL_DestroyWindow(_window);
  }

  // clear engine pointer
  loadedEngine = nullptr;
}

void VulkanEngine::draw() {
  // Wait until the gpu has finished rendering the last frame.
  // Timeout of 1 second
  VK_CHECK(vkWaitForFences(_device, 1, &get_current_frame()._renderFence, true, 1000000000));

  get_current_frame()._deletionQueue.flush();

  VK_CHECK(vkResetFences(_device, 1, &get_current_frame()._renderFence));

  // Request image from the swapchain
  uint32_t swapchainImageIndex;
  VK_CHECK(vkAcquireNextImageKHR(_device, _swapchain, 1000000000,
                                 get_current_frame()._swapchainSemaphore,
                                 nullptr, &swapchainImageIndex));

  // Command Buffer
  VkCommandBuffer commandBuffer = get_current_frame()._mainCommandBuffer;
  // now that we are sure that the commands finished executing, we can safely
  // reset the command buffer to begin recording again
  VK_CHECK(vkResetCommandBuffer(commandBuffer, 0));

  // Begin the command buffer recording
  // We will use this command buffer exactly once, so we want to let vulkan know
  // that
  VkCommandBufferBeginInfo commandBufferBI = vkinit::command_buffer_begin_info(VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);

  _drawExtent.width = _drawImage.imageExtent.width;
  _drawExtent.height = _drawImage.imageExtent.height;

  VK_CHECK(vkBeginCommandBuffer(commandBuffer, &commandBufferBI));

  // transition our main draw image into general layout so we can write into it
  // we will overwrite it all so we dont care about what was the older layout
  vkutil::transition_image(commandBuffer, _drawImage.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);

  draw_background(commandBuffer);

  // transition the draw image and the swapchain image into their correct transfer layouts
  vkutil::transition_image(commandBuffer, _drawImage.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  vkutil::transition_image(commandBuffer, _swapchainImages[swapchainImageIndex], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

  // execute a copy from the draw image into the swapchain
  vkutil::copy_image_to_image(commandBuffer, _drawImage.image, _swapchainImages[swapchainImageIndex], _drawExtent, _swapchainExtent);

  // set swapchain image layout to Attachment Optimal so we can draw it
  vkutil::transition_image(commandBuffer, _swapchainImages[swapchainImageIndex], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

  // Draw imgui into the swapchian image
  draw_imgui(commandBuffer, _swapchainImageViews[swapchainImageIndex]);

  // set swapchain image layout to Present so we can draw it
  vkutil::transition_image(commandBuffer, _swapchainImages[swapchainImageIndex], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);

  // finalize the command buffer (we can no longer add commands, but it can now be executed)
  VK_CHECK(vkEndCommandBuffer(commandBuffer));

  // prepare the submission to the queue.
  // we want to wait on the _presentSemaphore, as that semaphore is signaled when the swapchain is ready
  // we will signal the _renderSemaphore, to signal that rendering has finished
  VkCommandBufferSubmitInfo commandBufferSI = vkinit::command_buffer_submit_info(commandBuffer);

  VkSemaphoreSubmitInfo waitSemaphoreSI = vkinit::semaphore_submit_info(VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT_KHR, get_current_frame()._swapchainSemaphore);
  VkSemaphoreSubmitInfo signalSemaphoreSI = vkinit::semaphore_submit_info(VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT, get_current_frame()._renderSemaphore);

  VkSubmitInfo2 submit = vkinit::submit_info(&commandBufferSI, &signalSemaphoreSI, &waitSemaphoreSI);

  // Submit command buffer to the queue and execute it
  // _renderFence will now block until the graphic commands finish execution
  VK_CHECK(vkQueueSubmit2(_graphicsQueue, 1, &submit, get_current_frame()._renderFence));

  // prepare present
  //  this will put the image we just rendered to into the visible window.
  //  we want to wait on the _renderSemaphore for that,
  //  as its necessary that drawing commands have finished before the image is displayed to the user
  VkPresentInfoKHR presentInfo = {};
  presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  presentInfo.pNext = nullptr;
  presentInfo.pSwapchains = &_swapchain;
  presentInfo.swapchainCount = 1;

  presentInfo.pWaitSemaphores = &get_current_frame()._renderSemaphore;
  presentInfo.waitSemaphoreCount = 1;

  presentInfo.pImageIndices = &swapchainImageIndex;

  VK_CHECK(vkQueuePresentKHR(_graphicsQueue, &presentInfo));

  // Increase number of frames drawn
  _frameNumber++;
}

void VulkanEngine::draw_background(VkCommandBuffer commandBuffer) {

  // // Make a clear-color from frame number. This will flash with a 120 frame period.
  // VkClearColorValue clearValue;
  // float flash = std::abs(std::sin(_frameNumber / 120.0f));
  // clearValue = {{0.0f, 0.0f, flash, 1.0f}};
  //
  // VkImageSubresourceRange clearRange = vkinit::image_subresource_range(VK_IMAGE_ASPECT_COLOR_BIT);
  //
  // // Clear image
  // vkCmdClearColorImage(commandBuffer, _drawImage.image, VK_IMAGE_LAYOUT_GENERAL, &clearValue, 1, &clearRange);

  ComputeEffect &effect = backgroundEffects[currentBackgroundEffect];

  // bind the background compute pipeline
  vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, effect.pipeline);

  // bind the descriptor set containing the draw image for the compute pipeline
  vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, _gradientPipelineLayout, 0, 1, &_drawImageDescriptors, 0, nullptr);

  vkCmdPushConstants(commandBuffer, _gradientPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ComputePushConstants), &effect.data);

  // execute the compute pipeline dispatch. We are using 16x16 workgroup size so we need to divide by it
  vkCmdDispatch(commandBuffer, std::ceil(_drawExtent.width / 16.0), std::ceil(_drawExtent.height / 16.0), 1);
}

void VulkanEngine::run() {
  SDL_Event e;
  bool bQuit = false;

  // main loop
  while (!bQuit) {
    // Handle events on queue
    while (SDL_PollEvent(&e) != 0) {
      // close the window when user alt-f4s or clicks the X button
      if (e.type == SDL_QUIT)
        bQuit = true;

      if (e.type == SDL_WINDOWEVENT) {
        if (e.window.event == SDL_WINDOWEVENT_MINIMIZED) {
          stop_rendering = true;
        }
        if (e.window.event == SDL_WINDOWEVENT_RESTORED) {
          stop_rendering = false;
        }
      }

      // Send SDL event to imgui for handling
      ImGui_ImplSDL2_ProcessEvent(&e);
    }

    // do not draw if we are minimized
    if (stop_rendering) {
      // throttle the speed to avoid the endless spinning
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      continue;
    }

    // imgui new frame
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();

    if (ImGui::Begin("background")) {
      ComputeEffect &selected = backgroundEffects[currentBackgroundEffect];

      ImGui::Text("Selected effect: %s", selected.name);

      ImGui::SliderInt("Effect Index", &currentBackgroundEffect, 0, backgroundEffects.size() - 1);

      ImGui::SliderFloat4("data1", (float *)&selected.data.data1, 0.0f, 1.0f);
      ImGui::SliderFloat4("data2", (float *)&selected.data.data2, 0.0f, 1.0f);
      ImGui::SliderFloat4("data3", (float *)&selected.data.data3, 0.0f, 1.0f);
      ImGui::SliderFloat4("data4", (float *)&selected.data.data4, 0.0f, 1.0f);
    }
    ImGui::End();

    // make imgui calculate internal draw structures
    ImGui::Render();

    // Our draw function
    draw();
  }
}

void VulkanEngine::init_vulkan() {
  vkb::InstanceBuilder builder;

  // Make the vulkan instance, with basic debug features
  auto instance_return = builder.set_app_name("VKGuide-Nuutti")
                             .request_validation_layers(bUseValidationLayers)
                             .use_default_debug_messenger()
                             .require_api_version(1, 3, 0)
                             .build();
  vkb::Instance vulkanBootstrapInstance = instance_return.value();

  // Grab the instance
  _instance = vulkanBootstrapInstance;
  _debug_messenger = vulkanBootstrapInstance.debug_messenger;

  SDL_Vulkan_CreateSurface(_window, _instance, &_surface);

  // Vulkan 1.3 features
  VkPhysicalDeviceVulkan13Features features13 = {};
  features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
  features13.dynamicRendering = true;
  features13.synchronization2 = true;

  // Vulkan 1.2 features
  VkPhysicalDeviceVulkan12Features features12 = {};
  features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
  features12.bufferDeviceAddress = true;
  features12.descriptorIndexing = true;

  // Use vkbootstrap to select a gpu
  // We want a gpu that can write to the SDL surface and supports vulkan 1.4 wit
  // the correct features
  vkb::PhysicalDeviceSelector selector{vulkanBootstrapInstance};
  vkb::PhysicalDevice physicalDevice = selector
                                           .set_minimum_version(1, 3)
                                           .set_required_features_13(features13)
                                           .set_required_features_12(features12)
                                           .set_surface(_surface)
                                           .select()
                                           .value();
  // Create the final vulkan device
  vkb::DeviceBuilder deviceBuilder{physicalDevice};

  vkb::Device vkbDevice = deviceBuilder.build().value();

  // Get the VkDevice handle used in the rest of vulkan application
  _device = vkbDevice.device;
  _chosenGPU = physicalDevice.physical_device;

  // Use vkbootstrap to get a Graphics queue
  _graphicsQueue = vkbDevice.get_queue(vkb::QueueType::graphics).value();
  _graphicsQueueFamily = vkbDevice.get_queue_index(vkb::QueueType::graphics).value();

  // Initialize the memory allocator
  VmaAllocatorCreateInfo allocatorCI{
      .flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT,
      .physicalDevice = _chosenGPU,
      .device = _device,
      .instance = _instance,
  };
  vmaCreateAllocator(&allocatorCI, &_allocator);

  _mainDeletionQueue.push_function([&]() {
    vmaDestroyAllocator(_allocator);
  });
}
void VulkanEngine::init_commands() {
  // Create a command pool for commands submitted to the graphics queue.
  // We also eant the pool to allow for resetting of individual command buffers
  VkCommandPoolCreateInfo commandPoolCI = vkinit::command_pool_create_info(_graphicsQueueFamily, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT);

  for (auto i = 0; i < FRAME_OVERLAP; i++) {
    VK_CHECK(vkCreateCommandPool(_device, &commandPoolCI, nullptr, &_frames[i]._commandPool));

    // Allocate the default command buffer that we will use for rendering
    VkCommandBufferAllocateInfo commandBufferAI = vkinit::command_buffer_allocate_info(_frames[i]._commandPool);

    VK_CHECK(vkAllocateCommandBuffers(_device, &commandBufferAI, &_frames[i]._mainCommandBuffer));
  }

  // IMGUI
  VK_CHECK(vkCreateCommandPool(_device, &commandPoolCI, nullptr, &_immCommandPool));

  // allocate the command buffer for immediate submits
  VkCommandBufferAllocateInfo commandBufferCI = vkinit::command_buffer_allocate_info(_immCommandPool, 1);

  VK_CHECK(vkAllocateCommandBuffers(_device, &commandBufferCI, &_immCommandBuffer));

  _mainDeletionQueue.push_function([&]() {
    vkDestroyCommandPool(_device, _immCommandPool, nullptr);
  });
}

void VulkanEngine::init_sync_structures() {
  // Create syncronization structures
  // one fence to control when the gpu has finished rendering the frame
  // and 2 semaphores to syncronize rendering with swapchain
  // we want the fence to start signalled so we can wait on it on the first
  // frame
  VkFenceCreateInfo fenceCI = vkinit::fence_create_info(VK_FENCE_CREATE_SIGNALED_BIT);
  VkSemaphoreCreateInfo semaphoreCI = vkinit::semaphore_create_info();

  for (auto i = 0; i < FRAME_OVERLAP; i++) {
    VK_CHECK(vkCreateFence(_device, &fenceCI, nullptr, &_frames[i]._renderFence));

    VK_CHECK(vkCreateSemaphore(_device, &semaphoreCI, nullptr, &_frames[i]._swapchainSemaphore));
    VK_CHECK(vkCreateSemaphore(_device, &semaphoreCI, nullptr, &_frames[i]._renderSemaphore));
  }

  VK_CHECK(vkCreateFence(_device, &fenceCI, nullptr, &_immFence));
  _mainDeletionQueue.push_function([=]() { vkDestroyFence(_device, _immFence, nullptr); });
}

void VulkanEngine::create_swapchain(uint32_t width, uint32_t height) {
  vkb::SwapchainBuilder swapchainBuilder{_chosenGPU, _device, _surface};
  _swapchainImageFormat = VK_FORMAT_B8G8R8A8_UNORM;

  vkb::Swapchain vkbSwapchain = swapchainBuilder
                                    // .use_default_format_selection()
                                    .set_desired_format(VkSurfaceFormatKHR{
                                        .format = _swapchainImageFormat,
                                        .colorSpace = VK_COLORSPACE_SRGB_NONLINEAR_KHR,
                                    })
                                    // Use vsync present mode
                                    .set_desired_present_mode(VK_PRESENT_MODE_FIFO_KHR)
                                    .set_desired_extent(width, height)
                                    .add_image_usage_flags(VK_IMAGE_USAGE_TRANSFER_DST_BIT)
                                    .build()
                                    .value();

  _swapchainExtent = vkbSwapchain.extent;
  // Store swapchain and its related images
  _swapchain = vkbSwapchain.swapchain;
  _swapchainImages = vkbSwapchain.get_images().value();
  _swapchainImageViews = vkbSwapchain.get_image_views().value();
}

void VulkanEngine::init_swapchain() {
  create_swapchain(_windowExtent.width, _windowExtent.height);

  // draw image size will match the window
  VkExtent3D drawImageExtent = {
      _windowExtent.width,
      _windowExtent.height,
      1,
  };

  // hardcoding the draw format to 32 bit float
  _drawImage.imageFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
  _drawImage.imageExtent = drawImageExtent;

  VkImageUsageFlags drawImageUsages{};
  drawImageUsages |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  drawImageUsages |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  drawImageUsages |= VK_IMAGE_USAGE_STORAGE_BIT;
  drawImageUsages |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

  VkImageCreateInfo rimgCI = vkinit::image_create_info(_drawImage.imageFormat, drawImageUsages, _drawImage.imageExtent);

  // for the draw image, we want to allocate it from gpu local memory
  VmaAllocationCreateInfo rimgAI = {};
  rimgAI.usage = VMA_MEMORY_USAGE_GPU_ONLY;
  rimgAI.requiredFlags = VkMemoryPropertyFlags(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

  // Allocate and create image
  vmaCreateImage(_allocator, &rimgCI, &rimgAI, &_drawImage.image, &_drawImage.allocation, nullptr);

  // build a image-view for the draw image to use for rendering
  VkImageViewCreateInfo rviewCI = vkinit::imageview_create_info(_drawImage.imageFormat, _drawImage.image, VK_IMAGE_ASPECT_COLOR_BIT);

  VK_CHECK(vkCreateImageView(_device, &rviewCI, nullptr, &_drawImage.imageView));

  // add to deletion queues
  _mainDeletionQueue.push_function([=] {
    vkDestroyImageView(_device, _drawImage.imageView, nullptr);
    vmaDestroyImage(_allocator, _drawImage.image, _drawImage.allocation);
  });
}

void VulkanEngine::destroy_swapchain() {
  vkDestroySwapchainKHR(_device, _swapchain, nullptr);

  // Destroy swapchain resources
  for (auto i = 0; i < _swapchainImageViews.size(); i++) {
    vkDestroyImageView(_device, _swapchainImageViews[i], nullptr);
  }
}

void VulkanEngine::init_descriptors() {
  // Create a descriptor pool that will hold 10 sets with 1 image each
  std::vector<DescriptorAllocator::PoolSizeRatio> sizes = {
      {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1},
  };

  globalDescriptorAllocator.init_pool(_device, 10, sizes);

  // Make the descriptor set alyout for our compute draw
  {
    DescriptLayoutBuilder builder;
    builder.add_binding(0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    _drawImageDescriptorLayout = builder.build(_device, VK_SHADER_STAGE_COMPUTE_BIT);
  }

  // Allocate a secriptor set for our draw image
  _drawImageDescriptors = globalDescriptorAllocator.allocate(_device, _drawImageDescriptorLayout);

  VkDescriptorImageInfo imageInfo = {};
  imageInfo.imageView = _drawImage.imageView;
  imageInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

  VkWriteDescriptorSet drawImageWrite{
      .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
      .pNext = nullptr,

      .dstSet = _drawImageDescriptors,
      .dstBinding = 0,
      .descriptorCount = 1,
      .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
      .pImageInfo = &imageInfo,
  };

  vkUpdateDescriptorSets(_device, 1, &drawImageWrite, 0, nullptr);

  // Make sure both the descriptor allocator and the new layout get cleaned
  _mainDeletionQueue.push_function([&]() {
    globalDescriptorAllocator.destroy_pool(_device);

    vkDestroyDescriptorSetLayout(_device, _drawImageDescriptorLayout, nullptr);
  });
}

void VulkanEngine::init_pipelines() {
  init_background_pipelines();
}

void VulkanEngine::init_background_pipelines() {

  VkPushConstantRange pushConstants{
      .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
      .offset = 0,
      .size = sizeof(ComputePushConstants),
  };

  VkPipelineLayoutCreateInfo computeLayoutCI{
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .pNext = nullptr,
      .setLayoutCount = 1,
      .pSetLayouts = &_drawImageDescriptorLayout,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &pushConstants,
  };

  VK_CHECK(vkCreatePipelineLayout(_device, &computeLayoutCI, nullptr, &_gradientPipelineLayout));

  VkShaderModule gradientShader;
  // TODO: 14.8.2026 Will fail if not run directly from root of project CHANGE
  if (!vkutil::load_shader_module("build/shaders/gradient_color.comp.spv", _device, &gradientShader)) {
    fmt::print("Error when building the compute shader \n");
  }

  VkShaderModule skyShader;
  if (!vkutil::load_shader_module("build/shaders/sky.comp.spv", _device, &skyShader)) {
    fmt::print("Error when building the compute shader \n");
  }

  VkPipelineShaderStageCreateInfo shaderStageCI{
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .pNext = nullptr,
      .stage = VK_SHADER_STAGE_COMPUTE_BIT,
      .module = gradientShader,
      .pName = "main",
  };

  VkComputePipelineCreateInfo computePipelineCI{
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .pNext = nullptr,
      .stage = shaderStageCI,
      .layout = _gradientPipelineLayout,
  };

  ComputeEffect gradient{
      .name = "gradient",
      .layout = _gradientPipelineLayout,
      .data = {},
  };

  // Default colors
  gradient.data.data1 = glm::vec4(1, 0, 0, 1);
  gradient.data.data2 = glm::vec4(0, 0, 1, 1);

  VK_CHECK(vkCreateComputePipelines(_device, VK_NULL_HANDLE, 1, &computePipelineCI, nullptr, &gradient.pipeline));

  // Change the shader module only to create the sky shader
  computePipelineCI.stage.module = skyShader;

  ComputeEffect sky{
      .name = "sky",
      .layout = _gradientPipelineLayout,
      .data = {},
  };
  // Default sky params
  sky.data.data1 = glm::vec4(0.1, 0.2, 0.4, 0.97);

  VK_CHECK(vkCreateComputePipelines(_device, VK_NULL_HANDLE, 1, &computePipelineCI, nullptr, &sky.pipeline));

  // Add the 2 background effects into the array
  backgroundEffects.push_back(gradient);
  backgroundEffects.push_back(sky);

  // Destroy structs properly
  vkDestroyShaderModule(_device, gradientShader, nullptr);
  vkDestroyShaderModule(_device, skyShader, nullptr);
  _mainDeletionQueue.push_function([=]() {
    vkDestroyPipelineLayout(_device, _gradientPipelineLayout, nullptr);
    vkDestroyPipeline(_device, sky.pipeline, nullptr);
    vkDestroyPipeline(_device, gradient.pipeline, nullptr);
  });
}

void VulkanEngine::immediate_submit(std::function<void(VkCommandBuffer cmd)> &&function) {
  VK_CHECK(vkResetFences(_device, 1, &_immFence));
  VK_CHECK(vkResetCommandBuffer(_immCommandBuffer, 0));

  VkCommandBuffer immguiCommandBuffer = _immCommandBuffer;

  VkCommandBufferBeginInfo immguiCommandBufferBI = vkinit::command_buffer_begin_info(VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);

  VK_CHECK(vkBeginCommandBuffer(immguiCommandBuffer, &immguiCommandBufferBI));

  function(immguiCommandBuffer);

  VK_CHECK(vkEndCommandBuffer(immguiCommandBuffer));

  VkCommandBufferSubmitInfo immguiCommandBufferSI = vkinit::command_buffer_submit_info(immguiCommandBuffer);
  VkSubmitInfo2 immguiSI = vkinit::submit_info(&immguiCommandBufferSI, nullptr, nullptr);

  // submit command buffer to the queue and execute it.
  //  _renderFence will now block until the graphic commands finish execution
  VK_CHECK(vkQueueSubmit2(_graphicsQueue, 1, &immguiSI, _immFence));

  VK_CHECK(vkWaitForFences(_device, 1, &_immFence, true, 9999999999));
}

void VulkanEngine::init_imgui() {
  // 1: create descriptor pool for IMGUI
  //  the size of the pool is very oversize, but it's copied from imgui demo
  //  itself.
  VkDescriptorPoolSize pool_sizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLER, 1000},
                                       {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000},
                                       {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1000},
                                       {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000},
                                       {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1000},
                                       {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1000},
                                       {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000},
                                       {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000},
                                       {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000},
                                       {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000},
                                       {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1000}};

  VkDescriptorPoolCreateInfo imguiPoolCI{
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
      .maxSets = 1000,
      .poolSizeCount = (uint32_t)std::size(pool_sizes),
      .pPoolSizes = pool_sizes,
  };
  VkDescriptorPool imguiPool;
  VK_CHECK(vkCreateDescriptorPool(_device, &imguiPoolCI, nullptr, &imguiPool));

  // 2. Initialize IMGUI library
  //
  // This initializes the core structures of imgui
  ImGui::CreateContext();

  // This initializes imgui for sdl
  ImGui_ImplSDL2_InitForVulkan(_window);

  // This initializes imgui for vulkan
  ImGui_ImplVulkan_InitInfo initInfo = {};
  initInfo.Instance = _instance;
  initInfo.PhysicalDevice = _chosenGPU;
  initInfo.Device = _device;
  initInfo.Queue = _graphicsQueue;
  initInfo.DescriptorPool = imguiPool;
  initInfo.MinImageCount = 3;
  initInfo.ImageCount = 3;
  initInfo.UseDynamicRendering = true;
  // Dynamic rendering parameters for imgui to use
  initInfo.PipelineInfoMain.PipelineRenderingCreateInfo = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
  };
  initInfo.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
  initInfo.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &_swapchainImageFormat;

  initInfo.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;

  ImGui_ImplVulkan_Init(&initInfo);

  // add the destroy the imgui created structures
  _mainDeletionQueue.push_function([=]() {
    ImGui_ImplVulkan_Shutdown();
    vkDestroyDescriptorPool(_device, imguiPool, nullptr);
  });
}

void VulkanEngine::draw_imgui(VkCommandBuffer commandBuffer, VkImageView targetImageView) {
  VkRenderingAttachmentInfo colorAI = vkinit::attachment_info(targetImageView, nullptr, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  VkRenderingInfo renderInfo = vkinit::rendering_info(_swapchainExtent, &colorAI, nullptr);

  vkCmdBeginRendering(commandBuffer, &renderInfo);

  ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), commandBuffer);

  vkCmdEndRendering(commandBuffer);
}
