// SPDX-License-Identifier: GPL-3.0-or-later
#include "Cafe/HW/Latte/Renderer/Vulkan/VulkanAPI.h"
#ifdef __PROSPERO__
#include "Cafe/HW/Latte/Renderer/Vulkan/VulkanRenderer.h"
#include "gui/interface/WindowSystem.h"
#endif

#include <cstdio>
#include <cstring>

bool cemuLog_log(LogType, std::string_view text) {
    std::fprintf(stderr, "%.*s\n", static_cast<int>(text.size()), text.data());
    return true;
}

namespace {

constexpr VkExtent3D kExtent{32, 24, 1};
constexpr std::array<std::uint8_t, 4> kColor{17, 91, 203, 255};
constexpr auto kReadbackBytes = kExtent.width * kExtent.height * kColor.size();
constexpr VkImageSubresourceRange kColorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

void check(VkResult result, const char* command) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(command) + " failed with VkResult " + std::to_string(result));
}

struct Graphics {
    VkInstance instance{};
    VkPhysicalDevice physical{};
#ifdef __PROSPERO__
    VkSurfaceKHR surface{};
#endif
    VkDevice device{};
    VkQueue queue{};
    VkImage image{};
    VkBuffer readback{};
    VkDeviceMemory image_memory{}, readback_memory{};
    VkCommandPool pool{};
    VkFence fence{};
    std::uint32_t family{};

    ~Graphics() {
        if (device) {
            if (fence) vkDestroyFence(device, fence, nullptr);
            if (pool) vkDestroyCommandPool(device, pool, nullptr);
            if (readback) vkDestroyBuffer(device, readback, nullptr);
            if (image) vkDestroyImage(device, image, nullptr);
            if (readback_memory) vkFreeMemory(device, readback_memory, nullptr);
            if (image_memory) vkFreeMemory(device, image_memory, nullptr);
            if (vkDestroyDevice) vkDestroyDevice(device, nullptr);
        }
#ifdef __PROSPERO__
        if (surface && vkDestroySurfaceKHR) vkDestroySurfaceKHR(instance, surface, nullptr);
#endif
        if (instance && vkDestroyInstance) vkDestroyInstance(instance, nullptr);
    }

