#include "platform/gpu_driver.hpp"

#ifdef __ANDROID__

#include <SDL3/SDL.h>
#include <adrenotools/driver.h>
#include <dlfcn.h>
#include <nlohmann/json.hpp>
#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>

#include "gfx/gfx.hpp"
#include "log/log.hpp"
#include "platform/paths.hpp"

namespace fs = std::filesystem;

namespace gpu_driver {
namespace {

using Bytes = std::vector<unsigned char>;

fs::path DriversDir() { return PathsSaveRoot().parent_path() / "drivers"; }

std::string NameOf(const fs::path &path) {
    std::string name = path.filename().string();
    for (const char *suffix : {".zip", ".adpkg"}) {
        if (name.ends_with(suffix)) {
            name.resize(name.size() - std::strlen(suffix));
        }
    }
    return name;
}

std::optional<Bytes> ReadFile(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return Bytes(std::istreambuf_iterator<char>(in), {});
}

std::uint16_t U16(const Bytes &b, std::size_t at) { return static_cast<std::uint16_t>(b[at] | b[at + 1] << 8); }

std::uint32_t U32(const Bytes &b, std::size_t at) { return U16(b, at) | static_cast<std::uint32_t>(U16(b, at + 2)) << 16; }

// One file of a zip: stored or deflated. The package zips are small and made by tools that never split or encrypt them.
std::optional<Bytes> ZipRead(const Bytes &zip, std::string_view wanted) {
    if (zip.size() < 22) {
        return std::nullopt;
    }
    std::size_t end = zip.size() - 22;
    while (end > 0 && U32(zip, end) != 0x06054b50) {
        end--;
    }
    if (U32(zip, end) != 0x06054b50) {
        return std::nullopt;
    }
    const std::size_t count = U16(zip, end + 10);
    std::size_t       at = U32(zip, end + 16);
    for (std::size_t i = 0; i < count && at + 46 <= zip.size() && U32(zip, at) == 0x02014b50; i++) {
        const std::uint16_t method = U16(zip, at + 10);
        const std::uint32_t packed = U32(zip, at + 20);
        const std::uint32_t size = U32(zip, at + 24);
        const std::size_t   name_length = U16(zip, at + 28);
        const std::size_t   next = at + 46 + name_length + U16(zip, at + 30) + U16(zip, at + 32);
        const std::size_t   local = U32(zip, at + 42);
        if (next > zip.size() || at + 46 + name_length > zip.size()) {
            return std::nullopt;
        }
        const std::string_view name(reinterpret_cast<const char *>(&zip[at + 46]), name_length);
        at = next;
        if (name.substr(name.find_last_of('/') + 1) != wanted) {
            continue;
        }
        if (local + 30 > zip.size() || U32(zip, local) != 0x04034b50) {
            return std::nullopt;
        }
        const std::size_t data = local + 30 + U16(zip, local + 26) + U16(zip, local + 28);
        if (data + packed > zip.size()) {
            return std::nullopt;
        }
        Bytes out(size);
        if (method == 0 && packed == size) {
            std::copy_n(zip.begin() + static_cast<std::ptrdiff_t>(data), size, out.begin());
            return out;
        }
        if (method != 8) {
            return std::nullopt;
        }
        z_stream stream{};
        if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) {
            return std::nullopt;
        }
        stream.next_in = const_cast<Bytef *>(&zip[data]);
        stream.avail_in = packed;
        stream.next_out = out.data();
        stream.avail_out = size;
        const int result = inflate(&stream, Z_FINISH);
        inflateEnd(&stream);
        if (result != Z_STREAM_END || stream.avail_out != 0) {
            return std::nullopt;
        }
        return out;
    }
    return std::nullopt;
}

// The package's pieces: its meta.json and library, from a zip or a folder.
struct Package {
    std::string name;
    fs::path    path;
};

std::optional<Bytes> PackageFile(const Package &package, std::string_view file) {
    if (fs::is_directory(package.path)) {
        for (const auto &entry : fs::recursive_directory_iterator(package.path)) {
            if (entry.is_regular_file() && entry.path().filename() == file) {
                return ReadFile(entry.path());
            }
        }
        return std::nullopt;
    }
    auto zip = ReadFile(package.path);
    return zip ? ZipRead(*zip, file) : std::nullopt;
}

std::vector<Package> Packages() {
    std::vector<Package> found;
    std::error_code      error;
    for (const auto &entry : fs::directory_iterator(DriversDir(), error)) {
        const bool zip = entry.is_regular_file() && entry.path().extension() == ".zip";
        if (zip || entry.is_directory()) {
            found.push_back({NameOf(entry.path()), entry.path()});
        }
    }
    std::ranges::sort(found, {}, &Package::name);
    return found;
}

fs::path NativeLibraryDir() {
    Dl_info info{};
    if (dladdr(reinterpret_cast<void *>(&Open), &info) == 0 || info.dli_fname == nullptr) {
        return {};
    }
    return fs::path(info.dli_fname).parent_path(); // libmain.so is extracted beside the hooks
}

} // namespace

