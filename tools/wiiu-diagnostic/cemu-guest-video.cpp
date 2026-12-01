// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "cemu-guest-video.h"

#include "Cafe/HW/Latte/Renderer/Vulkan/VulkanAPI.h"
#ifdef __PROSPERO__
#include "Cafe/HW/Latte/Renderer/Vulkan/VulkanRenderer.h"
#include "gui/interface/WindowSystem.h"
#endif

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace Nightshade::WiiU {
namespace {

constexpr VkExtent3D kImageExtent{1280, 720, 1};
constexpr VkFormat kImageFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkDeviceSize kFrameBytes = VkDeviceSize{kImageExtent.width} * kImageExtent.height * 4;
constexpr VkImageSubresourceRange kColorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
constexpr VkImageSubresourceLayers kColorLayer{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
constexpr std::uint64_t kTimeoutNs = 5'000'000'000ULL;

void Check(VkResult result, const char* operation) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(operation) + " failed with VkResult " + std::to_string(result));
}

template <class T, class Query>
std::vector<T> Enumerate(Query query) {
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        std::uint32_t count{};
        Check(query(&count, nullptr), "query Vulkan resource count");
        if (!count) return {};
        std::vector<T> entries(count);
        const auto result = query(&count, entries.data());
        if (result == VK_SUCCESS) {
            entries.resize(count);
            return entries;
        }
        if (result != VK_INCOMPLETE) Check(result, "enumerate Vulkan resources");
    }
    throw std::runtime_error("Vulkan resources kept changing during enumeration");
}

void ImageBarrier(VkCommandBuffer command, VkImage image, VkImageLayout before, VkImageLayout after,
                  VkPipelineStageFlags source_stage, VkPipelineStageFlags destination_stage,
                  VkAccessFlags source_access, VkAccessFlags destination_access) {
    const VkImageMemoryBarrier barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = source_access,
        .dstAccessMask = destination_access,
        .oldLayout = before,
        .newLayout = after,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = kColorRange,
    };
    vkCmdPipelineBarrier(command, source_stage, destination_stage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

} // namespace