    VkDeviceMemory allocate(VkMemoryRequirements requirements, VkMemoryPropertyFlags flags) const {
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(physical, &properties);
        for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
            if (!(requirements.memoryTypeBits & (1u << i)) ||
                (properties.memoryTypes[i].propertyFlags & flags) != flags)
                continue;
            const VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, requirements.size, i};
            VkDeviceMemory memory{};
            check(vkAllocateMemory(device, &info, nullptr, &memory), "vkAllocateMemory");
            return memory;
        }
        throw std::runtime_error("No compatible Vulkan memory type for the diagnostic");
    }

    void open() {
        if (!InitializeGlobalVulkan()) throw std::runtime_error("Cemu's Vulkan globals are unavailable");
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "Nightshade Wii U graphics check";
        app.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo instance_info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        instance_info.pApplicationInfo = &app;
#ifdef __PROSPERO__
        const char* extensions[]{VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_DISPLAY_EXTENSION_NAME};
        instance_info.enabledExtensionCount = std::size(extensions);
        instance_info.ppEnabledExtensionNames = extensions;
#endif
        check(vkCreateInstance(&instance_info, nullptr, &instance), "vkCreateInstance");
        if (!InitializeInstanceVulkan(instance)) throw std::runtime_error("Cemu's Vulkan instance dispatch is incomplete");

#ifdef __PROSPERO__
        if (!vkDestroySurfaceKHR) throw std::runtime_error("Cemu's Vulkan surface dispatch is incomplete");
        WindowSystem::WindowHandleInfo output{WindowSystem::WindowHandleInfo::Backend::PS5VideoOut};
        surface = VulkanRenderer::CreateFramebufferSurface(instance, output);
        if (!surface) throw std::runtime_error("Cemu could not acquire a VideoOut surface");
#endif
        std::uint32_t count{};
        check(vkEnumeratePhysicalDevices(instance, &count, nullptr), "vkEnumeratePhysicalDevices count");
        if (!count) throw std::runtime_error("Vulkan reports no device");
        std::vector<VkPhysicalDevice> physical_devices(count);
        check(vkEnumeratePhysicalDevices(instance, &count, physical_devices.data()), "vkEnumeratePhysicalDevices");
        physical = physical_devices.front();
        std::uint32_t extension_count{};
        check(vkEnumerateDeviceExtensionProperties(physical, nullptr, &extension_count, nullptr),
              "vkEnumerateDeviceExtensionProperties through the instance");
        if (!extension_count) throw std::runtime_error("Vulkan reports no device extensions");

        vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
        std::vector<VkQueueFamilyProperties> queues(count);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, queues.data());
        const auto graphics = std::find_if(queues.begin(), queues.end(), [](const auto& queue) {
            return queue.queueCount != 0 && (queue.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
        });
        if (graphics == queues.end()) throw std::runtime_error("Vulkan reports no graphics queue");
        family = static_cast<std::uint32_t>(graphics - queues.begin());
        const float priority = 1.0f;
        const VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, family, 1, &priority};
        VkDeviceCreateInfo device_info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        device_info.queueCreateInfoCount = 1;
        device_info.pQueueCreateInfos = &queue_info;
        check(vkCreateDevice(physical, &device_info, nullptr, &device), "vkCreateDevice");
        if (!InitializeDeviceVulkan(device) || !vkCmdClearColorImage || !vkCmdCopyImageToBuffer)
            throw std::runtime_error("Cemu's Vulkan device dispatch lacks image transfer commands");
        vkGetDeviceQueue(device, family, 0, &queue);
    }

    void render() {
        VkImageCreateInfo image_info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        image_info.imageType = VK_IMAGE_TYPE_2D;
        image_info.format = VK_FORMAT_R8G8B8A8_UNORM;
        image_info.extent = kExtent;
        image_info.mipLevels = 1;
        image_info.arrayLayers = 1;
        image_info.samples = VK_SAMPLE_COUNT_1_BIT;
        image_info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        check(vkCreateImage(device, &image_info, nullptr, &image), "vkCreateImage");
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device, image, &requirements);
        image_memory = allocate(requirements, 0);
        check(vkBindImageMemory(device, image, image_memory, 0), "vkBindImageMemory");

        const VkBufferCreateInfo buffer_info{
            VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, kReadbackBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT};
        check(vkCreateBuffer(device, &buffer_info, nullptr, &readback), "vkCreateBuffer");
        vkGetBufferMemoryRequirements(device, readback, &requirements);
        readback_memory = allocate(requirements, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkBindBufferMemory(device, readback, readback_memory, 0), "vkBindBufferMemory");

        const VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, family};
        check(vkCreateCommandPool(device, &pool_info, nullptr, &pool), "vkCreateCommandPool");
        const VkCommandBufferAllocateInfo command_info{
            VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
        VkCommandBuffer command{};
        check(vkAllocateCommandBuffers(device, &command_info, &command), "vkAllocateCommandBuffers");
        const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
            VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        check(vkBeginCommandBuffer(command, &begin), "vkBeginCommandBuffer");

        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange = kColorRange;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &barrier);
        const VkClearColorValue color{.float32 = {kColor[0] / 255.0f, kColor[1] / 255.0f, kColor[2] / 255.0f, 1.0f}};
        vkCmdClearColorImage(command, image, barrier.newLayout, &color, 1, &kColorRange);

        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier.oldLayout = barrier.newLayout;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &barrier);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = kExtent;
        vkCmdCopyImageToBuffer(command, image, barrier.newLayout, readback, 1, &copy);

        VkBufferMemoryBarrier buffer_barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
        buffer_barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        buffer_barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        buffer_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        buffer_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        buffer_barrier.buffer = readback;
        buffer_barrier.size = VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 0, nullptr, 1, &buffer_barrier, 0, nullptr);
        check(vkEndCommandBuffer(command), "vkEndCommandBuffer");
        const VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        check(vkCreateFence(device, &fence_info, nullptr, &fence), "vkCreateFence");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &command;
        check(vkQueueSubmit(queue, 1, &submit, fence), "vkQueueSubmit");
        const VkResult waited = vkWaitForFences(device, 1, &fence, VK_TRUE, 5'000'000'000ULL);
        if (waited != VK_SUCCESS) {
            // Work might still be in flight. Let process teardown release its handles.
            device = VK_NULL_HANDLE;
#ifdef __PROSPERO__
            surface = VK_NULL_HANDLE;
#endif
            instance = VK_NULL_HANDLE;
            check(waited, "vkWaitForFences");
        }

        void* mapped = nullptr;
        check(vkMapMemory(device, readback_memory, 0, kReadbackBytes, 0, &mapped), "vkMapMemory");
        const auto* pixels = static_cast<const std::uint8_t*>(mapped);
        bool matches = true;
        for (std::size_t offset = 0; offset < kReadbackBytes; offset += kColor.size())
            matches &= std::memcmp(pixels + offset, kColor.data(), kColor.size()) == 0;
        vkUnmapMemory(device, readback_memory);
        if (!matches) throw std::runtime_error("Vulkan color readback changed a pixel");
    }
};

} // namespace

int main() {
    try {
        Graphics graphics;
        graphics.open();
        graphics.render();
        std::printf("PASS: Cemu's linked Vulkan dispatch reproduced all %u x %u RGBA pixels\n",
                    kExtent.width, kExtent.height);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Cemu Vulkan check: %s\n", error.what());
        return 1;
    }
}
