#include "composition.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <format>
#include <stdexcept>
#include <unordered_map>
namespace offcut
{
namespace
{
int distance2(const rgb& a, const uint8_t* b)
{
    const int dr = a[0] - b[0], dg = a[1] - b[1], db = a[2] - b[2];
    return dr * dr + dg * dg + db * db;
}
// Nearest of `colours`, cached by 15-bit colour (antialiasing repeats).
struct nearest_cache
{
    const std::vector<rgb>& colours;
    std::unordered_map<uint32_t, int> seen;
    int operator()(const uint8_t* p)
    {
        const uint32_t key = uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2];
        if (const auto it = seen.find(key); it != seen.end())
            return it->second;
        int best = 0, best_d = INT_MAX;
        for (int i = 0; i < int(colours.size()); ++i)
            if (const int d = distance2(colours[size_t(i)], p); d < best_d)
                best_d = d, best = i;
        seen.emplace(key, best);
        return best;
    }
};
// The drawing's pixels as places in `from`, the nearest colour each, with
// one-pixel slivers given to their neighbours.
std::vector<uint8_t> labelled(const raster& drawing, const std::vector<rgb>& from)
{
    if (from.size() > 255)
        throw std::runtime_error("Too many colours to map.");
    const int w = drawing.width, h = drawing.height;
    std::vector<uint8_t> label(size_t(w) * h), next;
    nearest_cache nearest{from, {}};
    for (size_t p = 0; p < label.size(); ++p)
        label[p] = uint8_t(nearest(drawing.rgba.data() + p * 4));
    // An antialiased edge between two colours can be nearest a third: a
    // sliver a pixel wide along the edge, which would be a thread of card.
    // Two 3×3 passes give each such pixel to its neighbours' majority.
    std::vector<int> votes(from.size());
    for (int pass = 0; pass < 2; ++pass)
    {
        next = label;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const size_t p = size_t(y) * w + x;
                std::ranges::fill(votes, 0);
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        if (x + dx >= 0 && x + dx < w && y + dy >= 0 && y + dy < h)
                            ++votes[label[size_t(y + dy) * w + x + dx]];
                if (votes[label[p]] > 2)
                    continue;
                const auto best = std::ranges::max_element(votes) - votes.begin();
                if (votes[size_t(best)] >= 4)
                    next[p] = uint8_t(best);
            }
        label.swap(next);
    }
    return label;
}
raster painted(const raster& drawing, const std::vector<uint8_t>& label, const std::vector<rgb>& to)
{
    raster out{drawing.width, drawing.height, std::vector<uint8_t>(label.size() * 4)};
    for (size_t p = 0; p < label.size(); ++p)
    {
        const auto& c = to[label[p]];
        out.rgba[p * 4] = c[0], out.rgba[p * 4 + 1] = c[1], out.rgba[p * 4 + 2] = c[2], out.rgba[p * 4 + 3] = 255;
    }
    return out;
}
// The area (joined pixels of one label) holding `seed`; `seen` marks it.
std::vector<size_t> area_at(const std::vector<uint8_t>& label, int w, int h, size_t seed, std::vector<uint8_t>& seen)
{
    std::vector<size_t> area{seed};
    seen[seed] = 1;
    for (size_t i = 0; i < area.size(); ++i)
    {
        const size_t p = area[i];
        const auto visit = [&](size_t q)
        {
            if (!seen[q] && label[q] == label[seed])
                seen[q] = 1, area.push_back(q);
        };
        const int x = int(p % size_t(w)), y = int(p / size_t(w));
        if (x > 0)
            visit(p - 1);
        if (x + 1 < w)
            visit(p + 1);
        if (y > 0)
            visit(p - size_t(w));
        if (y + 1 < h)
            visit(p + size_t(w));
    }
    return area;
}
}  // namespace
std::vector<drawing_colour> drawing_colours(const raster& drawing, const depth_field* depth, size_t most)
{
    if (!drawing.valid())
        return {};
    const int w = drawing.width, h = drawing.height;
    const auto at = [&](int x, int y) { return drawing.rgba.data() + (size_t(y) * w + x) * 4; };
    // Flat pixels: like their four neighbours. Antialiased edges and noise
    // aren't, so they don't make colours of their own.
    std::vector<uint8_t> flat(size_t(w) * h);
    const auto like = [](const uint8_t* a, const uint8_t* b) { return std::abs(a[0] - b[0]) <= 6 && std::abs(a[1] - b[1]) <= 6 && std::abs(a[2] - b[2]) <= 6; };
    struct bin
    {
        double r = 0, g = 0, b = 0;
        size_t n = 0;
    };
    std::unordered_map<uint32_t, bin> bins;
    size_t flat_count = 0;
    for (int y = 1; y + 1 < h; ++y)
        for (int x = 1; x + 1 < w; ++x)
        {
            const auto* p = at(x, y);
            if (!like(p, at(x - 1, y)) || !like(p, at(x + 1, y)) || !like(p, at(x, y - 1)) || !like(p, at(x, y + 1)))
                continue;
            flat[size_t(y) * w + x] = 1;
            ++flat_count;
            auto& b = bins[uint32_t(p[0] >> 2) << 12 | uint32_t(p[1] >> 2) << 6 | uint32_t(p[2] >> 2)];
            b.r += p[0], b.g += p[1], b.b += p[2], ++b.n;
        }
    if (!flat_count)
        return {};
    // Bins, largest first, joined into colours: a shade within about 9 steps
    // of a colour is that colour (the robots' two purples, 12 apart, aren't).
    std::vector<bin> order;
    for (const auto& [k, b] : bins)
        order.push_back(b);
    std::ranges::sort(order, [](const bin& a, const bin& b) { return a.n > b.n; });
    std::vector<bin> joined;
    for (const auto& b : order)
    {
        const double r = b.r / b.n, g = b.g / b.n, bl = b.b / b.n;
        bin* into = nullptr;
        double best = 9.5 * 9.5;
        for (auto& j : joined)
        {
            const double dr = j.r / j.n - r, dg = j.g / j.n - g, db = j.b / j.n - bl;
            if (const double d = dr * dr + dg * dg + db * db; d < best)
                best = d, into = &j;
        }
        if (into)
            into->r += b.r, into->g += b.g, into->b += b.b, into->n += b.n;
        else
            joined.push_back(b);
    }
    std::ranges::sort(joined, [](const bin& a, const bin& b) { return a.n > b.n; });
    std::vector<rgb> colours;
    for (const auto& j : joined)
        if (colours.size() < most && j.n * 1000 >= size_t(w) * h)
            colours.push_back({uint8_t(std::lround(j.r / j.n)), uint8_t(std::lround(j.g / j.n)), uint8_t(std::lround(j.b / j.n))});
    if (colours.empty())
        return {};
    // Every pixel to its nearest colour: shares count edges too; centres and
    // extents only the flat pixels (an edge pixel could go either way).
    std::vector<drawing_colour> out(colours.size());
    std::vector<size_t> all(colours.size()), flats(colours.size());
    std::vector<double> sx(colours.size()), sy(colours.size()), near_sum(colours.size());
    std::vector<size_t> near_n(colours.size());
    std::vector<std::vector<int>> xs(colours.size()), ys(colours.size());
    std::vector<int> label(size_t(w) * h);
    nearest_cache nearest{colours, {}};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const int c = nearest(at(x, y));
            label[size_t(y) * w + x] = c;
            ++all[size_t(c)];
            if (!flat[size_t(y) * w + x])
                continue;
            ++flats[size_t(c)];
            sx[size_t(c)] += x, sy[size_t(c)] += y;
            if ((x + y) % 4 == 0)
                xs[size_t(c)].push_back(x), ys[size_t(c)].push_back(y);
            if (depth)
            {
                const int dx = std::clamp(int((x + .5) * depth->width / w), 0, depth->width - 1);
                const int dy = std::clamp(int((y + .5) * depth->height / h), 0, depth->height - 1);
                near_sum[size_t(c)] += depth->nearness[size_t(dy) * depth->width + dx];
                ++near_n[size_t(c)];
            }
        }
    // Pieces: on a coarse grid (about 200 px across), areas of the colour
    // at least 0.05% of the picture.
    const int step = std::max(1, std::max(w, h) / 200), gw = (w + step - 1) / step, gh = (h + step - 1) / step;
    std::vector<int> grid(size_t(gw) * gh, -1);
    for (int y = 0; y < gh; ++y)
        for (int x = 0; x < gw; ++x)
            grid[size_t(y) * gw + x] = label[size_t(std::min(h - 1, y * step + step / 2)) * w + std::min(w - 1, x * step + step / 2)];
    std::vector<uint8_t> seen(grid.size());
    std::vector<int> stack;
    const size_t piece_min = std::max<size_t>(1, grid.size() / 2000);
    for (size_t start = 0; start < grid.size(); ++start)
    {
        if (seen[start])
            continue;
        const int c = grid[start];
        size_t size = 0;
        stack = {int(start)};
        seen[start] = 1;
        while (!stack.empty())
        {
            const int i = stack.back();
            stack.pop_back();
            ++size;
            const int x = i % gw, y = i / gw;
            for (const auto [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
                if (x + dx >= 0 && x + dx < gw && y + dy >= 0 && y + dy < gh)
                    if (const int j = (y + dy) * gw + x + dx; !seen[size_t(j)] && grid[size_t(j)] == c)
                        seen[size_t(j)] = 1, stack.push_back(j);
        }
        if (size >= piece_min)
            ++out[size_t(c)].pieces;
    }
    const auto quantile = [](std::vector<int>& v, double q)
    {
        if (v.empty())
            return 0;
        const auto k = size_t(std::clamp(q, 0., 1.) * double(v.size() - 1));
        std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(k), v.end());
        return v[k];
    };
    for (size_t c = 0; c < colours.size(); ++c)
    {
        auto& o = out[c];
        o.colour = colours[c];
        o.share = double(all[c]) / (double(w) * h);
        if (flats[c])
            o.x = sx[c] / flats[c] / w, o.y = sy[c] / flats[c] / h;
        // The extent without its stray 1% at either end.
        o.left = double(quantile(xs[c], .01)) / w, o.right = double(quantile(xs[c], .99) + 1) / w;
        o.top = double(quantile(ys[c], .01)) / h, o.bottom = double(quantile(ys[c], .99) + 1) / h;
        if (near_n[c])
            o.nearness = near_sum[c] / double(near_n[c]);
    }
    std::ranges::stable_sort(out, [](const drawing_colour& a, const drawing_colour& b) { return a.share > b.share; });
    // The areas, on the labels a plan is applied with: 0.2% of the picture
    // or more, the twelve largest of a colour.
    for (size_t c = 0; c < out.size(); ++c)
        colours[c] = out[c].colour;
    const auto labels = labelled(drawing, colours);
    std::vector<uint8_t> taken(labels.size());
    for (size_t p = 0; p < labels.size(); ++p)
    {
        if (taken[p])
            continue;
        const auto pixels = area_at(labels, w, h, p, taken);
        if (pixels.size() * 500 < labels.size())
            continue;
        int x0 = w, y0 = h, x1 = 0, y1 = 0;
        for (const size_t q : pixels)
        {
            const int x = int(q % size_t(w)), y = int(q / size_t(w));
            x0 = std::min(x0, x), x1 = std::max(x1, x + 1), y0 = std::min(y0, y), y1 = std::max(y1, y + 1);
        }
        out[labels[p]].areas.push_back({double(pixels.size()) / double(labels.size()), double(x0) / w, double(y0) / h, double(x1) / w, double(y1) / h, p});
    }
    for (auto& o : out)
    {
        std::ranges::stable_sort(o.areas, [](const auto& a, const auto& b) { return a.share > b.share; });
        if (o.areas.size() > 12)
            o.areas.resize(12);
        if (o.areas.size() == 1)
            o.areas.clear();
    }
    return out;
}
std::string drawing_colours_json(const std::vector<drawing_colour>& colours)
{
    std::string out = "[";
    for (size_t i = 0; i < colours.size(); ++i)
    {
        const auto& c = colours[i];
        out += std::format("{}{{\"id\":\"c{}\",\"colour\":\"#{:02x}{:02x}{:02x}\",\"share_percent\":{:.1f},\"centre\":[{:.2f},{:.2f}],"
                           "\"extent\":[{:.2f},{:.2f},{:.2f},{:.2f}],\"pieces\":{}",
                           i ? "," : "", i + 1, c.colour[0], c.colour[1], c.colour[2], c.share * 100, c.x, c.y, c.left, c.top, c.right, c.bottom, c.pieces);
        if (c.nearness >= 0)
            out += std::format(",\"nearness\":{:.2f}", c.nearness);
        std::string shades;
        for (size_t k = 0; k < colours.size(); ++k)
            if (k != i && std::hypot(colours[k].colour[0] - c.colour[0], colours[k].colour[1] - c.colour[1], colours[k].colour[2] - c.colour[2]) <= 2 * close_shades)
                shades += std::format("{}\"c{}\"", shades.empty() ? "" : ",", k + 1);
        if (!shades.empty())
            out += ",\"close_to\":[" + shades + "]";
        if (!c.areas.empty())
        {
            out += ",\"areas\":[";
            for (size_t k = 0; k < c.areas.size(); ++k)
                out += std::format("{}{{\"id\":\"c{}{}\",\"share_percent\":{:.1f},\"extent\":[{:.2f},{:.2f},{:.2f},{:.2f}]}}", k ? "," : "", i + 1,
                                   char('a' + k), c.areas[k].share * 100, c.areas[k].left, c.areas[k].top, c.areas[k].right, c.areas[k].bottom);
            out += "]";
        }
        out += "}";
    }
    return out + "]";
}
raster recolour(const raster& drawing, const std::vector<rgb>& from, const std::vector<rgb>& to)
{
    if (!drawing.valid() || from.empty() || from.size() != to.size())
        throw std::runtime_error("The colour map doesn't match.");
    return painted(drawing, labelled(drawing, from), to);
}
}  // namespace offcut
namespace offcut
{
namespace
{
// Which pixels lie in a k × k square of their own layer.
std::vector<uint8_t> in_squares(const std::vector<uint8_t>& layer, int w, int h, int k)
{
    const size_t n = layer.size();
    std::vector<uint8_t> kept(n);
    if (w < k || h < k)
        return kept;
    // The largest one-layer square ending at each pixel; those big enough
    // keep all their pixels.
    std::vector<int> side(n), cover((size_t(w) + 1) * (size_t(h) + 1));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const size_t p = size_t(y) * w + x;
            const auto l = layer[p];
            side[p] = x && y && layer[p - 1] == l && layer[p - w] == l && layer[p - w - 1] == l ? std::min({side[p - 1], side[p - w], side[p - w - 1]}) + 1 : 1;
            if (side[p] < k)
                continue;
            const auto at = [&](int cx, int cy) -> int& { return cover[size_t(cy) * (size_t(w) + 1) + size_t(cx)]; };
            const int x0 = x + 1 - k, y0 = y + 1 - k;
            ++at(x0, y0), --at(x + 1, y0), --at(x0, y + 1), ++at(x + 1, y + 1);
        }
    std::vector<int> above(size_t(w) + 1);
    for (int y = 0; y < h; ++y)
    {
        int run = 0;
        for (int x = 0; x < w; ++x)
        {
            run += cover[size_t(y) * (size_t(w) + 1) + size_t(x)];
            above[size_t(x)] += run;
            if (above[size_t(x)] > 0)
                kept[size_t(y) * w + x] = 1;
        }
    }
    return kept;
}
// Details too thin to cut made `thick` pixels wide: a violin's bow, a sword, a
// seam. Only what was drawn: at least a fifth of that wide, and an arm of a
// shape of its layer or a line of some length. Thinner is the blend between
// two colours, shorter a corner or a speck.
void thicken_details(std::vector<uint8_t>& layer, int w, int h, int thick, int finest)
{
    const int drawn = std::max(3, int(std::lround(thick * .2)));
    if (thick <= drawn || w < thick || h < thick)
        return;
    const size_t n = layer.size();
    const auto wide = in_squares(layer, w, h, thick), real = in_squares(layer, w, h, drawn);
    // Steps to another layer, diagonals counting one.
    std::vector<int> depth(n);
    const auto near = [&](size_t p, size_t q) { return layer[q] == layer[p] ? depth[q] + 1 : 1; };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const size_t p = size_t(y) * w + x;
            int d = thick;
            if (x)
                d = std::min(d, near(p, p - 1));
            if (y)
                d = std::min(d, near(p, p - w));
            if (x && y)
                d = std::min(d, near(p, p - w - 1));
            if (x + 1 < w && y)
                d = std::min(d, near(p, p - w + 1));
            depth[p] = d;
        }
    for (int y = h - 1; y >= 0; --y)
        for (int x = w - 1; x >= 0; --x)
        {
            const size_t p = size_t(y) * w + x;
            int d = depth[p];
            if (x + 1 < w)
                d = std::min(d, near(p, p + 1));
            if (y + 1 < h)
                d = std::min(d, near(p, p + w));
            if (x + 1 < w && y + 1 < h)
                d = std::min(d, near(p, p + w + 1));
            if (x && y + 1 < h)
                d = std::min(d, near(p, p + w - 1));
            depth[p] = d;
        }
    std::vector<std::vector<uint32_t>> middles(256);  // by layer
    std::vector<uint8_t> seen(n), keeps(n);  // keeps: a skull on a flag, not covered by the flag round it made thicker
    for (size_t start = 0; start < n; ++start)
    {
        if (seen[start] || wide[start] || !real[start])
            continue;
        std::vector<uint32_t> part{uint32_t(start)};
        seen[start] = 1;
        bool arm = false;
        int x0 = w, y0 = h, x1 = 0, y1 = 0;
        for (size_t i = 0; i < part.size(); ++i)
        {
            const int x = int(part[i] % uint32_t(w)), y = int(part[i] / uint32_t(w));
            x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                {
                    if (x + dx < 0 || y + dy < 0 || x + dx >= w || y + dy >= h)
                        continue;
                    const size_t q = size_t(y + dy) * w + x + dx;
                    if (layer[q] != layer[start])
                        continue;
                    arm |= wide[q] != 0;
                    if (!seen[q] && !wide[q] && real[q])
                        seen[q] = 1, part.push_back(uint32_t(q));
                }
        }
        if (std::hypot(x1 - x0 + 1, y1 - y0 + 1) < thick * (arm ? 1.2 : 3.))
            continue;
        for (const auto p : part)
        {
            keeps[p] = !arm;
            const int x = int(p % uint32_t(w)), y = int(p / uint32_t(w));
            bool middle = true;
            for (int dy = -1; dy <= 1 && middle; ++dy)
                for (int dx = -1; dx <= 1 && middle; ++dx)
                    if (x + dx >= 0 && y + dy >= 0 && x + dx < w && y + dy < h)
                        if (const size_t q = size_t(y + dy) * w + x + dx; layer[q] == layer[p] && depth[q] > depth[p])
                            middle = false;
            if (middle)
                middles[layer[p]].push_back(p);
        }
    }
    // The middle of a narrow gap stays open: two cheering sailors stay two, not
    // one block. Card has a least width to hold; an opening can be finer. Only
    // where both sides are one piece: round a skull's eyes there is nothing to
    // keep apart, and a loose piece is held by what it joins.
    std::vector<uint32_t> piece(n);
    for (size_t start = 0, next = 0; start < n; ++start)
    {
        if (piece[start])
            continue;
        std::vector<uint32_t> part{uint32_t(start)};
        piece[start] = uint32_t(++next);
        for (size_t i = 0; i < part.size(); ++i)
        {
            const size_t p = part[i];
            const int x = int(p % size_t(w)), y = int(p / size_t(w));
            for (const auto [there, q] : {std::pair{x > 0, p - 1}, {x + 1 < w, p + 1}, {y > 0, p - size_t(w)}, {y + 1 < h, p + size_t(w)}})
                if (there && !piece[q] && layer[q] == layer[start])
                    piece[q] = uint32_t(next), part.push_back(uint32_t(q));
        }
    }
    // As fine as drop_slivers keeps; pushing the card aside for more breaks
    // thin details off what they join.
    const int open = std::max(3, finest);
    for (size_t p = 0; p < n; ++p)
    {
        if (!real[p] || !layer[p] || depth[p] * 4 > thick * 3)
            continue;
        const int x = int(p % size_t(w)), y = int(p / size_t(w));
        bool middle = true;
        for (int dy = -1; dy <= 1 && middle; ++dy)
            for (int dx = -1; dx <= 1 && middle; ++dx)
                if (x + dx >= 0 && y + dy >= 0 && x + dx < w && y + dy < h)
                    if (const size_t q = size_t(y + dy) * w + x + dx; layer[q] == layer[p] && depth[q] > depth[p])
                        middle = false;
        if (!middle)
            continue;
        // The piece of nearer card that way, 0 for none.
        const auto nearer = [&](int dx, int dy) -> uint32_t
        {
            for (int i = 1; i <= thick; ++i)
            {
                const int qx = x + dx * i, qy = y + dy * i;
                if (qx < 0 || qy < 0 || qx >= w || qy >= h)
                    return 0;
                if (const size_t q = size_t(qy) * w + qx; layer[q] != layer[p])
                    return layer[q] < layer[p] ? piece[q] : 0;
            }
            return 0;
        };
        const auto between = [&](int dx, int dy)
        {
            const auto one = nearer(dx, dy);
            return one && one == nearer(-dx, -dy);
        };
        if (!between(1, 0) && !between(0, 1) && !between(1, 1) && !between(1, -1))
            continue;
        for (int qy = std::max(0, y - open / 2); qy < std::min(h, y - open / 2 + open); ++qy)
            for (int qx = std::max(0, x - open / 2); qx < std::min(w, x - open / 2 + open); ++qx)
                if (const size_t q = size_t(qy) * w + qx; layer[q] == layer[p])
                    keeps[q] = 1;
    }
    // The nearest layer last: where two meet, it is what's seen.
    for (size_t l = middles.size(); l-- > 0;)
        for (const auto p : middles[l])
        {
            const int x = int(p % uint32_t(w)) - thick / 2, y = int(p / uint32_t(w)) - thick / 2;
            for (int qy = std::max(0, y); qy < std::min(h, y + thick); ++qy)
                for (int qx = std::max(0, x); qx < std::min(w, x + thick); ++qx)
                    if (const size_t q = size_t(qy) * w + qx; !keeps[q])
                        layer[q] = uint8_t(l);
        }
}
// How wide a detail is made, in a drawing's pixels, `finest` being half the
// Min. width: a little over it, as the sheets are cut on a coarser grid.
int cuttable(int finest, int w, int h)
{
    return 2 * finest + (std::max(w, h) + 639) / 640;
}
// Pixels in no `finest` × `finest` square of their own layer, and areas too
// small to be one, given to the nearest layer that has one.
void drop_slivers(std::vector<uint8_t>& layer, int w, int h, int finest)
{
    if (finest < 2 || w < finest || h < finest)
        return;
    const size_t n = layer.size();
    auto kept = in_squares(layer, w, h, finest);
    std::vector<uint32_t> queue;
    // An area of one square and little more is still a speck.
    std::vector<uint8_t> seen(n);
    for (size_t p = 0; p < n; ++p)
        seen[p] = !kept[p];
    for (size_t p = 0; p < n; ++p)
    {
        if (seen[p])
            continue;
        std::vector<uint32_t> area{uint32_t(p)};
        seen[p] = 1;
        for (size_t i = 0; i < area.size(); ++i)
        {
            const size_t q = area[i];
            const int x = int(q % size_t(w)), y = int(q / size_t(w));
            const auto visit = [&](size_t r)
            {
                if (!seen[r] && layer[r] == layer[p])
                    seen[r] = 1, area.push_back(uint32_t(r));
            };
            if (x > 0)
                visit(q - 1);
            if (x + 1 < w)
                visit(q + 1);
            if (y > 0)
                visit(q - size_t(w));
            if (y + 1 < h)
                visit(q + size_t(w));
        }
        if (area.size() < size_t(finest) * finest * 3)
            for (const auto q : area)
                kept[q] = 0;
    }
    for (size_t p = 0; p < n; ++p)
        if (kept[p])
            queue.push_back(uint32_t(p));
    if (queue.empty())
        return;
    for (size_t i = 0; i < queue.size(); ++i)
    {
        const size_t q = queue[i];
        const int x = int(q % size_t(w)), y = int(q / size_t(w));
        const auto give = [&](size_t r)
        {
            if (!kept[r])
                kept[r] = 1, layer[r] = layer[q], queue.push_back(uint32_t(r));
        };
        if (x > 0)
            give(q - 1);
        if (x + 1 < w)
            give(q + 1);
        if (y > 0)
            give(q - size_t(w));
        if (y + 1 < h)
            give(q + size_t(w));
    }
}
double apart(const rgb& a, const rgb& b)
{
    return std::sqrt(double((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])));
}
size_t nearest_card(const std::vector<rgb>& cards, const rgb& c)
{
    return size_t(std::ranges::min_element(cards, {}, [&](const rgb& k) { return apart(k, c); }) - cards.begin());
}
}  // namespace
int hold_to_plan(raster& redraw, const raster& planned, const std::vector<rgb>& cards, std::vector<std::string>& strays, int finest)
{
    if (!redraw.valid() || !planned.valid() || cards.empty())
        return 0;
    const auto found = drawing_colours(redraw);
    std::vector<rgb> colours;
    std::vector<uint8_t> foreign, to;
    for (const auto& c : found)
    {
        colours.push_back(c.colour);
        to.push_back(uint8_t(nearest_card(cards, c.colour)));
        foreign.push_back(apart(cards[nearest_card(cards, c.colour)], c.colour) > 58);  // shading, or a shade between two cards, is nearer
    }
    if (colours.empty())
        return 0;
    const int w = redraw.width, h = redraw.height;
    const auto label = labelled(redraw, colours);
    std::vector<uint8_t> seen(label.size()), card(label.size());
    for (size_t p = 0; p < label.size(); ++p)
        card[p] = to[label[p]];
    int put_back = 0;
    for (size_t p = 0; p < label.size(); ++p)
    {
        if (seen[p] || !foreign[label[p]])
            continue;
        const auto area = area_at(label, w, h, p, seen);
        if (area.size() * 500 < label.size())
            continue;
        std::vector<size_t> votes(cards.size());
        for (const auto q : area)
        {
            const size_t i = (size_t(q / size_t(w)) * planned.height / h * planned.width + size_t(q % size_t(w)) * planned.width / w) * 4;
            ++votes[nearest_card(cards, {planned.rgba[i], planned.rgba[i + 1], planned.rgba[i + 2]})];
        }
        const auto best = size_t(std::ranges::max_element(votes) - votes.begin());
        const auto& c = colours[label[p]];
        if (votes[best] * 10 < area.size() * 6)
        {
            auto name = std::format("#{:02x}{:02x}{:02x}", c[0], c[1], c[2]);
            if (std::ranges::find(strays, name) == strays.end())
                strays.push_back(std::move(name));
            continue;
        }
        if (best == to[label[p]])
            continue;  // the right card, only shaded
        // With the blended edge around it, which would snap to a third card.
        for (const auto q : area)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if (const int x = int(q % size_t(w)) + dx, y = int(q / size_t(w)) + dy; x >= 0 && y >= 0 && x < w && y < h)
                        card[size_t(y) * w + x] = uint8_t(best);
        ++put_back;
    }
    if (finest > 1)
        thicken_details(card, w, h, cuttable(finest, w, h), finest);
    drop_slivers(card, w, h, finest);
    redraw = painted(redraw, card, cards);
    return put_back;
}
// Close shades that touch are one thing with a little shading: a small patch
// on another layer than what it's on (a captain's coat a shade off the ship's)
// goes with it, unless the plan placed it. A line (`thick` or narrower) does so
// from further off than a patch, which may be a part meant to be seen: a
// robot's ear in its darker purple.
static void keep_shades_together(std::vector<uint8_t>& layer, const std::vector<uint8_t>& label, const std::vector<uint8_t>& decided,
                                 const std::vector<rgb>& colours, int w, int h, int thick)
{
    const size_t n = layer.size(), k = colours.size();
    std::vector<uint8_t> seen(n);
    // Patches: everything joined through all but equal shades is one thing,
    // and its small patches go to the layer most of it is on. Judged whole: a
    // sail touches its ship only at the mast.
    const auto spread = [&](size_t from, std::vector<uint8_t>& done, const auto& joins)
    {
        std::vector<uint32_t> out{uint32_t(from)};
        done[from] = 1;
        for (size_t i = 0; i < out.size(); ++i)
        {
            const size_t p = out[i];
            const int x = int(p % size_t(w)), y = int(p / size_t(w));
            for (const auto [there, q] : {std::pair{x > 0, p - 1}, {x + 1 < w, p + 1}, {y > 0, p - size_t(w)}, {y + 1 < h, p + size_t(w)}})
                if (there && !done[q] && joins(p, q))
                    done[q] = 1, out.push_back(uint32_t(q));
        }
        return out;
    };
    std::vector<uint8_t> equal(k * k), grouped(n);
    for (size_t a = 0; a < k; ++a)
        for (size_t b = 0; b < k; ++b)
            equal[a * k + b] = apart(colours[a], colours[b]) <= close_shades * .75;
    for (size_t start = 0; start < n; ++start)
    {
        if (grouped[start])
            continue;
        const auto thing = spread(start, grouped, [&](size_t p, size_t q) { return equal[label[p] * k + label[q]] != 0; });
        std::vector<size_t> votes(256);
        for (const auto p : thing)
            ++votes[layer[p]];
        const auto most = size_t(std::ranges::max_element(votes) - votes.begin());
        if (votes[most] == thing.size())
            continue;
        for (const auto first : thing)
        {
            if (seen[first] || decided[first] || layer[first] == most)
                continue;
            const auto on = layer[first];
            const auto patch = spread(first, seen, [&](size_t p, size_t q) { return !decided[q] && layer[q] == on && equal[label[p] * k + label[q]]; });
            if (patch.size() * 4 < thing.size())
                for (const auto p : patch)
                    layer[p] = uint8_t(most);
        }
    }
    std::ranges::fill(seen, uint8_t(0));
    const auto was = layer;
    for (size_t start = 0; start < n; ++start)
    {
        if (seen[start] || decided[start])
            continue;
        std::vector<uint32_t> patch{uint32_t(start)};
        seen[start] = 1;
        std::vector<size_t> beside(k * 256);  // what it touches: colour and layer
        size_t edge = 0;
        int x0 = w, y0 = h, x1 = 0, y1 = 0;
        for (size_t i = 0; i < patch.size(); ++i)
        {
            const size_t p = patch[i];
            const int x = int(p % size_t(w)), y = int(p / size_t(w));
            x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
            const auto visit = [&](size_t q)
            {
                if (label[q] != label[p] || was[q] != was[p])
                    ++beside[size_t(label[q]) * 256 + was[q]], ++edge;
                else if (!seen[q] && !decided[q])
                    seen[q] = 1, patch.push_back(uint32_t(q));
            };
            if (x > 0)
                visit(p - 1);
            if (x + 1 < w)
                visit(p + 1);
            if (y > 0)
                visit(p - size_t(w));
            if (y + 1 < h)
                visit(p + size_t(w));
        }
        if (patch.size() * 100 > n)
            continue;
        if (double(patch.size()) >= std::hypot(x1 - x0 + 1, y1 - y0 + 1) * thick)
            continue;  // not a line
        std::vector<size_t> votes(256);
        for (size_t c = 0; c < k; ++c)
            if (apart(colours[c], colours[label[start]]) <= close_shades)
                for (size_t l = 0; l < 256; ++l)
                    votes[l] += beside[c * 256 + l];
        const auto most = size_t(std::ranges::max_element(votes) - votes.begin());
        if (votes[most] * 2 > edge && most != was[start])
            for (const auto p : patch)
                layer[p] = uint8_t(most);
    }
}
raster apply_approach(const raster& drawing, const composition_plan& plan, const composition_approach& a, int finest)
{
    if (a.layer_of.size() != plan.colours.size())
        throw std::runtime_error("The approach doesn't map the drawing's colours.");
    // Pixels as layers: each colour's, then the areas placed apart.
    const auto label = labelled(drawing, plan.colours);
    std::vector<uint8_t> layer(label.size());
    for (size_t p = 0; p < label.size(); ++p)
        layer[p] = uint8_t(a.layer_of[label[p]]);
    std::vector<uint8_t> seen(label.size()), decided(label.size());
    for (size_t p = 0; p < label.size(); ++p)
        decided[p] = label[p] < a.hole.size() && a.hole[label[p]];
    for (size_t i = 0; i < a.area_layer.size() && i < plan.areas.size(); ++i)
        if (const auto& area = plan.areas[i]; a.area_layer[i] >= 0 && area.seed < label.size() && label[area.seed] == area.colour && !seen[area.seed])
            for (const size_t p : area_at(label, drawing.width, drawing.height, area.seed, seen))
                layer[p] = uint8_t(a.area_layer[i]), decided[p] = 1;
    keep_shades_together(layer, label, decided, plan.colours, drawing.width, drawing.height, std::max(1, cuttable(finest, drawing.width, drawing.height)));
    for (const auto& piece : a.placed)
        for (const auto p : piece.pixels)
            if (p < layer.size() && piece.layer < int(a.cards.size()))
                layer[p] = uint8_t(piece.layer);
    if (finest > 1)
        thicken_details(layer, drawing.width, drawing.height, cuttable(finest, drawing.width, drawing.height), finest);
    drop_slivers(layer, drawing.width, drawing.height, finest);
    return painted(drawing, layer, a.cards);
}
namespace
{
std::string json_text(const std::string& s)
{
    std::string out = "\"";
    for (const char c : s)
        if (c == '"' || c == '\\')
            (out += '\\') += c;
        else
            out += uint8_t(c) < 32 ? ' ' : c;
    return out + '"';
}
std::string layer_list(const std::vector<int>& layers)
{
    std::string out = "[";
    for (const int l : layers)
        out += (out.size() > 1 ? "," : "") + std::to_string(l + 1);
    return out + "]";
}
std::string text_list(const std::vector<std::string>& list)
{
    std::string out = "[";
    for (const auto& s : list)
        out += (out.size() > 1 ? "," : "") + json_text(s);
    return out + "]";
}
}  // namespace
std::string approach_json(const composition_plan& plan, const composition_approach& a)
{
    std::string out = std::format("{{\"title\":{},\"idea\":{},\"layers\":[", json_text(a.title), json_text(a.idea));
    for (size_t i = 0; i < a.layers.size(); ++i)
        out += std::format("{}{{\"what\":{},\"card\":\"#{:02x}{:02x}{:02x}\"}}", i ? "," : "", json_text(a.layers[i]), a.cards[i][0], a.cards[i][1],
                           a.cards[i][2]);
    out += "],\"colours\":[";
    for (size_t c = 0; c < a.layer_of.size(); ++c)
        out += std::format("{}{{\"id\":\"c{}\",\"layer\":{},\"as\":\"{}\"}}", c ? "," : "", c + 1, a.layer_of[c] + 1, a.hole[c] ? "hole" : "card");
    for (size_t i = 0; i < plan.areas.size() && i < a.area_layer.size(); ++i)
    {
        size_t nth = 0;  // its letter: areas are listed colour by colour
        while (nth < i && plan.areas[i - nth - 1].colour == plan.areas[i].colour)
            ++nth;
        if (a.area_layer[i] >= 0)
            out += std::format(",{{\"id\":\"c{}{}\",\"layer\":{},\"as\":\"card\"}}", plan.areas[i].colour + 1, char('a' + nth), a.area_layer[i] + 1);
    }
    return out + "],\"holes\":" + text_list(a.holes) + ",\"supports\":" + text_list(a.supports) + ",\"changes\":" + json_text(a.changes) + "}";
}
static std::string strands_list(const std::vector<loose_piece::strands>& all)
{
    std::string out = "[";
    for (const auto& s : all)
        out += std::format("{}{{\"if_on\":{},\"layer\":{},\"share_percent\":{:.1f}}}", out.size() > 1 ? "," : "", s.on + 1, s.layer + 1, s.share * 100);
    return out + "]";
}
std::string loose_json(const std::vector<planned_piece>& pieces)
{
    std::string out = "[";
    for (const auto& p : pieces)
    {
        const auto& l = p.piece;
        out += std::format("{}{{\"id\":\"{}\",\"layer\":{},\"share_percent\":{:.1f},\"extent\":[{:.2f},{:.2f},{:.2f},{:.2f}],\"seen_against\":{},"
                           "\"held_on\":{},\"cuts_loose\":{},\"tab\":{},\"now\":\"{}\"}}",
                           out.size() > 1 ? "," : "", p.id, l.layer + 1, l.share * 100, l.left, l.top, l.right, l.bottom, layer_list(l.around),
                           layer_list(l.held_on), strands_list(l.cuts_loose),
                           p.tab_mm < 0 ? std::string("null") : std::format("{{\"mm\":{:.1f},\"covers\":{},\"cuts_in_two\":{}}}", p.tab_mm, layer_list(l.covers), layer_list(l.cuts_through)),
                           p.still_loose ? "loose" : "solved by your last revision; decide it again with this one");
    }
    return out + "]";
}
std::vector<uint32_t> pixels_of_piece(const raster& applied, const rgb& card, const loose_piece& piece, int grid_w, int grid_h)
{
    // Its place on the grid and a little round it: the sheets' outlines are
    // smoothed, so the drawing's edge may lie just outside.
    std::vector<uint8_t> close(size_t(grid_w) * grid_h);
    for (const auto p : piece.pixels)
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx)
                if (const int x = int(p) % grid_w + dx, y = int(p) / grid_w + dy; x >= 0 && y >= 0 && x < grid_w && y < grid_h)
                    close[size_t(y) * grid_w + x] = 1;
    std::vector<uint32_t> out;
    for (int y = 0; y < applied.height; ++y)
        for (int x = 0; x < applied.width; ++x)
        {
            const size_t p = size_t(y) * applied.width + x;
            const size_t cell = (size_t(y) * 2 + 1) * grid_h / (size_t(applied.height) * 2) * grid_w + (size_t(x) * 2 + 1) * grid_w / (size_t(applied.width) * 2);
            if (close[cell] && applied.rgba[p * 4] == card[0] && applied.rgba[p * 4 + 1] == card[1] && applied.rgba[p * 4 + 2] == card[2])
                out.push_back(uint32_t(p));
        }
    return out;
}
std::string approach_instructions(const composition_plan& plan, const composition_approach& a)
{
    const auto hex = [](const rgb& c) { return std::format("#{:02x}{:02x}{:02x}", c[0], c[1], c[2]); };
    std::string out = std::format("Redraw this picture as a layered paper shadowbox, following this approach: {}. {}\n", a.title, a.idea);
    out += std::format("It is already coloured by layer. Layers, near to far, each one flat card colour and nothing else:\n");
    for (size_t i = 0; i < a.layers.size(); ++i)
        out += std::format("{}. {} ({}){}\n", i + 1, a.layers[i], hex(a.cards[i]), i == 0 ? ", with the frame border" : i + 1 == a.layers.size() ? ", the uncut backing" : "");
    if (!a.holes.empty())
    {
        out += "Holes, cut through the nearer layers so the deeper layer's colour shows through:\n";
        for (const auto& h : a.holes)
            out += "- " + h + "\n";
    }
    if (!a.supports.empty())
    {
        out += "What holds each piece:\n";
        for (const auto& s : a.supports)
            out += "- " + s + "\n";
    }
    if (!a.joined.empty())
        out += "Short tabs of their own card already join the pieces that would be loose: keep every one of those joints, drawn as a natural part of the shape.\n";
    if (a.changes.find_first_not_of(" \t\r\n") != std::string::npos)
        out += "Changes to make: " + a.changes + "\n";
    out += "Keep the scene: " + plan.scene + " " + plan.composition + "\nThese must stay recognisable:\n";
    for (const auto& i : plan.items)
        out += std::format("- {} ({}): {}\n", i.item, i.where, i.reads_as);
    out += "Clean, smooth, deliberate edges: no ragged edges, specks, pinholes or broken outlines.";
    return out;
}
}  // namespace offcut
