// Tests of the choice of the GPU (on a made-up sysfs tree: no GPU required).
#include "gpu_choice.hpp"
#include "test_framework.hpp"

#include <fstream>
#include <string>

using namespace sphorex::viewer;
namespace fs = std::filesystem;

namespace {

/// A sysfs tree in a temporary directory, removed with it.
class FakeSysfs {
public:
    explicit FakeSysfs(const std::string& name) : root_(fs::temp_directory_path() / ("sphorex_" + name)) {
        fs::remove_all(root_);
        fs::create_directories(root_ / "class" / "drm");
    }
    ~FakeSysfs() { fs::remove_all(root_); }
    FakeSysfs(const FakeSysfs&) = delete;
    FakeSysfs& operator=(const FakeSysfs&) = delete;

    /// A PCI function; with a card, a GPU.
    void function(const std::string& address, const std::string& vendor, const std::string& card = "",
                  bool boot = false, const std::string& driver = "") {
        const fs::path device = root_ / "devices" / "pci0000:00" / address;
        fs::create_directories(device);
        std::ofstream(device / "vendor") << vendor << '\n';
        if (card.empty()) return;
        std::ofstream(device / "boot_vga") << (boot ? "1" : "0") << '\n';
        if (!driver.empty()) {
            fs::create_directories(root_ / "drivers" / driver);
            fs::create_directory_symlink(root_ / "drivers" / driver, device / "driver");
        }
        fs::create_directories(root_ / "class" / "drm" / card);
        fs::create_directory_symlink(device, root_ / "class" / "drm" / card / "device");
        // A screen of the card, which is no card.
        fs::create_directories(root_ / "class" / "drm" / (card + "-eDP-1"));
    }
    [[nodiscard]] const fs::path& root() const { return root_; }

private:
    fs::path root_;
};

std::string value_of(const std::vector<std::pair<std::string, std::string>>& vars, const std::string& name) {
    for (const auto& [key, value] : vars)
        if (key == name) return value;
    return "";
}

}  // namespace

TEST_CASE(gpu_choice_offloads_to_the_nvidia_card_of_a_laptop) {
    FakeSysfs sys("gpu_laptop");
    sys.function("0000:00:02.0", "0x8086", "card1", true, "i915");
    sys.function("0000:01:00.0", "0x10de", "card2", false, "nvidia");
    const auto gpus = list_gpus(sys.root());
    CHECK(gpus.size() == 2);
    CHECK(gpus[0].integrated);
    CHECK(!gpus[1].integrated);
    CHECK(best_gpu(gpus) == &gpus[1]);
    const auto vars = gpu_environment(gpus);
    CHECK(value_of(vars, "DRI_PRIME") == "pci-0000_01_00_0");
    CHECK(value_of(vars, "__NV_PRIME_RENDER_OFFLOAD") == "1");
    CHECK(value_of(vars, "__GLX_VENDOR_LIBRARY_NAME") == "nvidia");
}

TEST_CASE(gpu_choice_names_only_the_device_for_mesa) {
    FakeSysfs sys("gpu_nouveau");
    sys.function("0000:00:02.0", "0x8086", "card1", true, "i915");
    sys.function("0000:01:00.0", "0x10de", "card2", false, "nouveau");
    const auto vars = gpu_environment(list_gpus(sys.root()));
    CHECK(vars.size() == 1);
    CHECK(value_of(vars, "DRI_PRIME") == "pci-0000_01_00_0");
}

TEST_CASE(gpu_choice_keeps_a_discrete_gpu_the_system_started_on) {
    // A desktop drawn on its card, with the processor's GPU left on.
    FakeSysfs sys("gpu_desktop");
    sys.function("0000:00:02.0", "0x8086", "card0", false, "i915");
    sys.function("0000:03:00.0", "0x1002", "card1", true, "amdgpu");
    sys.function("0000:03:00.1", "0x1002");
    const auto gpus = list_gpus(sys.root());
    CHECK(best_gpu(gpus) == &gpus[1]);
    CHECK(gpu_environment(gpus).empty());
}

