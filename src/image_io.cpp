#include "image_io.h"
#include "versions.h"
#include <rapport/sys.h>
#include <rapport/widgets.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>
namespace offcut
{
raster decode_picture(const std::vector<uint8_t>& bytes)
{
    const auto decoded = rap::sys::decode_image(bytes);
    if (!decoded)
        throw std::runtime_error("Unsupported or invalid image.");
    const auto& d = *decoded;
    raster r{d.width, d.height, std::vector<uint8_t>(size_t(d.width) * d.height * 4)};
    for (size_t i = 0; i < r.rgba.size(); i += 4)
        if (d.format == rap::pixel_format::rgba8)
            std::copy_n(d.pixels.data() + i, 4, r.rgba.data() + i);
        else
        {
            const int a = d.pixels[i + 3];
            r.rgba[i + 3] = uint8_t(a);
            for (int c = 0; c < 3; ++c)
                r.rgba[i + c] = a ? uint8_t(std::min(255, (int(d.pixels[i + 2 - c]) * 255 + a / 2) / a)) : 0;
        }
    return r;
}
source_image read_image(const std::filesystem::path& path, int longest)
{
    const auto size = std::filesystem::file_size(path);
    if (size > 64 * 1024 * 1024)
        throw std::runtime_error("Image exceeds 64 MB: " + utf8(path.filename()));
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> bytes(size);
    in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(size));
    if (!in)
        throw std::runtime_error("Cannot read " + utf8(path.filename()));
    raster full;
    try
    {
        full = decode_picture(bytes);
    }
    catch (const std::exception&)
    {
        throw std::runtime_error("Unsupported or invalid image: " + utf8(path.filename()));
    }
    const double scale = std::min(1., double(longest) / std::max(full.width, full.height));
    if (scale >= 1)
        return {utf8(path.filename()), std::move(full)};
    const int w = std::max(1, int(std::round(full.width * scale))), h = std::max(1, int(std::round(full.height * scale)));
    bool opaque = true;
    for (size_t p = 3; p < full.rgba.size() && opaque; p += 4)
        opaque = full.rgba[p] == 255;
    // Averaged, so edges stay smooth. A cut-out's are sampled: averaging
    // would mix its transparent pixels' black into them.
    if (opaque)
        return {utf8(path.filename()), fit_raster(full, w, h)};
    raster r{w, h, std::vector<uint8_t>(size_t(w) * h * 4)};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            std::copy_n(full.rgba.data() + (size_t(std::min(full.height - 1, int(y / scale))) * full.width + std::min(full.width - 1, int(x / scale))) * 4, 4,
                        r.rgba.data() + (size_t(y) * w + x) * 4);
    return {utf8(path.filename()), std::move(r)};
}
}  // namespace offcut
