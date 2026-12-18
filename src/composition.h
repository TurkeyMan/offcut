#pragma once
// The composition plan (docs/ux-design.md, "Composition plan"): after a pick,
// a reasoning model reads the drawing's own colours and decides, for each,
// which layer it is card on, or which deeper layer shows through a hole
// there. Detail is kept as holes, not floating pieces. It offers four
// different approaches, and names the items and composition that must survive
// (the likeness check).
#include <array>
#include <string>
#include <vector>
#include "project.h"
#include "transform.h"
namespace offcut
{
using rgb = std::array<uint8_t, 3>;
// One flat colour the drawing uses, and where.
struct drawing_colour
{
    rgb colour{};
    double share = 0;                                // of the picture, 0..1
    double x = .5, y = .5;                           // its centre, 0..1 across and down
    double left = 0, top = 0, right = 1, bottom = 1;  // its extent, 0..1
    int pieces = 0;                                  // separate areas of it worth a mention
    double nearness = -1;                            // 0 the farthest, 1 the nearest; -1 unknown
    // Its separate areas worth placing on their own, when it has more than
    // one: a garland and an envelope in one yellow can be at different depths.
    struct area
    {
        double share = 0;
        double left = 0, top = 0, right = 1, bottom = 1;
        size_t seed = 0;  // a pixel of it
    };
    std::vector<area> areas;
};
// The drawing's flat colours, largest first: shades within a few steps of each
// other are one colour, antialiased edges belong to their neighbours, and
// colours under 0.1% of the picture are left out. `depth`, when given, says
// how near each is (as a number only).
std::vector<drawing_colour> drawing_colours(const raster& drawing, const depth_field* depth = nullptr, size_t most = 32);
// What must survive every redraw: the likeness check holds results to it.
struct concept_item
{
    std::string item, where, reads_as;
};
// One way to make the picture work as card.
struct composition_approach
{
    std::string title, idea;
    std::vector<std::string> layers;  // what each layer carries, near to far
    std::vector<rgb> cards;           // each layer's card colour
    // Each drawing colour (by its place in the list given to the planner):
    // the layer whose card shows there (0 the front), and whether it is a
    // hole through the nearer layers rather than card shaped on its own.
    std::vector<int> layer_of;
    std::vector<uint8_t> hole;
    // Areas placed apart from their colour (composition_plan::areas), or -1.
    std::vector<int> area_layer;
    std::vector<std::string> holes, supports;  // in words
    std::string changes;                       // for the illustrator
};
struct composition_plan
{
    std::string scene, composition;
    std::vector<concept_item> items;
    std::vector<composition_approach> approaches;  // four
    std::vector<rgb> colours;                      // the drawing's colours the maps are of
    struct area
    {
        int colour = 0;
        size_t seed = 0;  // a pixel of it, in the drawing planned
    };
    std::vector<area> areas;
    std::string json;
};
// The likeness check of one result.
struct likeness_verdict
{
    bool same_scene = false, pass = false;
    std::vector<std::string> lost;  // key items not identifiable, with why
    std::string fix;                // for the illustrator, when it fails
    std::string json;
};
// The approach's colour map applied to the drawing: each colour in its
// layer's card colour, at the drawing's resolution.
raster apply_approach(const raster& drawing, const composition_plan&, const composition_approach&);
// The illustrator's instructions for an approach: its layers, holes,
// supports and changes, and what must survive.
std::string approach_instructions(const composition_plan&, const composition_approach&);
// For the planner: [{"id":"c1","colour":"#785478","share_percent":11.6,...}].
std::string drawing_colours_json(const std::vector<drawing_colour>&);
// Each pixel given the `to` colour of its nearest `from` colour, at the
// drawing's own resolution: a plan's colour map applied directly.
raster recolour(const raster& drawing, const std::vector<rgb>& from, const std::vector<rgb>& to);
}  // namespace offcut