TEST_CASE(gpu_choice_tells_an_amd_apu_from_an_amd_card) {
    FakeSysfs sys("gpu_amd");
    sys.function("0000:c1:00.0", "0x1002", "card1", true, "amdgpu");  // The APU's,
    sys.function("0000:c1:00.1", "0x1002");
    sys.function("0000:c1:00.2", "0x1022");  // with its security processor.
    sys.function("0000:03:00.0", "0x1002", "card0", false, "amdgpu");
    sys.function("0000:03:00.1", "0x1002");
    const auto gpus = list_gpus(sys.root());
    CHECK(gpus.size() == 2);
    CHECK(gpus[0].pci_address == "0000:03:00.0");
    CHECK(!gpus[0].integrated);
    CHECK(gpus[1].integrated);
    CHECK(value_of(gpu_environment(gpus), "DRI_PRIME") == "pci-0000_03_00_0");
}

TEST_CASE(gpu_choice_leaves_a_single_gpu_alone) {
    FakeSysfs sys("gpu_single");
    sys.function("0000:00:02.0", "0x8086", "card0", true, "i915");
    CHECK(gpu_environment(list_gpus(sys.root())).empty());
    CHECK(list_gpus(sys.root() / "nowhere").empty());
    CHECK(best_gpu({}) == nullptr);
}

TEST_CASE(gpu_choice_names_any_gpu_to_the_drivers) {
    FakeSysfs sys("gpu_any");
    sys.function("0000:00:02.0", "0x8086", "card1", true, "i915");
    sys.function("0000:01:00.0", "0x10de", "card2", false, "nvidia");
    const auto gpus = list_gpus(sys.root());
    // The default one too: once DRI_PRIME is set, the viewer chooses no other.
    const auto intel = gpu_environment(gpus[0]);
    CHECK(intel.size() == 1);
    CHECK(value_of(intel, "DRI_PRIME") == "pci-0000_00_02_0");
    CHECK(value_of(gpu_environment(gpus[1]), "__NV_PRIME_RENDER_OFFLOAD") == "1");
    for (const auto& [name, value] : gpu_environment(gpus[1])) {
        bool listed = false;
        for (const std::string& v : gpu_variables()) listed = listed || v == name;
        CHECK(listed);
    }
}

TEST_CASE(gpu_choice_tells_the_gpu_in_use) {
    FakeSysfs sys("gpu_in_use");
    sys.function("0000:00:02.0", "0x8086", "card1", true, "i915");
    sys.function("0000:01:00.0", "0x10de", "card2", false, "nouveau");
    const auto gpus = list_gpus(sys.root());
    CHECK(gpu_in_use(gpus, nullptr, nullptr) == 0);
    CHECK(gpu_in_use(gpus, "pci-0000_01_00_0", nullptr) == 1);
    CHECK(gpu_in_use(gpus, "pci-0000_00_02_0", nullptr) == 0);
    CHECK(gpu_in_use(gpus, "1", nullptr) == 1);
    CHECK(gpu_in_use(gpus, "0", nullptr) == 0);
    CHECK(gpu_in_use(gpus, "10de:2520", nullptr) == -1);
    CHECK(gpu_in_use(gpus, "pci-0000_09_00_0", nullptr) == -1);
}

TEST_CASE(gpu_choice_labels_the_gpus_by_their_maker) {
    std::vector<GpuDevice> gpus(3);
    gpus[0].vendor = 0x8086;
    gpus[0].pci_address = "0000:00:02.0";
    gpus[1].vendor = 0x1002;
    gpus[1].pci_address = "0000:03:00.0";
    gpus[2].vendor = 0x1002;
    gpus[2].pci_address = "0000:c1:00.0";
    const auto labels = gpu_labels(gpus);
    CHECK(labels[0] == "Intel");
    CHECK(labels[1] == "AMD 03");
    CHECK(labels[2] == "AMD c1");
}
