// Whether this device's own graphics driver can run the game, asked before the disc is converted and the game started
// (ChronicleTwoGraphics.java). The renderer's own list decides (gfx/requirements.hpp), so the two cannot disagree. It opens Vulkan by
// itself and closes it again: the renderer's entry points stay untouched for the driver the player chose. docs/ANDROID_THOR.md.
#ifdef __ANDROID__

#include <android/log.h>
#include <dlfcn.h>
#include <jni.h>

#include <algorithm>
#include <string>
#include <vector>

#include "gfx/requirements.hpp"

namespace {

using gfx::detail::DeviceCaps;

struct Vulkan {
    void                     *library = nullptr;
    PFN_vkGetInstanceProcAddr get = nullptr;
    VkInstance                instance = VK_NULL_HANDLE;

    template <class Command>
    Command Load(const char *name) const { return reinterpret_cast<Command>(get(instance, name)); }
};

// What gfx::detail::QueryDeviceCaps gathers, without its window.
DeviceCaps Query(const Vulkan &vulkan, VkPhysicalDevice device, std::string &name) {
    DeviceCaps                 caps;
    VkPhysicalDeviceProperties basic{};
    vulkan.Load<PFN_vkGetPhysicalDeviceProperties>("vkGetPhysicalDeviceProperties")(device, &basic);
    name = basic.deviceName;
    caps.api_version = basic.apiVersion;
    caps.limits = basic.limits;

    const auto extensions = vulkan.Load<PFN_vkEnumerateDeviceExtensionProperties>("vkEnumerateDeviceExtensionProperties");
    uint32_t   count = 0;
    extensions(device, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> found(count);
    extensions(device, nullptr, &count, found.data());
    for (const VkExtensionProperties &extension : found) {
        caps.extensions.emplace_back(extension.extensionName);
    }

    // An older device is refused for its version alone, and must not be asked for the newer structures.
    if (caps.api_version >= VK_API_VERSION_1_3) {
        caps.features13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        caps.features12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        caps.features12.pNext = &caps.features13;
        VkPhysicalDeviceFeatures2 features = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        features.pNext = &caps.features12;
        vulkan.Load<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(device, &features);
        caps.features = features.features;

        caps.properties12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES};
        VkPhysicalDeviceProperties2 properties = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        properties.pNext = &caps.properties12;
        vulkan.Load<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(device, &properties);
        caps.features12.pNext = nullptr;
    }

    const auto formats = vulkan.Load<PFN_vkGetPhysicalDeviceFormatProperties>("vkGetPhysicalDeviceFormatProperties");
    for (const VkFormat format : {VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT}) {
        constexpr VkFormatFeatureFlags kNeeded = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT |
                                                 VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        VkFormatProperties             properties{};
        formats(device, format, &properties);
        caps.depth_stencil_format = caps.depth_stencil_format || (properties.optimalTilingFeatures & kNeeded) == kNeeded;
    }

    const auto families = vulkan.Load<PFN_vkGetPhysicalDeviceQueueFamilyProperties>("vkGetPhysicalDeviceQueueFamilyProperties");
    families(device, &count, nullptr);
    std::vector<VkQueueFamilyProperties> queues(count);
    families(device, &count, queues.data());
    caps.graphics_queue = std::ranges::any_of(queues, [](const VkQueueFamilyProperties &queue) { return (queue.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0; });
    return caps;
}

// Empty when a device can run the game, else "<its name>\n<what it lacks>".
std::string Check() {
    Vulkan vulkan;
    vulkan.library = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (vulkan.library == nullptr) {
        return "\nVulkan";
    }
    std::string refused = "\nVulkan";
    vulkan.get = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(vulkan.library, "vkGetInstanceProcAddr"));
    const auto create = vulkan.get != nullptr ? vulkan.Load<PFN_vkCreateInstance>("vkCreateInstance") : nullptr;

    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo info = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    if (create != nullptr && create(&info, nullptr, &vulkan.instance) == VK_SUCCESS) {
        const auto devices = vulkan.Load<PFN_vkEnumeratePhysicalDevices>("vkEnumeratePhysicalDevices");
        uint32_t   count = 0;
        devices(vulkan.instance, &count, nullptr);
        std::vector<VkPhysicalDevice> found(count);
        devices(vulkan.instance, &count, found.data());
        for (VkPhysicalDevice device : found) {
            std::string name;
            const auto  missing = gfx::detail::MissingRequirements(Query(vulkan, device, name), false);
            if (missing.empty()) {
                refused.clear();
                break;
            }
            refused = name + "\n";
            for (const std::string &item : missing) {
                refused += (refused.ends_with('\n') ? "" : ", ") + item;
            }
        }
        vulkan.Load<PFN_vkDestroyInstance>("vkDestroyInstance")(vulkan.instance, nullptr);
    }
    dlclose(vulkan.library);
    return refused;
}

} // namespace

extern "C" JNIEXPORT jstring JNICALL Java_org_themoonpeople_chronicletwo_ChronicleTwoGraphics_nativeRefused(JNIEnv *env, jclass) {
    const std::string refused = Check();
    if (!refused.empty()) {
        __android_log_print(ANDROID_LOG_WARN, "ChronicleTwo", "graphics: the device's driver cannot run the game: %s", refused.c_str());
    }
    return env->NewStringUTF(refused.c_str());
}

#endif
