#include "versions.h"
#include <cstring>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
namespace offcut
{
const raster& current_pixels(const layer& l)
{
    if (l.version)
        if (const auto* v = find_version(l, l.version); v && v->image.valid() && v->image.width == l.image.width && v->image.height == l.image.height)
            return v->image;
    return l.image;
}
item_version* find_version(layer& l, uint32_t id)
{
    for (auto& v : l.versions)
        if (v.id == id)
            return &v;
    return nullptr;
}
const item_version* find_version(const layer& l, uint32_t id)
{
    return find_version(const_cast<layer&>(l), id);
}
uint32_t next_version_id(const layer& l)
{
    uint32_t next = 1;
    for (const auto& v : l.versions)
        next = std::max(next, v.id + 1);
    return next;
}
uint32_t add_version(layer& l, item_version v)
{
    if (!v.image.valid())
        throw std::runtime_error("The AI result has no image.");
    if (v.parent && !find_version(l, v.parent))
        v.parent = 0;
    if (v.image.width != l.image.width || v.image.height != l.image.height)
        v.image = fit_raster(v.image, l.image.width, l.image.height);
    v.id = next_version_id(l);
    v.previous = l.version;
    if (v.state == review_state::none)
        v.state = review_state::pending;
    l.versions.push_back(std::move(v));
    l.version = l.versions.back().id;
    return l.version;
}
bool set_current_version(layer& l, uint32_t id)
{
    if (id && !find_version(l, id))
        return false;
    l.version = id;
    return true;
}
bool discard_version(layer& l, uint32_t id)
{
    const auto it = std::ranges::find(l.versions, id, &item_version::id);
    if (!id || it == l.versions.end())
        return false;
    const uint32_t parent = it->parent, previous = it->previous;
    l.versions.erase(it);
    for (auto& v : l.versions)
    {
        if (v.parent == id)
            v.parent = parent;
        if (v.previous == id)
            v.previous = parent;
    }
    if (l.version == id)
        l.version = previous && find_version(l, previous) ? previous : parent && find_version(l, parent) ? parent : 0;
    return true;
}
bool drifted(const layer& l, const item_version& v)
{
    const auto* parent = v.parent ? find_version(l, v.parent) : nullptr;
    return parent && parent->issues >= 0 && v.issues > parent->issues;
}
bool to_review(const layer& l)
{
    return std::ranges::any_of(l.versions, [](const item_version& v) { return v.state == review_state::pending; });
}
std::vector<version_cell> version_layout(const layer& l)
{
    std::vector<version_cell> cells{{0, 0, 0}};
    struct row_end
    {
        uint32_t id;
        int column;
    };
    std::vector<row_end> rows{{0, 0}};
    const auto cell_of = [&](uint32_t id) -> const version_cell*
    {
        for (const auto& c : cells)
            if (c.id == id)
                return &c;
        return nullptr;
    };
    const auto parent_of = [&](uint32_t id) -> uint32_t
    {
        const auto* v = find_version(l, id);
        return v ? v->parent : 0;
    };
    for (const auto& v : l.versions)
    {
        const auto* p = cell_of(v.parent);
        if (!p)
            p = &cells.front();
        const int row = p->row, column = p->column;
        auto& end = rows[size_t(row)];
        if (end.id == v.parent || (end.id != 0 && parent_of(end.id) == v.parent))
        {
            end = {v.id, end.column + 1};
            cells.push_back({v.id, row, end.column});
        }
        else
        {
            rows.push_back({v.id, column + 1});
            cells.push_back({v.id, int(rows.size()) - 1, column + 1});
        }
    }
    return cells;
}
std::vector<std::string> thread_requests(const layer& l, uint32_t id)
{
    std::vector<const item_version*> chain;
    for (const auto* v = find_version(l, id); v && chain.size() < 64; v = v->parent ? find_version(l, v->parent) : nullptr)
        chain.push_back(v);
    std::ranges::reverse(chain);
    std::vector<std::string> out;
    for (const auto* v : chain)
    {
        std::string s = v->task.empty() ? std::string("Reimagine") : v->task;
        if (s == "Reimagine")
            s = "reimagined as a shadowbox";
        else if (s == "Try again")
            continue;  // the same request again: nothing new was asked
        else
        {
            std::ranges::transform(s, s.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; });
        }
        if (!v->instructions.empty())
            s += ": “" + v->instructions + "”";
        out.push_back(std::move(s));
    }
    return out;
}
namespace
{
constexpr uint8_t band_grey = 128;
}
banding bands_for(int pw, int ph, int width, int height)
{
    banding b{width, height, 0, 0, width, height};
    if (pw <= 0 || ph <= 0 || width <= 0 || height <= 0)
        return b;
    const double picture = double(pw) / ph, canvas = double(width) / height;
    if (std::abs(picture / canvas - 1) <= .02)
        return b;
    if (picture < canvas)
        b.w = std::clamp(int(std::lround(height * picture)), 1, width), b.x = (width - b.w) / 2;
    else
        b.h = std::clamp(int(std::lround(width / picture)), 1, height), b.y = (height - b.h) / 2;
    return b;
}
raster add_bands(const raster& picture, const banding& b)
{
    raster out{b.width, b.height, std::vector<uint8_t>(size_t(b.width) * b.height * 4, band_grey)};
    for (size_t p = 3; p < out.rgba.size(); p += 4)
        out.rgba[p] = 255;
    const auto inner = fit_raster(picture, b.w, b.h);
    for (int y = 0; y < b.h; ++y)
        std::memcpy(out.rgba.data() + (size_t(b.y + y) * b.width + b.x) * 4, inner.rgba.data() + size_t(y) * b.w * 4, size_t(b.w) * 4);
    return out;
}
raster trim_bands(const raster& reply, const banding& b)
{
    if (!reply.valid() || !b.needed())
        return reply;
    const int w = reply.width, h = reply.height;
    const auto grey = [&](int x, int y)
    {
        const auto* p = reply.rgba.data() + (size_t(y) * w + x) * 4;
        return std::ranges::all_of(std::array{p[0], p[1], p[2]}, [](int v) { return std::abs(v - int(band_grey)) <= 24; }) &&
               std::max({p[0], p[1], p[2]}) - std::min({p[0], p[1], p[2]}) <= 16;
    };
    const bool sides = b.w != b.width;
    const int along = sides ? w : h, across = sides ? h : w;
    const double scale = double(along) / (sides ? b.width : b.height);
    // How deep the band is from one end; as asked for when it can't be told.
    const auto depth = [&](bool far_end, double asked)
    {
        int n = 0;
        for (; n < along / 2; ++n)
        {
            const int at = far_end ? along - 1 - n : n;
            int like = 0;
            for (int i = 0; i < across; ++i)
                like += sides ? grey(at, i) : grey(i, at);
            if (like * 100 < across * 85)
                break;
        }
        return n >= asked * .4 && n <= asked * 1.6 ? n : int(std::lround(asked));
    };
    const int before = depth(false, (sides ? b.x : b.y) * scale);
    const int after = depth(true, (sides ? b.width - b.x - b.w : b.height - b.y - b.h) * scale);
    const int x0 = sides ? before : 0, y0 = sides ? 0 : before;
    const int cw = std::max(1, sides ? w - before - after : w), ch = std::max(1, sides ? h : h - before - after);
    raster out{cw, ch, std::vector<uint8_t>(size_t(cw) * ch * 4)};
    for (int y = 0; y < ch; ++y)
        std::memcpy(out.rgba.data() + size_t(y) * cw * 4, reply.rgba.data() + (size_t(y0 + y) * w + x0) * 4, size_t(cw) * 4);
    return out;
}
std::pair<int, int> drawing_size(const raster& drawing, double width_mm, double height_mm)
{
    const int longest = std::clamp(std::max(drawing.width, drawing.height), 64, 2048);
    const double aspect = width_mm / std::max(height_mm, 1e-6);
    return aspect >= 1 ? std::pair{longest, std::max(1, int(std::lround(longest / aspect)))}
                       : std::pair{std::max(1, int(std::lround(longest * aspect))), longest};
}
raster paint_changes(const raster& drawing, const raster& before, const raster& after)
{
    if (!drawing.valid() || !after.valid() || before.width != after.width || before.height != after.height)
        throw std::runtime_error("The edit doesn't match the drawing.");
    const int w = after.width, h = after.height;
    if (drawing.width == w && drawing.height == h)
        return after;
    const auto at = [](const raster& r, int x, int y) { return r.rgba.data() + (size_t(y) * r.width + x) * 4; };
    // Cells the edit changed, and one cell round them: there the drawing's
    // own pixels give way, as an edge moved by up to a cell.
    std::vector<uint8_t> changed(size_t(w) * h), near(size_t(w) * h);
    bool any = false;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (std::memcmp(at(before, x, y), at(after, x, y), 3))
                changed[size_t(y) * w + x] = 1, any = true;
    if (!any)
        return drawing;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (changed[size_t(y) * w + x])
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        if (x + dx >= 0 && x + dx < w && y + dy >= 0 && y + dy < h)
                            near[size_t(y + dy) * w + x + dx] = 1;
    raster out = drawing;
    // The drawing cover-cropped to the grid, as fit_raster and the sheets do.
    const double scale = std::max(double(w) / drawing.width, double(h) / drawing.height);
    const double left = (drawing.width - w / scale) / 2, top = (drawing.height - h / scale) / 2;
    for (int y = 0; y < drawing.height; ++y)
    {
        const double gy = (y + .5 - top) * scale - .5;
        if (gy < -.5 || gy > h - .5)
            continue;
        for (int x = 0; x < drawing.width; ++x)
        {
            const double gx = (x + .5 - left) * scale - .5;
            if (gx < -.5 || gx > w - .5)
                continue;
            const int cx = std::clamp(int(std::lround(gx)), 0, w - 1), cy = std::clamp(int(std::lround(gy)), 0, h - 1);
            if (!near[size_t(cy) * w + cx])
                continue;
            // The colour with the most weight among the four cells around
            // this point (bilinear): edges between flat colours come out as
            // smooth curves through the cells' centres.
            const int x0 = std::clamp(int(std::floor(gx)), 0, w - 1), y0 = std::clamp(int(std::floor(gy)), 0, h - 1);
            const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
            const double fx = std::clamp(gx - x0, 0., 1.), fy = std::clamp(gy - y0, 0., 1.);
            const uint8_t* cells[4] = {at(after, x0, y0), at(after, x1, y0), at(after, x0, y1), at(after, x1, y1)};
            const double weight[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
            int best = 0;
            double best_weight = -1;
            for (int i = 0; i < 4; ++i)
            {
                double sum = 0;
                for (int j = 0; j < 4; ++j)
                    if (!std::memcmp(cells[i], cells[j], 3))
                        sum += weight[j];
                if (sum > best_weight)
                    best_weight = sum, best = i;
            }
            // Where the edit left this colour as it was, the drawing's own
            // pixel stays (its antialiasing, its exact shade).
            bool kept = true;
            for (int i = 0; i < 4 && kept; ++i)
                kept = !changed[size_t(i < 2 ? y0 : y1) * w + (i % 2 ? x1 : x0)];
            if (kept)
                continue;
            auto* p = out.rgba.data() + (size_t(y) * drawing.width + x) * 4;
            std::memcpy(p, cells[best], 3);
            p[3] = 255;
        }
    }
    return out;
}
raster fit_raster(const raster& src, int w, int h)
{
    if (!src.valid() || w <= 0 || h <= 0)
        throw std::runtime_error("Cannot resample an empty image.");
    raster out{w, h, std::vector<uint8_t>(size_t(w) * h * 4)};
    const double scale = std::max(double(w) / src.width, double(h) / src.height);
    const double left = (src.width - w / scale) / 2, top = (src.height - h / scale) / 2;
    for (int y = 0; y < h; ++y)
    {
        const double sy0 = top + y / scale, sy1 = top + (y + 1) / scale;
        const int y0 = std::clamp(int(std::floor(sy0)), 0, src.height - 1), y1 = std::clamp(int(std::ceil(sy1)), y0 + 1, src.height);
        for (int x = 0; x < w; ++x)
        {
            const double sx0 = left + x / scale, sx1 = left + (x + 1) / scale;
            const int x0 = std::clamp(int(std::floor(sx0)), 0, src.width - 1), x1 = std::clamp(int(std::ceil(sx1)), x0 + 1, src.width);
            uint32_t sum[4] = {};
            for (int yy = y0; yy < y1; ++yy)
                for (int xx = x0; xx < x1; ++xx)
                    for (int c = 0; c < 4; ++c)
                        sum[c] += src.rgba[(size_t(yy) * src.width + xx) * 4 + c];
            const uint32_t n = uint32_t((y1 - y0) * (x1 - x0));
            for (int c = 0; c < 4; ++c)
                out.rgba[(size_t(y) * w + x) * 4 + c] = uint8_t((sum[c] + n / 2) / n);
        }
    }
    return out;
}
void remember_instruction(project& p, const std::string& text)
{
    auto s = text;
    s.erase(0, s.find_first_not_of(" \t\r\n"));
    s.erase(s.find_last_not_of(" \t\r\n") + 1);
    p.instructions = s;
    if (s.empty())
        return;
    std::erase(p.recent_instructions, s);
    p.recent_instructions.insert(p.recent_instructions.begin(), s);
    if (p.recent_instructions.size() > 10)
        p.recent_instructions.resize(10);
}
}  // namespace offcut