struct GuestVideo::State {
    VkInstance instance{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkQueue queue{};
    std::uint32_t family{};
    VkImage image{};
    VkDeviceMemory image_memory{};
    VkBuffer buffer{};
    VkDeviceMemory buffer_memory{};
    std::byte* mapped{};
    VkCommandPool pool{};
    VkCommandBuffer command{};
    VkFence fence{};
    bool in_flight{};
#ifdef __PROSPERO__
    VkSurfaceKHR surface{};
    VkSwapchainKHR swapchain{};
    VkExtent2D output_size{};
    VkSemaphore acquire{};
    std::vector<VkImage> output_images;
    std::vector<VkSemaphore> presented;
    bool used_surface{};
#endif

    ~State() {
        // If a timed-out operation still owns Vulkan resources, process exit
        // releases them. Never destroy resources underneath queued graphics work.
        if (in_flight) return;
        if (device) {
#ifdef __PROSPERO__
            if (used_surface && vkDeviceWaitIdle(device) != VK_SUCCESS) return;
            for (const auto semaphore : presented) if (semaphore) vkDestroySemaphore(device, semaphore, nullptr);
            if (acquire) vkDestroySemaphore(device, acquire, nullptr);
            if (swapchain) vkDestroySwapchainKHR(device, swapchain, nullptr);
#endif
            if (fence) vkDestroyFence(device, fence, nullptr);
            if (pool) vkDestroyCommandPool(device, pool, nullptr);
            if (mapped) vkUnmapMemory(device, buffer_memory);
            if (buffer) vkDestroyBuffer(device, buffer, nullptr);
            if (buffer_memory) vkFreeMemory(device, buffer_memory, nullptr);
            if (image) vkDestroyImage(device, image, nullptr);
            if (image_memory) vkFreeMemory(device, image_memory, nullptr);
            if (vkDestroyDevice) vkDestroyDevice(device, nullptr);
        }
#ifdef __PROSPERO__
        if (surface && vkDestroySurfaceKHR) vkDestroySurfaceKHR(instance, surface, nullptr);
#endif
        if (instance && vkDestroyInstance) vkDestroyInstance(instance, nullptr);
    }

    VkDeviceMemory Allocate(VkMemoryRequirements requirements, VkMemoryPropertyFlags needed) const {
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(physical, &properties);
        for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
            if (!(requirements.memoryTypeBits & (1u << i)) ||
                (properties.memoryTypes[i].propertyFlags & needed) != needed) continue;
            const VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, requirements.size, i};
            VkDeviceMemory memory{};
            Check(vkAllocateMemory(device, &info, nullptr, &memory), "vkAllocateMemory");
            return memory;
        }
        throw std::runtime_error("No compatible Vulkan device memory for Wii U frames");
    }

    void Open() {
        if (!InitializeGlobalVulkan()) throw std::runtime_error("Cemu Vulkan globals are unavailable");
        const VkApplicationInfo application{
            .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
            .pApplicationName = "Nightshade Wii U homebrew",
            .apiVersion = VK_API_VERSION_1_1,
        };
        VkInstanceCreateInfo info{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &application};
#ifdef __PROSPERO__
        const char* instance_extensions[]{VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_DISPLAY_EXTENSION_NAME};
        info.enabledExtensionCount = std::size(instance_extensions);
        info.ppEnabledExtensionNames = instance_extensions;
#endif
        Check(vkCreateInstance(&info, nullptr, &instance), "vkCreateInstance");
        if (!InitializeInstanceVulkan(instance)) throw std::runtime_error("Cemu Vulkan instance dispatch is incomplete");
#ifdef __PROSPERO__
        if (!vkDestroySurfaceKHR || !vkGetPhysicalDeviceSurfaceSupportKHR || !vkGetPhysicalDeviceSurfaceCapabilitiesKHR ||
            !vkGetPhysicalDeviceSurfaceFormatsKHR || !vkDeviceWaitIdle || !vkQueuePresentKHR)
            throw std::runtime_error("Cemu VideoOut dispatch is incomplete");
        WindowSystem::WindowHandleInfo window{WindowSystem::WindowHandleInfo::Backend::PS5VideoOut};
        surface = VulkanRenderer::CreateFramebufferSurface(instance, window);
        if (!surface) throw std::runtime_error("Cemu could not acquire a Wii U VideoOut surface");
#endif
        const auto physical_devices = Enumerate<VkPhysicalDevice>([&](auto count, auto entries) {
            return vkEnumeratePhysicalDevices(instance, count, entries);
        });
        if (physical_devices.empty()) throw std::runtime_error("Vulkan has no physical device");
        // The display surface is created for the first device by the VideoOut provider.
        physical = physical_devices.front();

        std::uint32_t count{};
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
        std::vector<VkQueueFamilyProperties> queues(count);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, queues.data());
        const auto suitable = [&](const VkQueueFamilyProperties& properties) {
            if (!properties.queueCount || !(properties.queueFlags & VK_QUEUE_GRAPHICS_BIT)) return false;
#ifdef __PROSPERO__
            VkBool32 supported{};
            const auto index = static_cast<std::uint32_t>(&properties - queues.data());
            Check(vkGetPhysicalDeviceSurfaceSupportKHR(physical, index, surface, &supported),
                  "vkGetPhysicalDeviceSurfaceSupportKHR");
            return supported == VK_TRUE;
#else
            return true;
#endif
        };
        const auto chosen = std::find_if(queues.begin(), queues.end(), suitable);
        if (chosen == queues.end()) throw std::runtime_error("Vulkan has no suitable graphics queue");
        family = static_cast<std::uint32_t>(chosen - queues.begin());
        const float priority = 1.0f;
        const VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, family, 1, &priority};
        VkDeviceCreateInfo device_info{
            .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
            .queueCreateInfoCount = 1,
            .pQueueCreateInfos = &queue_info,
        };
