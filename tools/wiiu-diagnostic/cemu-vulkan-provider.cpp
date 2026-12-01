// SPDX-License-Identifier: MPL-2.0
#include "Cafe/HW/Latte/Renderer/Vulkan/VulkanAPI.h"

#include <cstring>

extern "C" VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance, const char*);

PFN_vkVoidFunction PS5_VulkanGetGlobalProc(const char* name) {
    const auto gipa = &vk_icdGetInstanceProcAddr;
    if (std::strcmp(name, "vkGetInstanceProcAddr") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(gipa);
    return gipa(VK_NULL_HANDLE, name);
}
