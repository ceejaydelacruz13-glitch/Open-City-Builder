// The machine information cSC4ConfigRuleManager::GatherInformation (i386 0x00510ab8) reads, from this platform, and the rule
// files' folders. The original asks cRZVersion (user, module, OS, CPU, memory), the graphic system (screen, video and texture
// memory) and the driver (its mode's capability fields and its info text: the driver and card names and the card's PCI ids).
// Here the driver is OpenGL: its vendor / renderer / version strings, the PCI ids and VRAM of the display's DRM device (Linux
// sysfs), and the texture units the context offers. A machine whose VRAM cannot be read reports its system memory, as the
// original counted AGP memory in.
#include "app/NativeConfigInfo.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

#include "render/gd/IGZGDriver.h"
#include "render/gd/VideoModes.h"
#include "rz/cRZString.h"
#include "rz/cRZVersion.h"
#include "sc4/ConfigRuleManager.h"
#include "sc4/Render3D.h"
#include "sc4/RenderProperties.h"
#include "sc4/ServiceLocator.h"

#if defined(__linux__)
#ifdef OCB_ANDROID_APK
#include <SDL3/SDL_video.h>
#define SDL_USE_BUILTIN_OPENGL_DEFINITIONS 1
#include <SDL3/SDL_opengles2.h>
#else
#include <epoxy/gl.h>
#endif
#include <filesystem>
#endif

namespace native {
namespace {

#if defined(__linux__)
std::string ReadLine(const std::filesystem::path& path) {
    std::ifstream in(path);
    std::string line;
    if (in) std::getline(in, line);
    return line;
}

// The display's DRM device: the card whose PCI device is the boot VGA device, else the first card.
std::filesystem::path DisplayDevice() {
    std::error_code error;
    std::filesystem::path first;
    for (const auto& entry : std::filesystem::directory_iterator("/sys/class/drm", error)) {
        const std::string name = entry.path().filename().string();
        if (name.rfind("card", 0) != 0 || name.find('-') != std::string::npos) continue;
        const std::filesystem::path device = entry.path() / "device";
        if (!std::filesystem::exists(device / "vendor", error)) continue;
        if (ReadLine(device / "boot_vga") == "1") return device;
        if (first.empty() || name < first.parent_path().filename().string()) first = device;
    }
    return first;
}

std::string GLString(GLenum name) {
    const GLubyte* text = glGetString(name);
    return text ? reinterpret_cast<const char*>(text) : "";
}

std::string CPUVendor() {
    std::ifstream in("/proc/cpuinfo");
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("vendor_id", 0) == 0 || line.rfind("CPU implementer", 0) == 0) {
            const std::size_t colon = line.find(':');
            if (colon != std::string::npos) {
                std::string value = line.substr(colon + 1);
                value.erase(0, value.find_first_not_of(" \t"));
                return value;
            }
        }
    }
    return "";
}
#endif

std::string Text(const cRZString& s) { return s.ToChar() ? s.ToChar() : ""; }

ConfigMetrics (*g_metrics)() = nullptr;
gd::cIGZGDriver* (*g_driver)() = nullptr;
bool (*g_firstTime)() = nullptr;