#ifdef __PROSPERO__
        const char* device_extensions[]{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
        device_info.enabledExtensionCount = std::size(device_extensions);
        device_info.ppEnabledExtensionNames = device_extensions;
#endif
        Check(vkCreateDevice(physical, &device_info, nullptr, &device), "vkCreateDevice");
        if (!InitializeDeviceVulkan(device) || !vkCmdCopyBufferToImage || !vkCmdCopyImageToBuffer)
            throw std::runtime_error("Cemu Vulkan device transfer dispatch is incomplete");
        vkGetDeviceQueue(device, family, 0, &queue);
#ifdef __PROSPERO__
        OpenVideoOut();
#endif

        const VkImageCreateInfo image_info{
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = kImageFormat,
            .extent = kImageExtent,
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        };
        Check(vkCreateImage(device, &image_info, nullptr, &image), "vkCreateImage");
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device, image, &requirements);
        image_memory = Allocate(requirements, 0);
        Check(vkBindImageMemory(device, image, image_memory, 0), "vkBindImageMemory");

        const VkBufferCreateInfo buffer_info{
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .size = kFrameBytes * 2,
            .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        };
        Check(vkCreateBuffer(device, &buffer_info, nullptr, &buffer), "vkCreateBuffer");
        vkGetBufferMemoryRequirements(device, buffer, &requirements);
        buffer_memory = Allocate(requirements, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        Check(vkBindBufferMemory(device, buffer, buffer_memory, 0), "vkBindBufferMemory");
        void* pointer{};
        Check(vkMapMemory(device, buffer_memory, 0, kFrameBytes * 2, 0, &pointer), "vkMapMemory");
        mapped = static_cast<std::byte*>(pointer);

        const VkCommandPoolCreateInfo pool_info{
            VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, family};
        Check(vkCreateCommandPool(device, &pool_info, nullptr, &pool), "vkCreateCommandPool");
        const VkCommandBufferAllocateInfo allocate{
            VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
        Check(vkAllocateCommandBuffers(device, &allocate, &command), "vkAllocateCommandBuffers");
        const VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        Check(vkCreateFence(device, &fence_info, nullptr, &fence), "vkCreateFence");
    }

#ifdef __PROSPERO__
    VkSemaphore CreateSemaphore() const {
        const VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkSemaphore semaphore{};
        Check(vkCreateSemaphore(device, &info, nullptr, &semaphore), "vkCreateSemaphore");
        return semaphore;
    }

    void OpenVideoOut() {
        if (!vkCreateSwapchainKHR || !vkDestroySwapchainKHR || !vkGetSwapchainImagesKHR ||
            !vkAcquireNextImageKHR || !vkCmdBlitImage || !vkCmdClearColorImage)
            throw std::runtime_error("Cemu VideoOut swapchain dispatch is incomplete");
        VkSurfaceCapabilitiesKHR capabilities{};
        Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &capabilities),
              "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
        constexpr auto opaque = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        if (!(capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
            !(capabilities.supportedCompositeAlpha & opaque) ||
            !capabilities.currentExtent.width || !capabilities.currentExtent.height ||
            capabilities.currentExtent.width > std::uint32_t{std::numeric_limits<std::int32_t>::max()} ||
            capabilities.currentExtent.height > std::uint32_t{std::numeric_limits<std::int32_t>::max()})
            throw std::runtime_error("VideoOut does not provide a fixed transfer-capable output");
        output_size = capabilities.currentExtent;

        const auto formats = Enumerate<VkSurfaceFormatKHR>([&](auto count, auto entries) {
            return vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, count, entries);
        });
        VkFormatProperties source{};
        vkGetPhysicalDeviceFormatProperties(physical, kImageFormat, &source);
        if (!(source.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT))
            throw std::runtime_error("Wii U RGBA frame cannot be blitted on VideoOut");
        const auto chosen = std::find_if(formats.begin(), formats.end(), [&](const auto& format) {
            if (format.colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR ||
                (format.format != VK_FORMAT_B8G8R8A8_UNORM && format.format != kImageFormat))
                return false;
            VkFormatProperties destination{};
            vkGetPhysicalDeviceFormatProperties(physical, format.format, &destination);
            return (destination.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) != 0;
        });
        if (chosen == formats.end()) throw std::runtime_error("VideoOut has no compatible color format");
        auto count = std::max(2u, capabilities.minImageCount);
        if (capabilities.maxImageCount) count = std::min(count, capabilities.maxImageCount);
        const VkSwapchainCreateInfoKHR info{
            .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
            .surface = surface,
            .minImageCount = count,
            .imageFormat = chosen->format,
            .imageColorSpace = chosen->colorSpace,
            .imageExtent = output_size,
            .imageArrayLayers = 1,
            .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .preTransform = capabilities.currentTransform,
            .compositeAlpha = opaque,
            .presentMode = VK_PRESENT_MODE_FIFO_KHR,
            .clipped = VK_TRUE,
        };
        Check(vkCreateSwapchainKHR(device, &info, nullptr, &swapchain), "vkCreateSwapchainKHR");
        output_images = Enumerate<VkImage>([&](auto image_count, auto images) {
            return vkGetSwapchainImagesKHR(device, swapchain, image_count, images);
        });
        if (output_images.empty()) throw std::runtime_error("VideoOut returned no swapchain images");
        acquire = CreateSemaphore();
        presented.resize(output_images.size());
        for (auto& semaphore : presented) semaphore = CreateSemaphore();
    }

    void RecordVideoOut(VkImage output, VkExtent3D extent) const {
        ImageBarrier(command, output, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        // Fit the TV image to the active VideoOut mode, preserving its aspect ratio.
        const auto fitted_width = std::max(1u, std::min(output_size.width,
            static_cast<std::uint32_t>(std::min(std::uint64_t{output_size.height} * extent.width / extent.height,
                                               std::uint64_t{output_size.width}))));
        const auto fitted_height = std::max(1u, std::min(output_size.height,
            static_cast<std::uint32_t>(std::min(std::uint64_t{output_size.width} * extent.height / extent.width,
                                               std::uint64_t{output_size.height}))));
        if (fitted_width != output_size.width || fitted_height != output_size.height) {
            const VkClearColorValue black{.float32 = {0.0f, 0.0f, 0.0f, 1.0f}};
            vkCmdClearColorImage(command, output, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &kColorRange);
            ImageBarrier(command, output, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        }
        const auto x = static_cast<std::int32_t>((output_size.width - fitted_width) / 2);
        const auto y = static_cast<std::int32_t>((output_size.height - fitted_height) / 2);
        const VkImageBlit rectangle{
            .srcSubresource = kColorLayer,
            .srcOffsets = {{0, 0, 0}, {static_cast<std::int32_t>(extent.width), static_cast<std::int32_t>(extent.height), 1}},
            .dstSubresource = kColorLayer,
            .dstOffsets = {{x, y, 0}, {x + static_cast<std::int32_t>(fitted_width),
                                      y + static_cast<std::int32_t>(fitted_height), 1}},
        };
        vkCmdBlitImage(command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       output, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rectangle, VK_FILTER_NEAREST);
        ImageBarrier(command, output, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                     VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                     VK_ACCESS_TRANSFER_WRITE_BIT, 0);
    }
#endif

    void Submit([[maybe_unused]] unsigned display, std::span<const std::byte> rgba, VkExtent3D extent) {
        if (!extent.width || extent.width > kImageExtent.width || !extent.height || extent.height > kImageExtent.height ||
            rgba.size() != VkDeviceSize{extent.width} * extent.height * 4)
            throw std::invalid_argument("Invalid Wii U OSScreen frame dimensions");

        std::memcpy(mapped, rgba.data(), rgba.size());
        std::memset(mapped + kFrameBytes, 0, rgba.size());
        Check(vkResetFences(device, 1, &fence), "vkResetFences");
        Check(vkResetCommandBuffer(command, 0), "vkResetCommandBuffer");
        const VkCommandBufferBeginInfo begin{
            VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        Check(vkBeginCommandBuffer(command, &begin), "vkBeginCommandBuffer");
        ImageBarrier(command, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy copy{.imageSubresource = kColorLayer, .imageExtent = extent};
        vkCmdCopyBufferToImage(command, buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        ImageBarrier(command, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        copy.bufferOffset = kFrameBytes;
        vkCmdCopyImageToBuffer(command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &copy);

        VkSubmitInfo submit{
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .commandBufferCount = 1,
            .pCommandBuffers = &command,
        };
#ifdef __PROSPERO__
        std::uint32_t output_index{};
        constexpr VkPipelineStageFlags acquire_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        if (display == 0) {
            const auto result = vkAcquireNextImageKHR(device, swapchain, kTimeoutNs, acquire, VK_NULL_HANDLE, &output_index);
            if (result != VK_SUBOPTIMAL_KHR) Check(result, "vkAcquireNextImageKHR");
            used_surface = true;
            RecordVideoOut(output_images.at(output_index), extent);
            submit.waitSemaphoreCount = submit.signalSemaphoreCount = 1;
            submit.pWaitSemaphores = &acquire;
            submit.pWaitDstStageMask = &acquire_stage;
            submit.pSignalSemaphores = &presented.at(output_index);
        }
#endif
        const VkBufferMemoryBarrier readback{
            .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = buffer,
            .offset = kFrameBytes,
            .size = rgba.size(),
        };
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 0, nullptr, 1, &readback, 0, nullptr);
        Check(vkEndCommandBuffer(command), "vkEndCommandBuffer");
        Check(vkQueueSubmit(queue, 1, &submit, fence), "vkQueueSubmit");
        in_flight = true;
#ifdef __PROSPERO__
        if (display == 0) {
            const VkPresentInfoKHR present{
                .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                .waitSemaphoreCount = 1,
                .pWaitSemaphores = submit.pSignalSemaphores,
                .swapchainCount = 1,
                .pSwapchains = &swapchain,
                .pImageIndices = &output_index,
            };
            const auto result = vkQueuePresentKHR(queue, &present);
            if (result != VK_SUBOPTIMAL_KHR) Check(result, "vkQueuePresentKHR");
        }
#endif
        Check(vkWaitForFences(device, 1, &fence, VK_TRUE, kTimeoutNs), "vkWaitForFences");
        in_flight = false;
        if (std::memcmp(mapped + kFrameBytes, rgba.data(), rgba.size()))
            throw std::runtime_error("Vulkan changed the Wii U guest's RGBA bytes");
    }
};

GuestVideo::GuestVideo() : state_(std::make_unique<State>()) { state_->Open(); }
GuestVideo::~GuestVideo() = default;

void GuestVideo::Submit(unsigned display, std::span<const std::byte> rgba,
                        std::uint32_t width, std::uint32_t height) {
    state_->Submit(display, rgba, {width, height, 1});
}

} // namespace Nightshade::WiiU
