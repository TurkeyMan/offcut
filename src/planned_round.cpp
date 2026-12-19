#include "planned_round.h"
#include <algorithm>
#include <climits>
#include <format>
#include <tuple>
#include "auto_loop.h"
#include "transform.h"
#include "versions.h"
namespace offcut
{
namespace
{
constexpr int small_flaws = 2;  // few enough that a result is still worth the likeness check
}
refined refine_until_clean(const project& base, uint32_t item, std::shared_ptr<prepared_ai_upload> first, const std::string& direction,
                           const ai_account& drawer, const std::string& key, const std::filesystem::path& parent, const std::atomic_bool* cancel,
                           round_log& log, size_t step, const likeness_check& alike, bool base_counts, int tries)
{
    project scratch = base;
    // Loose pieces count as problems here, for the illustrator to join or
    // redraw: moved back a layer unseen, a robot's ear took the garland's
    // colour and the drawing still passed as clean.
    scratch.options.connect = false;
    const project* planned = base_counts ? &base : nullptr;
    std::vector<std::string> strays;  // the last redraw's colours outside the plan
    auto u = first;
    refined best;
    best.issues = INT_MAX;
    best.alike = false;
    std::string feedback;  // what the next try is told
    const auto current = [&]() -> const item_version&
    {
        const int index = scratch.find_layer(item);
        const auto* v = index < 0 ? nullptr : find_version(scratch.layers[size_t(index)], scratch.layers[size_t(index)].version);
        if (!v)
            throw std::runtime_error("The item being refined was removed.");
        return *v;
    };
    // Judges the current version; true when it's done (clean and alike).
    const auto judge = [&](const ai_result& r, const std::shared_ptr<prepared_ai_upload>& made_by, const std::string& label)
    {
        const auto& v = current();
        const int issues = std::max(0, v.issues) + int(strays.size());
        std::string unlike;
        bool checked = false;
        // A small flaw is looked at too: the picture whole but for one thin
        // spot is worth more than a clean one that lost its subject.
        if (issues <= small_flaws && alike)
            try
            {
                unlike = alike(scratch);
                checked = true;
            }
            catch (const ai_cancelled&)
            {
                throw;
            }
            catch (const std::exception& e)
            {
                log.note(step, std::string("likeness not checked: ") + e.what());
            }
        const bool is_alike = unlike.empty();
        const auto rank = [](int problems, bool same, bool looked)
        { return std::tuple(problems == 0 && same ? 0 : problems <= small_flaws && same && looked ? 1 : problems == 0 ? 2 : 3, problems, !same); };
        if (rank(issues, is_alike, checked) < rank(best.issues, best.alike, best.checked))
        {
            best.result = r;
            best.result.image = v.image;
            best.upload = made_by;
            best.issues = issues;
            best.alike = is_alike;
            best.checked = checked;
            best.unlike = unlike;
        }
        log.note(step, issues       ? std::format("{}: {} {} left{}", label, issues, issues == 1 ? "problem" : "problems", !checked ? "" : is_alike ? ", alike" : ", and not the picture: " + unlike)
                       : !is_alike ? std::format("{}: clean, but not the picture: {}", label, unlike)
                                   : std::format("{}: clean{}", label, checked ? " and alike" : ""));
        std::string foreign;
        for (const auto& c : strays)
            foreign += (foreign.empty() ? "" : ", ") + c;
        if (!foreign.empty())
            foreign = "Colours used that are none of the layers' (" + foreign + "): draw those areas in the colour of the layer they belong to. ";
        feedback = !v.issues && issues ? foreign
                   : issues    ? foreign + "Problems found (each circled in magenta in problems.png; the circles only point, never draw them): " + v.findings +
                                     " A loose piece that should be an opening is drawn in the colour of the layer behind that shows through it. Any other is "
                                     "joined to the border or to a shape of its own colour, or redrawn so it is held: don't drop it, and don't give it "
                                     "another thing's colour." +
                                     (is_alike ? std::string() : " It also no longer reads as the picture the user picked. " + unlike)
                   : !is_alike ? "It no longer reads as the picture the user picked. " + unlike
                               : "";
        return !issues && is_alike;
    };
    if (base_counts)
    {
        // Offcut's own: nothing was drawn for it.
        auto own = std::make_shared<prepared_ai_upload>(*first);
        own->prompt = "Nothing was drawn: Offcut applied the composition plan's colour map to your pick.";
        if (judge({}, own, "the plan applied as it is"))
            return best;
    }
    for (int t = 0; t < tries; ++t)
    {
        if (cancel && cancel->load())
            throw ai_cancelled();
        auto r = request_ai_image(*u, key, parent, cancel);
        strays = take_redraw(scratch, item, *u, r, planned).strays;
        if (judge(r, u, std::format("try {}", t + 1)) || t + 1 == tries)
            break;
        if (cancel && cancel->load())
            throw ai_cancelled();
        const auto& l = scratch.layers[size_t(scratch.find_layer(item))];
        const auto* v = &current();
        auto next = prepare_refinement(scratch, item, l.version, ai_task::refine, direction + "\n" + feedback);
        if (auto palette = parse_palette(v->palette); !palette.empty())
        {
            next.options.layers = int(palette.size());
            next.words.palette = std::move(palette);
            next.words.planes = first->words.planes;
        }
        if (v->issues > 0)
        {
            const auto g = dimensions(scratch.options);
            attach_problems(next, mark_problems(v->image, validate_sheets(scratch.cuts, scratch.options, {}), g.w, g.h));
        }
        if (planned)
            leave_out_original(next);
        choose_ai_account(next, drawer);
        u = std::make_shared<prepared_ai_upload>(std::move(next));
    }
    // Kept as a refinement of the drawing the user picked.
    auto kept = std::make_shared<prepared_ai_upload>(*best.upload);
    kept->parent = first->parent;
    best.upload = kept;
    return best;
}
planned_refinements plan_refinements(const project& r, uint32_t item, uint32_t version, const std::string& instructions,
                                     const director_endpoint& planner, const ai_account& drawer, const std::filesystem::path& parent,
                                     std::shared_ptr<std::atomic_bool> cancel)
{
    const auto in = composition_input(r, item, version, instructions);
    const auto& picked = *find_version(r.layers[size_t(r.find_layer(item))], version);
    const auto depth = estimate_picture_depth(picked.image);
    const auto colours = drawing_colours(picked.image, depth ? &*depth : nullptr);
    planned_refinements out;
    auto plan = director_composition(planner, in, colours, utf8(parent), cancel.get());
    const auto ask = [&](const composition_plan& now, const std::vector<std::vector<planned_piece>>& loose,
                         const std::vector<std::shared_ptr<const project>>& bases)
    {
        auto li = in;
        li.images.resize(1);
        for (size_t i = 0; i < loose.size(); ++i)
            if (!loose[i].empty())
            {
                validation marks;
                for (const auto& k : loose[i])
                    if (k.still_loose)
                        marks.floating.push_back({k.piece.layer, (k.piece.left + k.piece.right) / 2 * dimensions(r.options).w,
                                                  (k.piece.top + k.piece.bottom) / 2 * dimensions(r.options).h, k.piece.pixels.size()});
                const auto built = built_picture(*bases[i], item);
                li.images.push_back(upload_image(std::format("approach-{}.png", i + 1), mark_problems(built, marks, built.width, built.height)));
            }
        return director_loose(planner, li, now, colours, loose, utf8(parent), cancel.get());
    };
    out.bases = solve_loose(r, item, version, plan, ask, cancel.get(), &out.loose);
    out.plan = std::make_shared<const composition_plan>(std::move(plan));
    for (size_t n = 0; n < out.plan->approaches.size(); ++n)
    {
        const auto& a = out.plan->approaches[n];
        const auto& b = out.bases[n];
        const auto& bl = b->layers[size_t(b->find_layer(item))];
        const auto* bv = find_version(bl, bl.version);
        auto way = approach_instructions(*out.plan, a);
        auto u = prepare_refinement(*b, item, bl.version, ai_task::refine,
                                    way + (bv->issues > 0 ? "\nProblems found (each circled in magenta in problems.png; the circles only point, never draw "
                                                            "them): " + bv->findings
                                                          : std::string()));
        u.options.layers = int(a.cards.size());
        u.words.palette = a.cards;
        u.words.planes = a.layers;  // what each layer carries, in this approach
        leave_out_original(u);
        if (bv->issues > 0)
        {
            const auto g = dimensions(b->options);
            attach_problems(u, mark_problems(bv->image, validate_sheets(b->cuts, b->options, {}), g.w, g.h));
        }
        choose_ai_account(u, drawer);
        out.uploads.push_back(std::make_shared<prepared_ai_upload>(std::move(u)));
        out.ways.push_back(std::move(way));
        out.checks.push_back(
            [planner, in, plan = out.plan, a, item, parent, cancel](const project& s)
            {
                auto li = in;
                li.images = {in.images.front(), upload_image("built.png", built_picture(s, item))};
                const auto verdict = director_likeness(planner, li, *plan, a, utf8(parent), cancel.get());
                if (verdict.pass)
                    return std::string();
                std::string lost;
                for (const auto& x : verdict.lost)
                    lost += (lost.empty() ? "" : "; ") + x;
                return (lost.empty() ? std::string() : "Lost: " + lost + ". ") + verdict.fix;
            });
    }
    return out;
}
}  // namespace offcut
