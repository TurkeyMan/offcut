#pragma once
// The AI director (docs/ux-design.md section 8): a vision chat model that
// plans and critiques, never draws. Interface shared by the mechanical
// implementation (director.cpp) and the UI. Keep these signatures stable.
#include <atomic>
#include <string>
#include <vector>
#include "ai_client.h"
#include "composition.h"
#include "prompts.h"
namespace offcut
{
// Which entry, model and route a director call uses.
struct director_endpoint
{
    std::string provider_id;  // "chatgpt" (Sign in with ChatGPT), "openai", "anthropic", …
    std::string base_url;
    std::string model;       // the entry's reasoning model
    std::string credential;  // the entry's credential target (API key or ChatGPT session)
};
struct director_input
{
    // PNGs, at most 1024 px. Plan: composition, references, marked overlay.
    // Critique: drawing as returned, marked overlay, original/references.
    std::vector<ai_image> images;
    std::string measurements;                // Offcut's measurements JSON (validation)
    std::string findings;                    // the same in words
    std::string style, notes, instructions;  // the user's three levels
    int sheets = 4;
    double frame_width_mm = 0, frame_height_mm = 0, min_width_mm = 0;
    std::string plan;  // critique: the plan the drawing was made from (JSON); plan: empty
    // Appended for source compatibility. Callers with a project pass borders(options).
    frame_borders border_widths_mm{};
    double layer_gap_mm = 5;
};
struct director_reply
{
    std::string json;         // validated against the plan or verdict schema
    std::string explanation;  // one sentence for the review bar
    ai_plan plan;             // plan calls: what compiling the image prompt reads
    double seconds = 0;
    unsigned long long input_tokens = 0, output_tokens = 0;
    std::string request;  // folder holding the request (prompt, images) and reply
};
// Plan: analyse the source and measurements, return the plan (schema in
// docs/ux-design.md, "The plan"). Critique: judge a drawing against its plan
// and the findings, return the verdict (pass | fix_local | refine | replan).
// Both validate the reply locally, allow one repair turn, and throw a
// user-readable error otherwise. Requests and replies are saved under
// `parent` (never tokens or keys).
director_reply director_plan(const director_endpoint&, const director_input&, const std::string& parent, const std::atomic_bool* cancel);
director_reply director_critique(const director_endpoint&, const director_input&, const std::string& parent, const std::atomic_bool* cancel);
// Describe: four radically different takes on the user's words for a box of
// `sheets` layers, each with its own layers and colours. Validated (four
// takes, a layer and a distinct colour per sheet), one repair turn; saved
// under `parent`. `more`: what the user added on Try again.
std::vector<scene_take> director_takes(const director_endpoint&, const std::string& description, int sheets, double width_mm, double height_mm,
                                       double min_width_mm, const std::string& more, const std::string& shown, const std::string& parent,
                                       const std::atomic_bool* cancel);
// After a pick: the composition plan for `input.images` (the drawing), its
// colours listed as `colours` (drawing_colours). Validated (four approaches,
// every colour mapped, every layer used, layer colours apart), one repair
// turn; saved under `parent`.
composition_plan director_composition(const director_endpoint&, const director_input&, const std::vector<drawing_colour>& colours,
                                      const std::string& parent, const std::atomic_bool* cancel);
composition_plan validate_composition_plan(std::string_view json, const std::vector<drawing_colour>& colours, int sheets);
// Loose pieces the approaches leave (`loose`, per approach): what each should
// be, and those approaches revised. `input.images`: the drawing, then each
// such approach with them marked.
std::vector<approach_revision> director_loose(const director_endpoint&, const director_input&, const composition_plan&,
                                              const std::vector<drawing_colour>& colours, const std::vector<std::vector<planned_piece>>& loose,
                                              const std::string& parent, const std::atomic_bool* cancel);
std::vector<approach_revision> validate_loose(std::string_view json, const composition_plan&, const std::vector<drawing_colour>& colours,
                                              const std::vector<std::vector<planned_piece>>& loose, int sheets);
// The likeness check: `input.images` are the picked drawing and the built
// result; it passes only when every key item is identifiable and the scene is
// the same.
likeness_verdict director_likeness(const director_endpoint&, const director_input&, const composition_plan&, const composition_approach&,
                                   const std::string& parent, const std::atomic_bool* cancel);
likeness_verdict validate_likeness(std::string_view json);
// Parses and checks a takes reply (exposed for tests).
std::vector<scene_take> validate_director_takes(std::string_view json, int sheets);
}  // namespace offcut
