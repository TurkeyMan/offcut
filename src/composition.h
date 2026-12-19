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
#include "loose.h"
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
// How far apart (in RGB) two shades can be and be one thing shaded.
constexpr double close_shades = 14;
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
    // Loose pieces decided one by one: the drawing's own pixels that show
    // another layer whatever their colour, and the pieces (on the sheets'
    // grid) Offcut may join with a tab.
    struct placed_piece
    {
        int layer = 0;
        std::vector<uint32_t> pixels;
    };
    std::vector<placed_piece> placed;
    std::vector<std::vector<uint32_t>> joined;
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
// A loose piece of an approach, as the planner is told of it.
struct planned_piece
{
    std::string id;  // "p1"
    loose_piece piece;
    std::vector<uint32_t> drawn;  // its pixels in the drawing
    bool still_loose = true;      // false: the last revision solved it, and the next must decide it again
    double tab_mm = -1;           // the join's length, when it's short enough to offer
};
struct piece_choice
{
    std::string id, as;  // "hole", "move" or "join"
    int layer = 0;       // 0 the front
};
struct approach_revision
{
    int approach = 0;  // its place in the plan, 0 the first
    composition_approach revised;
    std::vector<piece_choice> pieces;
};
// The likeness check of one result.
struct likeness_verdict
{
    bool same_scene = false, pass = false;
    int missing = 0;                // how much: 2 for an item not identifiable, 1 for one only cut off
    std::vector<std::string> lost;  // key items not identifiable, with why
    std::string fix;                // for the illustrator, when it fails
    std::string json;
};
// The approach's colour map applied to the drawing: each colour in its
// layer's card colour, at the drawing's resolution. Two close shades put on
// different layers leave specks and hairlines where the drawing mixed them:
// what is narrower than `finest` pixels goes to its neighbours.
raster apply_approach(const raster& drawing, const composition_plan&, const composition_approach&, int finest = 0);
// A redraw in the cards' colours, held to the plan. Each flat colour it uses
// goes to its nearest card as a whole: pixel by pixel, a shade halfway between
// two cards breaks into specks of both. An area in a colour that is none of the
// `cards` (a hill drawn in the original's light green) is put back to the card
// the plan has there, not snapped to whichever card is nearest. Where the plan
// has no one answer the area is left, and its colour listed in `strays`.
// `planned` is the approach's picture, in the cards. Returns the areas put back.
int hold_to_plan(raster& redraw, const raster& planned, const std::vector<rgb>& cards, std::vector<std::string>& strays, int finest = 0);
// The illustrator's instructions for an approach: its layers, holes,
// supports and changes, and what must survive.
std::string approach_instructions(const composition_plan&, const composition_approach&);
// An approach as the planner writes it (JSON), and its loose pieces for it.
std::string approach_json(const composition_plan&, const composition_approach&);
std::string loose_json(const std::vector<planned_piece>&);
// The drawing's pixels that show a loose piece: `applied` is the approach's
// picture (apply_approach) and `card` the piece's colour in it.
std::vector<uint32_t> pixels_of_piece(const raster& applied, const rgb& card, const loose_piece&, int grid_w, int grid_h);
// For the planner: [{"id":"c1","colour":"#785478","share_percent":11.6,...}].
std::string drawing_colours_json(const std::vector<drawing_colour>&);
// Each pixel given the `to` colour of its nearest `from` colour, at the
// drawing's own resolution: a plan's colour map applied directly.
raster recolour(const raster& drawing, const std::vector<rgb>& from, const std::vector<rgb>& to);
}  // namespace offcut
