# GLSL -> SPIR-V, compiled into the build tree (not the source tree).
if(TARGET Vulkan::glslangValidator)
  set(GLSL_VALIDATOR Vulkan::glslangValidator)
else()
  find_program(GLSL_VALIDATOR glslangValidator
               HINTS "$ENV{VULKAN_SDK}/bin")
  if(NOT GLSL_VALIDATOR)
    message(WARNING "glslangValidator not found - shaders will not be compiled")
  endif()
endif()

file(GLOB_RECURSE GLSL_SOURCES CONFIGURE_DEPENDS
  "${PROJECT_SOURCE_DIR}/shaders/*.frag"
  "${PROJECT_SOURCE_DIR}/shaders/*.vert"
  "${PROJECT_SOURCE_DIR}/shaders/*.comp")

set(SPIRV_BINARIES)
foreach(GLSL ${GLSL_SOURCES})
  get_filename_component(FILE_NAME ${GLSL} NAME)
  set(SPIRV "${CMAKE_CURRENT_BINARY_DIR}/${FILE_NAME}.spv")
  if(GLSL_VALIDATOR)
    add_custom_command(
      OUTPUT ${SPIRV}
      COMMAND ${GLSL_VALIDATOR} -V ${GLSL} -o ${SPIRV}
      DEPENDS ${GLSL}
      COMMENT "Compiling ${GLSL}"
      VERBATIM)
    list(APPEND SPIRV_BINARIES ${SPIRV})
  endif()
endforeach()

add_custom_target(shaders ALL DEPENDS ${SPIRV_BINARIES})
