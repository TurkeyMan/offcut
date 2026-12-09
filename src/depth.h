#pragma once
#include <filesystem>
#include <optional>
#include "transform.h"
// Depth for the local split: Depth Anything V2 Small through ONNX Runtime,
// on this computer. Installs the estimator the core's split uses
// (transform.h set_depth_estimator); the model loads on first use.
namespace offcut
{
// The model beside the executable (data/models), if it's there.
std::filesystem::path default_depth_model();
// False (and the split stays by brightness) if the model file is missing.
bool install_depth_estimator(const std::filesystem::path& model = default_depth_model());
// One estimate, loading the model for it (offcut --depth, tests).
std::optional<depth_field> estimate_depth(const raster& picture, const std::filesystem::path& model = default_depth_model());
}  // namespace offcut
