#include "depth.h"
#include <onnxruntime_cxx_api.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include "transform.h"
#ifdef _WIN32
#include <windows.h>
#endif
namespace offcut
{
namespace
{
// The model sees the picture at this size on its long side (a multiple of
// its 14 px patches); its depth comes back at the same size.
constexpr int model_side = 518;
struct depth_model
{
    Ort::Env env{ORT_LOGGING_LEVEL_ERROR, "offcut-depth"};
    std::unique_ptr<Ort::Session> session;
    std::string input, output;
    std::mutex lock;  // one run at a time
};
std::unique_ptr<depth_model> load(const std::filesystem::path& file)
{
    auto m = std::make_unique<depth_model>();
    Ort::SessionOptions options;
    options.SetIntraOpNumThreads(int(std::clamp(std::thread::hardware_concurrency(), 1u, 8u)));
    options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    m->session = std::make_unique<Ort::Session>(m->env, file.c_str(), options);
    Ort::AllocatorWithDefaultOptions allocator;
    m->input = m->session->GetInputNameAllocated(0, allocator).get();
    m->output = m->session->GetOutputNameAllocated(0, allocator).get();
    return m;
}
std::optional<depth_field> estimate(depth_model& m, const raster& picture)
{
    if (!picture.valid())
        return std::nullopt;
    const double scale = double(model_side) / std::max(picture.width, picture.height);
    const auto patches = [](double v) { return std::max(14, int(std::lround(v / 14)) * 14); };
    const int w = patches(picture.width * scale), h = patches(picture.height * scale);
    // Resized (bilinear) and normalised as the model was trained: ImageNet
    // mean and deviation, channels first.
    static constexpr std::array<float, 3> mean{.485f, .456f, .406f}, deviation{.229f, .224f, .225f};
    std::vector<float> input(size_t(3) * w * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const float fx = std::clamp((x + .5f) * picture.width / w - .5f, 0.f, float(picture.width - 1));
            const float fy = std::clamp((y + .5f) * picture.height / h - .5f, 0.f, float(picture.height - 1));
            const int x0 = int(fx), y0 = int(fy), x1 = std::min(x0 + 1, picture.width - 1), y1 = std::min(y0 + 1, picture.height - 1);
            const float ax = fx - x0, ay = fy - y0;
            for (int c = 0; c < 3; ++c)
            {
                const auto at = [&](int xx, int yy) { return float(picture.rgba[(size_t(yy) * picture.width + xx) * 4 + c]); };
                const float v = ((at(x0, y0) * (1 - ax) + at(x1, y0) * ax) * (1 - ay) + (at(x0, y1) * (1 - ax) + at(x1, y1) * ax) * ay) / 255.f;
                input[(size_t(c) * h + y) * w + x] = (v - mean[size_t(c)]) / deviation[size_t(c)];
            }
        }
    const std::array<int64_t, 4> shape{1, 3, h, w};
    const auto memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    auto tensor = Ort::Value::CreateTensor<float>(memory, input.data(), input.size(), shape.data(), shape.size());
    const char* in[] = {m.input.c_str()};
    const char* out[] = {m.output.c_str()};
    std::scoped_lock hold(m.lock);
    auto result = m.session->Run(Ort::RunOptions{nullptr}, in, &tensor, 1, out, 1);
    const auto dims = result[0].GetTensorTypeAndShapeInfo().GetShape();
    if (dims.size() < 2)
        return std::nullopt;
    const int ow = int(dims.back()), oh = int(dims[dims.size() - 2]);
    const float* d = result[0].GetTensorData<float>();
    // Relative inverse depth (larger is nearer), stretched to 0..1 between
    // its 1st and 99th percentiles so a stray value doesn't flatten the rest.
    std::vector<float> sorted(d, d + size_t(ow) * oh);
    std::ranges::sort(sorted);
    const float lo = sorted[sorted.size() / 100], hi = sorted[sorted.size() - 1 - sorted.size() / 100];
    depth_field f{ow, oh, std::vector<float>(size_t(ow) * oh)};
    for (size_t i = 0; i < f.nearness.size(); ++i)
        f.nearness[i] = hi > lo ? std::clamp((d[i] - lo) / (hi - lo), 0.f, 1.f) : .5f;
    return f;
}
}  // namespace
std::filesystem::path default_depth_model()
{
#ifdef _WIN32
    wchar_t buffer[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameW(nullptr, buffer, DWORD(std::size(buffer)));
    if (n > 0 && n < std::size(buffer))
        return std::filesystem::path(buffer).parent_path() / "data" / "models" / "depth-anything-v2-small.onnx";
#endif
    return {};
}
std::optional<depth_field> estimate_depth(const raster& picture, const std::filesystem::path& model)
{
    auto m = load(model);
    return estimate(*m, picture);
}
bool install_depth_estimator(const std::filesystem::path& model)
{
    std::error_code ec;
    if (model.empty() || !std::filesystem::is_regular_file(model, ec))
        return false;
    // Loaded on first use, once; a model that won't load leaves the split
    // by brightness.
    struct shared
    {
        std::once_flag once;
        std::unique_ptr<depth_model> model;
    };
    auto s = std::make_shared<shared>();
    set_depth_estimator(
        [s, model](const raster& picture) -> std::optional<depth_field>
        {
            std::call_once(s->once,
                           [&]
                           {
                               try
                               {
                                   s->model = load(model);
                               }
                               catch (const std::exception&)
                               {
                               }
                           });
            if (!s->model)
                return std::nullopt;
            return estimate(*s->model, picture);
        });
    return true;
}
}  // namespace offcut
