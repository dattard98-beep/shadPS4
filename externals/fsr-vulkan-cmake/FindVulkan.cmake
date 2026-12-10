# FSR-Vulkan is linked against the emulator's own Vulkan dispatch (src/core/minustwo/vk_ffx_dispatch.cpp),
# not the system loader.
set(Vulkan_FOUND TRUE)
if (NOT TARGET Vulkan::Vulkan)
    add_library(Vulkan::Vulkan INTERFACE IMPORTED)
    target_link_libraries(Vulkan::Vulkan INTERFACE Vulkan::Headers)
endif()
