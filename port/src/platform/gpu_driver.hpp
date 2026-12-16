#pragma once

#include <string>
#include <vector>

// Android: a GPU driver (a Turnip build) the user can pick instead of the device's own. docs/ANDROID_THOR.md.
//
// Drivers are the zips (or folders, unzipped) a driver package ships as, put in <run dir>/drivers/: a meta.json
// and the library it names as libraryName. The name a driver has here is its file name without ".zip" and
// ".adpkg". The choice is config key video.gpu_driver; an empty one is the device's driver. It applies the next time the
// game starts, since Vulkan is opened once.
namespace gpu_driver {

// The drivers found, by name, sorted. Empty off Android.
std::vector<std::string> List();

// Opens Vulkan with the named driver for the renderer to use (gfx::SetVulkanLibrary). An empty name, a driver that
// is not there and a driver that does not load all leave the device's own in place; the last two are logged.
void Open(const std::string &name);

} // namespace gpu_driver
