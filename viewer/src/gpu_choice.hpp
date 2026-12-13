// Sphorex Viewer — which GPU to draw on, when a computer has more than one.
//
// On Linux the OpenGL drivers take the GPU the desktop is drawn on unless the
// environment names another (DRI_PRIME for Mesa, the PRIME offload variables
// for NVIDIA's own driver). This reads the GPUs from sysfs, picks the best one
// (a discrete GPU over an integrated one) and says what to set to get it.
// Pure C++, testable on a made-up sysfs tree.
#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace sphorex::viewer {

struct GpuDevice {
    std::string pci_address;  ///< As "0000:01:00.0".
    unsigned int vendor = 0;  ///< PCI vendor id, as 0x10de.
    std::string driver;       ///< Kernel driver, as "nvidia" or "amdgpu".
    bool boot = false;        ///< The one the system started on (the default).
    bool integrated = false;  ///< Part of the processor, sharing its memory.
};

/// The GPUs under a sysfs root (normally "/sys"), in the order of their cards.
/// Empty if there is no such tree (not Linux).
[[nodiscard]] std::vector<GpuDevice> list_gpus(const std::filesystem::path& sysfs = "/sys");

/// The best of them: a discrete GPU before an integrated one, then the one the
/// system started on. nullptr if there are none.
[[nodiscard]] const GpuDevice* best_gpu(const std::vector<GpuDevice>& gpus);

using Environment = std::vector<std::pair<std::string, std::string>>;

/// The environment variables that make the OpenGL drivers draw on the best
/// GPU; none if that is already the default.
[[nodiscard]] Environment gpu_environment(const std::vector<GpuDevice>& gpus);

/// Those that make them draw on this GPU, whichever it is.
[[nodiscard]] Environment gpu_environment(const GpuDevice& gpu);

/// The variables gpu_environment() sets, to clear before setting others.
[[nodiscard]] std::vector<std::string> gpu_variables();

/// The GPU the drivers take with these values of DRI_PRIME and
/// __NV_PRIME_RENDER_OFFLOAD (nullptr: unset); -1 if it cannot be told.
[[nodiscard]] int gpu_in_use(const std::vector<GpuDevice>& gpus, const char* dri_prime, const char* nv_offload);

/// A short name for each GPU, as "NVIDIA" or "Intel", told apart by their
/// bus when two have the same maker.
[[nodiscard]] std::vector<std::string> gpu_labels(const std::vector<GpuDevice>& gpus);

}  // namespace sphorex::viewer
