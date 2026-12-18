#pragma once
#include "project.h"
namespace offcut
{
// At most `longest` pixels on the long side. AI replies are read at 2048:
// the drawing is kept as it was made.
source_image read_image(const std::filesystem::path&, int longest = 1024);
// A picture from its file's bytes (PNG, JPEG…).
raster decode_picture(const std::vector<uint8_t>& bytes);
}