std::vector<std::string> List() {
    std::vector<std::string> names;
    for (const Package &package : Packages()) {
        names.push_back(package.name);
    }
    return names;
}

void Open(const std::string &name) {
    if (name.empty()) {
        return;
    }
    const auto packages = Packages();
    const auto package = std::ranges::find(packages, name, &Package::name);
    if (package == packages.end()) {
        CT_LOG_WARN(Gfx, "gpu driver: {} is not in {}; using the device's driver", name, DriversDir().string());
        return;
    }
    const auto  meta = PackageFile(*package, "meta.json");
    std::string library;
    if (meta) {
        const auto json = nlohmann::json::parse(meta->begin(), meta->end(), nullptr, false);
        library = json.is_object() ? json.value("libraryName", std::string()) : std::string();
    }
    const auto so = library.empty() ? std::nullopt : PackageFile(*package, library);
    if (!so || library.find('/') != std::string::npos) {
        CT_LOG_WARN(Gfx, "gpu driver: {} has no meta.json with a libraryName it contains; using the device's driver", name);
        return;
    }

    // dlopen refuses a library anyone can change, so the driver lives in the app's private folder; the copy is
    // skipped when the one there already has the size.
    const char *internal = SDL_GetAndroidInternalStoragePath();
    if (internal == nullptr) {
        CT_LOG_WARN(Gfx, "gpu driver: no private folder ({}); using the device's driver", SDL_GetError());
        return;
    }
    const fs::path  directory = fs::path(internal) / "gpu_driver";
    std::error_code error;
    fs::remove_all(directory, error); // one driver at a time, and never a stale one
    fs::create_directories(directory, error);
    {
        std::ofstream out(directory / library, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char *>(so->data()), static_cast<std::streamsize>(so->size()));
        if (!out) {
            CT_LOG_WARN(Gfx, "gpu driver: cannot write {}; using the device's driver", (directory / library).string());
            return;
        }
    }
    const std::string hooks = NativeLibraryDir().string();
    const std::string folder = directory.string() + "/";
    void             *handle = adrenotools_open_libvulkan(RTLD_NOW, ADRENOTOOLS_DRIVER_CUSTOM, nullptr, (hooks + "/").c_str(),
                                                          folder.c_str(), library.c_str(), nullptr, nullptr);
    if (handle == nullptr) {
        CT_LOG_WARN(Gfx, "gpu driver: {} did not load (hooks in {}); using the device's driver", name, hooks);
        return;
    }
    gfx::SetVulkanLibrary(handle);
    CT_LOG_INFO(Gfx, "gpu driver: {} ({}, {} KiB) loaded", name, library, so->size() / 1024);
}

} // namespace gpu_driver

#else

namespace gpu_driver {

std::vector<std::string> List() { return {}; }

void Open(const std::string &) {}

} // namespace gpu_driver

#endif
