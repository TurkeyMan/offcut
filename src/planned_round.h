#pragma once
// Describe's refinement round, shared by the window and `offcut --plan-round`:
// each direction worked until clean (and alike), and the composition plan's
// four directions made ready to draw.
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>
#include "ai_provider.h"
#include "ai_workflow.h"
#include "director.h"
namespace offcut
{
// What a round is doing, step by step, written by the worker and read by
// the canvas while it waits: planning, then each drawing with its time.
struct round_log
{
    using clock = std::chrono::steady_clock;
    struct step
    {
        std::string text, note;
        clock::time_point began;
        std::optional<double> took;  // seconds, once finished
        bool failed = false;
    };
    std::mutex m;
    std::vector<step> steps;
    size_t add(std::string text)
    {
        std::lock_guard lock(m);
        steps.push_back({std::move(text), {}, clock::now()});
        return steps.size() - 1;
    }
    void done(size_t i, std::string note = {}, bool failed = false)
    {
        std::lock_guard lock(m);
        auto& s = steps.at(i);
        s.took = std::chrono::duration<double>(clock::now() - s.began).count();
        s.note = std::move(note);
        s.failed = failed;
    }
    void note(size_t i, std::string text)
    {
        std::lock_guard lock(m);
        steps.at(i).note = std::move(text);
    }
    std::vector<step> copy()
    {
        std::lock_guard lock(m);
        return steps;
    }
};
// One refinement direction, worked until clean: the AI refines, Offcut
// tidies and checks, and what's still wrong goes back to the AI the same
// way, with the problems circled; at most `tries` drawings. All on a copy
// of the project, so nothing is built until the user picks.
// Whether a result is still the picture the user picked (the likeness check):
// `unlike` is empty when it is, else what has to change, and `missing` how much
// of it is lost (likeness_verdict).
struct likeness
{
    std::string unlike;
    int missing = 0;
};
using likeness_check = std::function<likeness(const project&)>;
struct refined
{
    ai_result result;  // the finished drawing (tidied), as a version's pixels
    std::shared_ptr<prepared_ai_upload> upload;
    int issues = 0;
    bool alike = true;   // not failed by the likeness check
    bool checked = false;  // the likeness check was made: only results with few flaws are
    std::string unlike;  // when not: what was lost
    int missing = -1;    // how much was lost; -1: not checked
};
// With `base_counts`, the base's current version (a plan applied by Offcut)
// is judged first, and kept as it is if it's clean and alike: nothing drawn.
refined refine_until_clean(const project& base, uint32_t item, std::shared_ptr<prepared_ai_upload> first, const std::string& direction,
                           const ai_account& drawer, const std::string& key, const std::filesystem::path& parent, const std::atomic_bool* cancel,
                           round_log& log, size_t step, const likeness_check& alike = {}, bool base_counts = false, int tries = 3);
// The composition plan for a picked version, and its four approaches made
// ready: each applied to a copy of the project (where its refinement
// starts), its request to the illustrator, and its likeness check.
struct planned_refinements
{
    std::shared_ptr<const composition_plan> plan;
    std::vector<std::shared_ptr<prepared_ai_upload>> uploads;
    std::vector<std::string> ways;
    std::vector<std::shared_ptr<const project>> bases;
    std::vector<likeness_check> checks;
    std::string loose;  // what became of the plan's loose pieces, in words; empty: it had none
};
planned_refinements plan_refinements(const project&, uint32_t item, uint32_t version, const std::string& instructions, const director_endpoint& planner,
                                     const ai_account& drawer, const std::filesystem::path& parent, std::shared_ptr<std::atomic_bool> cancel);
}  // namespace offcut
