#pragma once
#include <filesystem>
#include "ai_client.h"
#include "ai_provider.h"
#include "versions.h"
#include "project.h"
#include "prompts.h"
#include "transform.h"
// The AI loop's requests (docs/ux-design.md section 8): what is uploaded,
// the prompt assembled for it, the request itself, and the result as a new
// version of an item. The stateless fallback thread: each refinement attaches
// the version it refines and the original, and summarises earlier rounds.
// (The Responses API thread and Mark come later; see `thread` below.)
namespace offcut
{
struct prepared_ai_upload
{
    ai_task task = ai_task::reimagine;
    transform_options options;
    prompt_words words;          // what the prompt is assembled from; the Send dialog edits words.instructions
    std::string prompt;          // exactly what is sent
    std::string prompt_files;    // the prompt files' versions, for the version record
    std::string palette;         // the colours the prompt gave the layers (palette_text)
    std::string resend;          // Try again: the version's own prompt, sent as it was
    uint32_t item = 0;           // the item (layer id) a refinement adds to; 0: Reimagine makes an AI illustration
    uint32_t parent = 0;         // the version refined
    std::vector<ai_image> images;  // what is uploaded: the input first (with bands, when request_bands says)
    raster composition;          // Reimagine: version 0 of the new item
    int width = 0, height = 0;   // the input image's size
    double frame_width_mm = 0, frame_height_mm = 0;
    // Set once a provider is chosen (choose_ai_account).
    ai_endpoint endpoint;
    std::string account_id, account_name;
    // The run (one consent) and this request's round in it.
    std::string run;
    uint32_t round = 1;
    // Seams for phase 2: the director's plan (JSON; assembly then compiles
    // from it), and the preferred thread (Responses API,
    // previous_response_id, markup). Unused by the stateless template route.
    std::string plan;
    std::string thread;
    // Auto's refinement: the verdict's marks, in words, added to its instruction.
    std::string refine_marks;
};
// Reimagine as shadowbox: the composition and the visible items' pictures,
// with the project's Style, the items' Notes and its last instructions.
prepared_ai_upload prepare_ai_upload(const project&);
// A follow-up on version `version` of the item `item` (a layer id): Refine and
// Fix with AI send that version with the original as a second reference and
// earlier rounds summarised, plus the version's validation findings; Try
// again resends the version's own prompt with the images it was made from.
prepared_ai_upload prepare_refinement(const project&, uint32_t item, uint32_t version, ai_task, const std::string& instructions);
// Assembles the prompt again (Your instructions changed, or the provider).
// With a plan, the prompt is compiled from it (its planes, palette,
// directions and avoid); a refinement's instruction comes first.
void assemble(prepared_ai_upload&);
void set_ai_instructions(prepared_ai_upload&, const std::string&);
// The provider entry: endpoint, output size and, for refinements where the
// model takes it, input_fidelity high.
void choose_ai_account(prepared_ai_upload&, const ai_account&);
// The bands a request's picture needs to fit the shape the model draws in;
// none for a fresh drawing. assemble tells the model about them, and
// request_ai_image adds them and takes them off the reply.
banding request_bands(const prepared_ai_upload&);
struct ai_result
{
    raster image;
    double seconds = 0;
    std::string usage = "null";
    std::filesystem::path folder;  // the request and response
};
// Called only after UI consent (or the explicitly loopback-only smoke test).
// Writes the request (prompt and images as uploaded) to a new folder under
// `parent`, sends it, and saves and decodes the reply. No key is written.
ai_result request_ai_image(const prepared_ai_upload&, const std::string& key, const std::filesystem::path& parent, const std::atomic_bool* cancel = nullptr);
// Adds the result as the next version of its item (Reimagine: a new "AI
// illustration" item over the hidden sources), makes it current, pending
// review, rebuilds the sheets and records the validation findings on it.
// Returns the item's index.
int apply_ai_result(project&, const prepared_ai_upload&, const ai_result&);
// Describe: `count` drawings from the prompt alone, each saved beside the
// request (ai_request.cpp).
std::vector<ai_result> request_ai_options(const prepared_ai_upload&, int count, const std::string& key, const std::filesystem::path& parent,
                                          const std::atomic_bool* cancel = nullptr);
// Describe a scene: a new picture from words alone, drawn straight as the
// layered draft (describe-scene.txt). choose_ai_account then sets the
// provider and assembles the prompt.
// Four takes on a description, each its own look: mood, colours (its own
// palette, front to back) and composition, so the options really differ.
// With `takes` (from a planning model, director_takes), one upload each, its
// layers and colours as given; without, four built-in looks.
// `set` picks which four built-in looks (Try again shows the next).
std::vector<prepared_ai_upload> prepare_describe_options(const project&, const std::string& description, const std::vector<scene_take>& takes = {},
                                                         int set = 0);
// Try again: the four drawings the user just saw go along after the
// upload's own images, as option-1.png to option-4.png, so their words can
// point at them ("2, with the sky of 4").
void attach_options(prepared_ai_upload&, const std::vector<raster>& shown);
// Refinements: the drawing with its problems circled (mark_problems), as
// problems.png after the upload's own images.
void attach_problems(prepared_ai_upload&, const raster& marked);
// A picture as it goes over the wire (at most 1024 px on the long side).
ai_image upload_image(std::string name, const raster&);
prepared_ai_upload prepare_describe(const project&, const std::string& description);
// The layers a described scene is asked for, near to far.
std::vector<std::string> describe_planes(int sheets);
// Both, as one job (the --ai-live run and the mock smoke test).
std::filesystem::path run_ai_roundtrip(project&, const prepared_ai_upload&, const std::string& key, const std::filesystem::path& parent,
                                       const std::atomic_bool* cancel = nullptr);
// Rebuilds the sheets for the items' current versions and returns the
// findings (the pipeline following a version change).
validation rebuild_sheets(project&);
// Takes the original picture out of a refinement. A composition plan has
// changed the drawing's colours and layers on purpose, and an illustrator
// shown the original puts them back.
void leave_out_original(prepared_ai_upload&);
}  // namespace offcut