void Gather(sc4::ConfigInformation& info, sc4::cSC4RenderProperties* properties) {
    using namespace sc4;
    cRZVersion version;
    cRZString text;
    if (version.GetUserNameA(text, nullptr)) info.strings[kConfigUserName] = Text(text);
    text = cRZString();
    if (version.GetModuleName(text)) info.strings[kConfigAppName] = Text(text);
    if (info.strings[kConfigAppName].empty()) info.strings[kConfigAppName] = "SimCity 4";
    text = cRZString();
    if (version.GetModuleVersion(text)) info.strings[kConfigVersion] = Text(text);
    text = cRZString();
    if (version.GetSystemVersion(text)) info.strings[kConfigOSVersion] = Text(text);
    text = cRZString();
    if (version.GetHostName(text, nullptr)) info.strings[kConfigComputerName] = Text(text);
    info.strings[kConfigBuildType] = "Release";
    info.strings[kConfigSoundDriverName] = "Unknown";
    info.strings[kConfigSoundCardName] = "Unknown";

    info.numbers[kConfigCPUSpeed] = static_cast<float>(version.GetCPUSpeed());
    std::uint32_t total = 0, available = 0;
    version.GetSystemMemory(total, available);
    info.numbers[kConfigMemory] = static_cast<float>(total);
    info.numbers[kConfigFreeMemory] = static_cast<float>(available);
    if (g_metrics) {
        const ConfigMetrics m = g_metrics();
        info.numbers[kConfigScreenWidth] = static_cast<float>(m.screenWidth);
        info.numbers[kConfigScreenHeight] = static_cast<float>(m.screenHeight);
        info.numbers[kConfigScreenBPP] = static_cast<float>(m.screenDepth);
    }

    // the driver's mode: +0x30 accelerated (unless the software-driver property is on), +0x20 byte 0 full screen
    bool hardware = false, fullscreen = false;
    if (gd::cIGZGDriver* driver = g_driver ? g_driver() : nullptr) {
        gd::sGDMode mode{};
        if (driver->GetVideoModeInfo(mode)) {
            hardware = (mode.reserved30 & 0xff) != 0;
            fullscreen = (mode.flags[0] & 0xff) != 0;
        }
    }
    if (properties && properties->NumBoolProperties() > 0 && properties->BoolValue(0)) hardware = false;
    info.flags.set(kConfigHardwareDriver, hardware);
    info.flags.set(kConfigFullscreen, fullscreen);
#if defined(__x86_64__) || defined(__i386__)
    info.flags.set(kConfigMMX, true);
#endif
    info.flags.set(kConfigFPU, true);
    // The original asks cSC43DRender::HasBackingStore (the cached static view a Windows card could keep); without it the rules
    // force the software driver ("No backing store"). The native renderer draws the whole view every frame and needs no backing
    // store, so the capability counts as present.
    info.flags.set(kConfigBackingStore, true);

#if defined(__linux__)
    info.strings[kConfigCPU] = CPUVendor();
#ifdef OCB_ANDROID_APK
    const bool context = SDL_GL_GetCurrentContext() != nullptr;
    const auto hasExtension = SDL_GL_ExtensionSupported;
#else
    const bool context = epoxy_gl_version() != 0;
    const auto hasExtension = epoxy_has_gl_extension;
#endif
    if (context) {
        info.strings[kConfigSGLDriverName] = "OpenGL";
        info.strings[kConfigSGLDriverVersion] = GLString(GL_VERSION);
        info.strings[kConfigDriverName] = GLString(GL_VENDOR);
        info.strings[kConfigDriverVersion] = GLString(GL_VERSION);
        info.strings[kConfigCardName] = GLString(GL_RENDERER);
        // dev (not in the original): the card name the rules see; the test sandbox renders with llvmpipe but its kits are
        // written for the settings a fast card gets
        if (const char* card = std::getenv("SC4_CONFIG_CARDNAME"); card && *card) info.strings[kConfigCardName] = card;
        GLint units = 0;
        glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &units);
        info.numbers[kConfigTextureStages] = static_cast<float>(units > 8 ? 8 : units);   // the fixed-function limit of the era
        info.flags.set(kConfigDXT, hasExtension("GL_EXT_texture_compression_s3tc"));
    }
    float vram = 0.0f;
    const std::filesystem::path device = DisplayDevice();
    if (!device.empty()) {
        const unsigned vendor = static_cast<unsigned>(std::strtoul(ReadLine(device / "vendor").c_str(), nullptr, 16));
        const unsigned product = static_cast<unsigned>(std::strtoul(ReadLine(device / "device").c_str(), nullptr, 16));
        const unsigned revision = static_cast<unsigned>(std::strtoul(ReadLine(device / "revision").c_str(), nullptr, 16));
        char ids[96];
        std::snprintf(ids, sizeof ids, "Vendor: %04x, Device: %04x, Revision: %02x", vendor & 0xffff, product & 0xffff, revision & 0xff);
        info.strings[kConfigCardVersion] = ids;
        const std::string bytes = ReadLine(device / "mem_info_vram_total");   // amdgpu
        if (!bytes.empty()) vram = static_cast<float>(std::strtoull(bytes.c_str(), nullptr, 10) >> 20);
    }
    if (vram <= 0.0f && context && hasExtension("GL_NVX_gpu_memory_info")) {
        GLint kilobytes = 0;
        glGetIntegerv(0x9047 /* GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX */, &kilobytes);
        vram = static_cast<float>(kilobytes / 1024);
    }
    if (vram <= 0.0f && context && hasExtension("GL_ATI_meminfo")) {
        GLint free[4] = {};
        glGetIntegerv(0x87FC /* GL_TEXTURE_FREE_MEMORY_ATI */, free);
        vram = static_cast<float>(free[0] / 1024);
    }
    if (vram <= 0.0f) vram = static_cast<float>(total);
    info.numbers[kConfigVideoMemory] = vram;
    info.numbers[kConfigTextureMemory] = vram;
#endif

    if (std::getenv("SC4_CONFIGDEBUG")) {
        static const char* kFlags[] = {"hardwareDriver", "DXT", "fullscreen", "MMX", "FPU", "backingStore", "forcedFSAA"};
        static const char* kStrings[] = {"userName", "appName", "version", "osVersion", "computerName", "CPU", "sglDriverName",
                                         "sglDriverVersion", "driverName", "driverVersion", "cardName", "cardVersion", "cardIdentity",
                                         "soundDriverName", "soundCardName", "buildType"};
        static const char* kNumbers[] = {"cpuSpeed", "memory", "freeMemory", "screenWidth", "screenHeight", "screenBPP", "videoMemory",
                                         "textureMemory", "textureStages", "bogoFPS", "bogoMPPS"};
        for (int i = 0; i < kConfigFlagCount; ++i) std::fprintf(stderr, "config info: %s = %s\n", kFlags[i], info.flags.test(static_cast<std::size_t>(i)) ? "true" : "false");
        for (int i = 0; i < kConfigStringCount; ++i)
            if (i != kConfigUserName && i != kConfigComputerName) std::fprintf(stderr, "config info: %s = %s\n", kStrings[i], info.strings[static_cast<std::size_t>(i)].c_str());
        for (int i = 0; i < kConfigNumberCount; ++i) std::fprintf(stderr, "config info: %s = %.0f\n", kNumbers[i], info.numbers[static_cast<std::size_t>(i)]);
    }
}

std::string Directory(void (*get)(cIGZString&)) {
    cRZString path;
    get(path);
    std::string out = Text(path);
    if (!out.empty() && out.back() != '/' && out.back() != '\\') out += '/';
    return out;
}

}  // namespace

void InstallConfigRuleServices(ConfigMetrics (*metrics)(), gd::cIGZGDriver* (*driver)(), bool (*firstTime)()) {
    g_metrics = metrics;
    g_driver = driver;
    g_firstTime = firstTime;
    sc4::ConfigRuleServices& services = sc4::GetConfigRuleServices();
    services.gatherInformation = Gather;
    services.dataDirectory = [] { return Directory(SL::DataDirectory); };
    services.userDataDirectory = [] { return Directory(SL::UserDataDirectory); };
    services.firstTime = [] { return g_firstTime && g_firstTime(); };
}

}  // namespace native
