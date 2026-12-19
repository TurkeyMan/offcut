#include "loose.h"
#include <algorithm>
#include <cmath>
#include <numeric>
namespace offcut
{
namespace
{
// Pixels joined edge to edge to `from` through `open`.
template <class Open>
std::vector<uint8_t> reached(std::vector<uint32_t> from, int w, int h, Open open)
{
    std::vector<uint8_t> seen(size_t(w) * h);
    for (const auto p : from)
        seen[p] = 1;
    while (!from.empty())
    {
        const uint32_t p = from.back();
        from.pop_back();
        const int x = int(p % uint32_t(w)), y = int(p / uint32_t(w));
        const auto visit = [&](uint32_t q)
        {
            if (!seen[q] && open(q))
                seen[q] = 1, from.push_back(q);
        };
        if (x > 0)
            visit(p - 1);
        if (x + 1 < w)
            visit(p + 1);
        if (y > 0)
            visit(p - uint32_t(w));
        if (y + 1 < h)
            visit(p + uint32_t(w));
    }
    return seen;
}
std::vector<uint32_t> edge_pixels(int w, int h)
{
    std::vector<uint32_t> out;
    for (int x = 0; x < w; ++x)
        out.push_back(uint32_t(x)), out.push_back(uint32_t((h - 1) * w + x));
    for (int y = 1; y + 1 < h; ++y)
        out.push_back(uint32_t(y * w)), out.push_back(uint32_t(y * w + w - 1));
    return out;
}
// Where a layer's card is held, from the edges inwards, hidden card included.
std::vector<uint8_t> reached_from_edges(const std::vector<uint32_t>& edges, const std::vector<uint8_t>& front, int w, int h, int layer)
{
    std::vector<uint32_t> start;
    for (const auto p : edges)
        if (front[p] <= layer)
            start.push_back(p);
    return reached(start, w, h, [&](uint32_t q) { return front[q] <= layer; });
}
std::vector<int> ranked(const std::vector<size_t>& counts)
{
    std::vector<int> out(counts.size());
    std::iota(out.begin(), out.end(), 0);
    std::erase_if(out, [&](int i) { return !counts[size_t(i)]; });
    std::ranges::stable_sort(out, [&](int a, int b) { return counts[size_t(a)] > counts[size_t(b)]; });
    return out;
}
}  // namespace
std::vector<uint8_t> front_layers(const std::vector<cut_layer>& cuts)
{
    if (cuts.empty())
        return {};
    std::vector<uint8_t> front(cuts.front().solid.size(), uint8_t(cuts.size() - 1));
    for (size_t p = 0; p < front.size(); ++p)
        for (size_t d = 0; d < cuts.size(); ++d)
            if (cuts[d].solid[p])
            {
                front[p] = uint8_t(d);
                break;
            }
    return front;
}
std::vector<uint8_t> held_card(const std::vector<uint8_t>& front, int w, int h, int layer)
{
    return reached_from_edges(edge_pixels(w, h), front, w, h, layer);
}
std::vector<uint32_t> tab_pixels(const loose_piece& piece, const std::vector<uint8_t>& front, int w, int h, double width)
{
    std::vector<uint32_t> out;
    if (piece.gap < 0)
        return out;
    // A little into the card at both ends.
    const double dx = piece.x1 - piece.x0, dy = piece.y1 - piece.y0, length = std::max(1., std::hypot(dx, dy));
    const double ux = dx / length, uy = dy / length, r = width / 2;
    const double ax = piece.x0 - ux * 2, ay = piece.y0 - uy * 2, run = length + 4;
    const int left = std::max(0, int(std::min(ax, ax + ux * run) - r)), right = std::min(w - 1, int(std::max(ax, ax + ux * run) + r + 1));
    const int top = std::max(0, int(std::min(ay, ay + uy * run) - r)), bottom = std::min(h - 1, int(std::max(ay, ay + uy * run) + r + 1));
    for (int y = top; y <= bottom; ++y)
        for (int x = left; x <= right; ++x)
        {
            const double t = (x - ax) * ux + (y - ay) * uy, off = std::abs((x - ax) * uy - (y - ay) * ux);
            const uint32_t p = uint32_t(y * w + x);
            if (t >= 0 && t <= run && off <= r && front[p] > piece.layer)
                out.push_back(p);
        }
    return out;
}
double smallest_shape(const transform_options& o)
{
    const double side = 2 * o.bridge_mm;
    return side * side / (o.width_mm * o.height_mm);
}
std::vector<loose_piece> loose_pieces(const std::vector<cut_layer>& cuts, double smallest)
{
    std::vector<loose_piece> out;
    if (cuts.size() < 2)
        return out;
    const int w = cuts.front().width, h = cuts.front().height;
    const size_t n = size_t(w) * h;
    const auto front = front_layers(cuts);
    const auto edges = edge_pixels(w, h);
    for (int d = 0; d + 1 < int(cuts.size()); ++d)
    {
        const auto& solid = cuts[size_t(d)].solid;
        const auto card = [&](uint32_t q) { return solid[q] != 0; };
        std::vector<uint32_t> start;
        for (const auto p : edges)
            if (solid[p])
                start.push_back(p);
        auto done = reached(start, w, h, card);  // the held card, then each piece seen
        // Where this layer's card is held, or could run hidden to what holds it.
        const auto support = reached(edges, w, h, [&](uint32_t q) { return front[q] <= d; });
        for (uint32_t s = 0; s < n; ++s)
        {
            if (!solid[s] || done[s])
                continue;
            const auto all = reached({s}, w, h, card);
            loose_piece piece;
            piece.layer = d;
            int left = w, top = h, right = 0, bottom = 0;
            for (uint32_t p = 0; p < n; ++p)
                if (all[p])
                {
                    done[p] = 1;
                    if (front[p] != d)
                        continue;
                    piece.pixels.push_back(p);
                    const int x = int(p % uint32_t(w)), y = int(p / uint32_t(w));
                    left = std::min(left, x), right = std::max(right, x + 1), top = std::min(top, y), bottom = std::max(bottom, y + 1);
                }
            piece.share = double(piece.pixels.size()) / double(n);
            if (piece.pixels.empty() || piece.share < smallest)
                continue;
            piece.left = double(left) / w, piece.right = double(right) / w, piece.top = double(top) / h, piece.bottom = double(bottom) / h;
            std::vector<uint8_t> own(n);
            for (const auto p : piece.pixels)
                own[p] = 1;
            // What it's seen against, and the nearest held card: a search
            // outwards over the deeper layers, remembering where it began.
            std::vector<size_t> around(cuts.size()), covers(cuts.size());
            std::vector<int> origin(n, -1);
            std::vector<uint32_t> queue;
            for (const auto p : piece.pixels)
                origin[p] = int(p), queue.push_back(p);
            double best = -1;
            for (size_t i = 0; i < queue.size(); ++i)
            {
                const uint32_t p = queue[i];
                const int x = int(p % uint32_t(w)), y = int(p / uint32_t(w)), o = origin[p];
                const auto away = [&](int qx, int qy) { return std::hypot(qx - o % w, qy - o / w); };
                if (best >= 0 && away(x, y) > best * 1.5 + 2)
                    continue;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        const int qx = x + dx, qy = y + dy;
                        if ((!dx && !dy) || qx < 0 || qy < 0 || qx >= w || qy >= h)
                            continue;
                        const uint32_t q = uint32_t(qy * w + qx);
                        if (own[p] && !own[q] && front[q] > d)
                            ++around[front[q]];
                        if (!own[q] && support[q] && front[q] <= d)
                        {
                            if (const double length = away(qx, qy); best < 0 || length < best)
                                best = length, piece.x0 = o % w, piece.y0 = o / w, piece.x1 = qx, piece.y1 = qy;
                        }
                        else if (origin[q] < 0 && front[q] >= d)
                            origin[q] = o, queue.push_back(q);
                    }
            }
            piece.gap = best;
            piece.around = ranked(around);
            for (const auto p : tab_pixels(piece, front, w, h, 1.5))
                ++covers[front[p]];
            piece.covers = ranked(covers);
            // Whether the tab cuts a shape in two: what lay on both sides of
            // it was one area, and isn't without it.
            for (const int c : piece.covers)
            {
                std::vector<uint8_t> tab(n);
                std::vector<uint32_t> beside;
                const auto line = tab_pixels(piece, front, w, h, 3);
                for (const auto p : line)
                    tab[p] = 1;
                for (const auto p : line)
                    if (front[p] == c)
                        for (const int step : {-1, 1, -w, w})
                            if (const int64_t q = int64_t(p) + step; q >= 0 && q < int64_t(n) && !tab[size_t(q)] && front[size_t(q)] == c)
                                beside.push_back(uint32_t(q));
                std::vector<uint8_t> seen(n);
                int parts = 0;
                for (const auto b : beside)
                {
                    if (seen[b])
                        continue;
                    const auto part = reached({b}, w, h, [&](uint32_t q) { return front[q] == c && !tab[q]; });
                    size_t size = 0;
                    for (size_t q = 0; q < n; ++q)
                        if (part[q])
                            seen[q] = 1, ++size;
                    parts += size * 2000 >= n;  // not a sliver
                }
                if (parts > 1)
                    piece.cuts_through.push_back(c);
            }
            for (int k = 0; k < int(cuts.size()); ++k)
            {
                if (k == d)
                    continue;
                const auto joined = reached(piece.pixels, w, h, [&](uint32_t q) { return front[q] <= k; });
                if (std::ranges::any_of(edges, [&](uint32_t p) { return joined[p] != 0; }))
                    piece.held_on.push_back(k);
            }
            // On a deeper layer it no longer hides the card of those between.
            for (const int k : piece.held_on)
                for (int m = d + 1; m < k; ++m)
                {
                    const auto before = reached_from_edges(edges, front, w, h, m);
                    auto moved = front;
                    for (const auto p : piece.pixels)
                        moved[p] = uint8_t(k);
                    const auto after = reached_from_edges(edges, moved, w, h, m);
                    size_t lost = 0;
                    for (size_t p = 0; p < n; ++p)
                        lost += moved[p] == m && before[p] && !after[p];
                    if (const double share = double(lost) / double(n); lost && share >= smallest)
                        piece.cuts_loose.push_back({k, m, share});
                }
            out.push_back(std::move(piece));
        }
    }
    std::ranges::stable_sort(out, [](const loose_piece& a, const loose_piece& b) { return a.share > b.share; });
    return out;
}
}  // namespace offcut
