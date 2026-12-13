#include "gpu_choice.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string_view>
#include <system_error>

namespace sphorex::viewer {

namespace {

namespace fs = std::filesystem;

constexpr unsigned int kAmdGpu = 0x1002;  // ATI: AMD's graphics.
constexpr unsigned int kAmdCpu = 0x1022;  // AMD's processors and chipsets.

/// The first word of a file, or "" if it cannot be read.
std::string read_word(const fs::path& file) {
    std::ifstream in(file);
    std::string word;
    in >> word;
    return word;
}

/// A PCI id written as "0x10de"; 0 if there is none.
unsigned int read_id(const fs::path& file) {
    const std::string word = read_word(file);
    return word.empty() ? 0 : static_cast<unsigned int>(std::strtoul(word.c_str(), nullptr, 16));
}

/// "0000:01:00.0" -> "0000:01:00." (domain, bus and slot: all but the function).
std::string slot_of(const std::string& address) { return address.substr(0, address.rfind('.') + 1); }

/// Integrated GPUs: most sit on the processor's own bus, 00, where a card
/// never is (it is behind a bridge); AMD's newer ones share their slot with
/// functions of the processor (as its security processor and its USB),
/// which a graphics card never has.
bool looks_integrated(const fs::path& device, const std::string& address, unsigned int vendor) {
    if (address.compare(5, 3, "00:") == 0) return true;
    if (vendor != kAmdGpu) return false;
    const std::string slot = slot_of(address);
    std::error_code error;
    for (const auto& sibling : fs::directory_iterator(device.parent_path(), error)) {
        const std::string name = sibling.path().filename().string();
        if (name != address && name.rfind(slot, 0) == 0 && read_id(sibling.path() / "vendor") == kAmdCpu) return true;
    }
    return false;
}

/// Mesa's name for a PCI device, as "pci-0000_01_00_0".
std::string pci_tag(const GpuDevice& gpu) {
    std::string tag = "pci-" + gpu.pci_address;
    std::replace(tag.begin(), tag.end(), ':', '_');
    std::replace(tag.begin(), tag.end(), '.', '_');
    return tag;
}

/// "card1" but not "card1-eDP-1" (a screen of it) nor "renderD128".
bool is_card(const std::string& name) {
    return name.size() > 4 && name.rfind("card", 0) == 0 &&
           std::all_of(name.begin() + 4, name.end(), [](char c) { return c >= '0' && c <= '9'; });
}

}  // namespace

std::vector<GpuDevice> list_gpus(const fs::path& sysfs) {
    std::vector<std::pair<int, GpuDevice>> cards;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(sysfs / "class" / "drm", error)) {
        const std::string name = entry.path().filename().string();
        if (!is_card(name)) continue;
        std::error_code e;
        const fs::path device = fs::canonical(entry.path() / "device", e);
        if (e) continue;
        GpuDevice gpu;
        gpu.vendor = read_id(device / "vendor");
        if (gpu.vendor == 0) continue;  // Not on PCI (as the GPUs of most ARM boards).
        gpu.pci_address = device.filename().string();
        gpu.boot = read_word(device / "boot_vga") == "1";
        gpu.driver = fs::read_symlink(device / "driver", e).filename().string();
        gpu.integrated = looks_integrated(device, gpu.pci_address, gpu.vendor);
        cards.emplace_back(std::atoi(name.c_str() + 4), std::move(gpu));
    }
    std::sort(cards.begin(), cards.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<GpuDevice> gpus;
    for (auto& card : cards) gpus.push_back(std::move(card.second));
    return gpus;
}

const GpuDevice* best_gpu(const std::vector<GpuDevice>& gpus) {
    const GpuDevice* best = nullptr;
    const auto rank = [](const GpuDevice& gpu) { return 2 * !gpu.integrated + gpu.boot; };
    for (const GpuDevice& gpu : gpus)
        if (best == nullptr || rank(gpu) > rank(*best)) best = &gpu;
    return best;
}

Environment gpu_environment(const std::vector<GpuDevice>& gpus) {
    const GpuDevice* best = best_gpu(gpus);
    if (best == nullptr || gpus.size() < 2 || best->boot) return {};
    return gpu_environment(*best);
}

Environment gpu_environment(const GpuDevice& gpu) {
    // Mesa's drivers: this very device.
    Environment vars = {{"DRI_PRIME", pci_tag(gpu)}};
    // NVIDIA's own driver, which offloads only when asked.
    if (gpu.driver == "nvidia" && !gpu.boot) {
        vars.emplace_back("__NV_PRIME_RENDER_OFFLOAD", "1");
        vars.emplace_back("__GLX_VENDOR_LIBRARY_NAME", "nvidia");
    }
    return vars;
}

std::vector<std::string> gpu_variables() {
    return {"DRI_PRIME", "__NV_PRIME_RENDER_OFFLOAD", "__GLX_VENDOR_LIBRARY_NAME"};
}

int gpu_in_use(const std::vector<GpuDevice>& gpus, const char* dri_prime, const char* nv_offload) {
    const auto index_of = [&gpus](auto&& pick) {
        const auto it = std::find_if(gpus.begin(), gpus.end(), pick);
        return it == gpus.end() ? -1 : static_cast<int>(it - gpus.begin());
    };
    if (nv_offload != nullptr && std::string_view(nv_offload) == "1")
        return index_of([](const GpuDevice& g) { return g.driver == "nvidia"; });
    const std::string_view prime = dri_prime != nullptr ? dri_prime : "";
    if (prime.rfind("pci-", 0) == 0) return index_of([prime](const GpuDevice& g) { return pci_tag(g) == prime; });
    if (prime == "1") return index_of([](const GpuDevice& g) { return !g.boot; });
    if (prime.empty() || prime == "0") return index_of([](const GpuDevice& g) { return g.boot; });
    return -1;  // Other forms ("vendor:device", "2"): not worth guessing.
}

std::vector<std::string> gpu_labels(const std::vector<GpuDevice>& gpus) {
    const auto maker = [](const GpuDevice& g) -> std::string {
        switch (g.vendor) {
            case 0x10de: return "NVIDIA";
            case kAmdGpu: return "AMD";
            case 0x8086: return "Intel";
            default: {
                char hex[16];
                std::snprintf(hex, sizeof hex, "GPU %04x", g.vendor);
                return hex;
            }
        }
    };
    std::vector<std::string> labels;
    for (const GpuDevice& gpu : gpus) {
        std::string label = maker(gpu);
        const auto same = std::count_if(gpus.begin(), gpus.end(), [&](const GpuDevice& g) { return maker(g) == label; });
        if (same > 1) label += " " + gpu.pci_address.substr(5, 2);  // the bus
        labels.push_back(std::move(label));
    }
    return labels;
}

}  // namespace sphorex::viewer
