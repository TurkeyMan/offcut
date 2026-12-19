#pragma once
// Loose pieces: card on a sheet that nothing holds. A hole isn't one: where a
// deeper sheet shows through, that sheet carries on behind. Here each is
// measured, with what could be done about it, so the composition planner can
// choose (docs/ux-design.md, "Composition plan"): show a deeper sheet there
// instead, put it on a sheet that holds it, or join it.
#include <cstdint>
#include <vector>
#include "project.h"
namespace offcut
{
struct loose_piece
{
    // What it would cut loose if it went on another layer: card of `layer`
    // that runs hidden behind it to what holds it. Spray over a whale's back,
    // in front of the ship behind: on the waves' sheet the spray is loose, on
    // one behind the whale the ship is.
    struct strands
    {
        int on = 0, layer = 0;
        double share = 0;  // of the picture
    };
    int layer = 0;                                    // whose card it is, 0 the front
    double share = 0;                                 // of the picture, what shows of it
    double left = 0, top = 0, right = 1, bottom = 1;  // its extent, 0..1
    std::vector<uint32_t> pixels;                     // what shows of it, on the sheets' grid
    std::vector<int> around;                          // the deeper layers it's seen against, most first
    std::vector<int> held_on;                         // the other layers on which it would be held
    std::vector<strands> cuts_loose;                  // of those, the ones where something else would come loose
    // The shortest way to held card of its own layer, as a straight tab from
    // (x0, y0) to (x1, y1): its length in pixels (-1: none), and the layers
    // it would cover.
    double gap = -1;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::vector<int> covers;
    std::vector<int> cuts_through;  // of those, the ones with a shape it would cut in two (an antenna's stem)
};
// The smallest piece that's a shape and not a crumb, as a share of the picture:
// a square twice the Min. width. By size, not share: a cannonball is small in a
// large picture and still meant.
double smallest_shape(const transform_options&);
// The loose pieces of sheets stacked front to back, at least `smallest` of
// the picture, largest first.
std::vector<loose_piece> loose_pieces(const std::vector<cut_layer>&, double smallest = .001);
// The front sheet with card at each pixel.
std::vector<uint8_t> front_layers(const std::vector<cut_layer>&);
// Where a layer's card is held, or runs hidden behind nearer card to what holds
// it, with `front` the front sheet at each pixel.
std::vector<uint8_t> held_card(const std::vector<uint8_t>& front, int w, int h, int layer);
// The pixels of the piece's tab, `width` across: only where a deeper layer
// shows, so nothing nearer is covered.
std::vector<uint32_t> tab_pixels(const loose_piece&, const std::vector<uint8_t>& front, int w, int h, double width);
}  // namespace offcut
