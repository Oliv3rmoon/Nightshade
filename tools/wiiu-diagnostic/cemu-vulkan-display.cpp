// SPDX-License-Identifier: GPL-3.0-or-later
#include "Cafe/HW/Latte/Renderer/Vulkan/VulkanAPI.h"

#include <tuple>

namespace {

template <class T, class Query>
std::vector<T> enumerate(Query query, const char* description) {
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        std::uint32_t count{};
        if (query(&count, static_cast<T*>(nullptr)) != VK_SUCCESS) break;
        if (count == 0) return {};
        std::vector<T> entries(count);
        const VkResult result = query(&count, entries.data());
        if (result == VK_SUCCESS) {
            entries.resize(count);
            return entries;
        }
        if (result != VK_INCOMPLETE) break;
    }
    throw std::runtime_error(std::string("Unable to enumerate ") + description);
}

} // namespace

VkSurfaceKHR PS5_CreateDisplaySurface(VkInstance instance) {
    if (!vkEnumeratePhysicalDevices || !vkGetPhysicalDeviceDisplayPropertiesKHR || !vkGetDisplayModePropertiesKHR ||
        !vkGetPhysicalDeviceDisplayPlanePropertiesKHR || !vkGetDisplayPlaneSupportedDisplaysKHR ||
        !vkCreateDisplayPlaneSurfaceKHR)
        throw std::runtime_error("Vulkan VideoOut commands are unavailable");

    const auto devices = enumerate<VkPhysicalDevice>([&](auto count, VkPhysicalDevice* entries) {
        return vkEnumeratePhysicalDevices(instance, count, entries);
    }, "Vulkan devices");
    if (devices.empty()) throw std::runtime_error("Vulkan reports no device for VideoOut");
    const auto device = devices.front();
    const auto displays = enumerate<VkDisplayPropertiesKHR>([&](auto count, VkDisplayPropertiesKHR* entries) {
        return vkGetPhysicalDeviceDisplayPropertiesKHR(device, count, entries);
    }, "VideoOut displays");
    if (displays.empty()) throw std::runtime_error("Vulkan reports no VideoOut display");
    const auto& display = displays.front();
    const auto modes = enumerate<VkDisplayModePropertiesKHR>([&](auto count, VkDisplayModePropertiesKHR* entries) {
        return vkGetDisplayModePropertiesKHR(device, display.display, count, entries);
    }, "VideoOut display modes");
    if (modes.empty()) throw std::runtime_error("Vulkan reports no VideoOut display mode");
    const auto mode_score = [&](const auto& mode) {
        const auto extent = mode.parameters.visibleRegion;
        const bool physical_size = extent.width == display.physicalResolution.width &&
                                   extent.height == display.physicalResolution.height;
        const auto distance = std::abs(static_cast<std::int64_t>(mode.parameters.refreshRate) - 60'000);
        return std::tuple{physical_size, -distance, std::uint64_t{extent.width} * extent.height};
    };
    const auto mode = std::max_element(modes.begin(), modes.end(), [&](const auto& a, const auto& b) {
        return mode_score(a) < mode_score(b);
    });

    const auto planes = enumerate<VkDisplayPlanePropertiesKHR>([&](auto count, VkDisplayPlanePropertiesKHR* entries) {
        return vkGetPhysicalDeviceDisplayPlanePropertiesKHR(device, count, entries);
    }, "VideoOut display planes");
    for (std::uint32_t plane = 0; plane < planes.size(); ++plane) {
        if (planes[plane].currentDisplay && planes[plane].currentDisplay != display.display) continue;
        const auto supported = enumerate<VkDisplayKHR>([&](auto count, VkDisplayKHR* entries) {
            return vkGetDisplayPlaneSupportedDisplaysKHR(device, plane, count, entries);
        }, "displays supported by the VideoOut plane");
        if (std::find(supported.begin(), supported.end(), display.display) == supported.end()) continue;
        const VkDisplaySurfaceCreateInfoKHR info{
            .sType = VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR,
            .displayMode = mode->displayMode,
            .planeIndex = plane,
            .planeStackIndex = planes[plane].currentStackIndex,
            .transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
            .globalAlpha = 1.0f,
            .alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR,
            .imageExtent = mode->parameters.visibleRegion,
        };
        VkSurfaceKHR surface{};
        const VkResult result = vkCreateDisplayPlaneSurfaceKHR(instance, &info, nullptr, &surface);
        if (result != VK_SUCCESS || !surface)
            throw std::runtime_error("Unable to create the VideoOut surface (VkResult " + std::to_string(result) + ")");
        return surface;
    }
    throw std::runtime_error("Vulkan reports no available plane for the VideoOut display");
}
