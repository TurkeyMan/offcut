// The editor's AI loop (docs/ux-design.md section 8): Send to AI (consent),
// the review bar, the Versions strip and the stateless refinements. The
// director (plans and critiques, phase 2) slots in where marked.
#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <format>
#include <fstream>
#include <future>
#include <mutex>
#include <ranges>
#include "ai_json.h"
#include "ai_workflow.h"
#include "auto_loop.h"
#include "director.h"
#include "director_helpers.h"
#include "history.h"
#include "settings.h"
#include "versions.h"
#include "window.h"
namespace offcut
{
namespace L = rap::layout;
using namespace rap;
namespace
{
// Thumbnails fit inside a box: what the Send dialog shows of each upload.
raster contain(const raster& r, int box)
{
    if (!r.valid())
        return {};
    const double scale = std::min(1., double(box) / std::max(r.width, r.height));
    raster out{std::max(1, int(r.width * scale)), std::max(1, int(r.height * scale)), {}};
    out.rgba.resize(size_t(out.width) * out.height * 4);
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x)
        {
            const int sx = std::min(r.width - 1, int(x / scale)), sy = std::min(r.height - 1, int(y / scale));
            std::copy_n(r.rgba.begin() + (size_t(sy) * r.width + sx) * 4, 4, out.rgba.begin() + (size_t(y) * out.width + x) * 4);
        }
    return out;
}
std::string host_of(const std::string& url)
{
    try
    {
        return split_ai_url(url).host;
    }
    catch (const std::exception&)
    {
        return url;
    }
}
rap::extent px(float v)
{
    rap::extent e;
    e.value = v;
    e.unit = decltype(e.unit)::px;
    return e;
}
std::string seconds_text(double s)
{
    return s >= 90 ? std::format("{} min {:02}", int(s) / 60, int(s) % 60) : std::format("{:.0f} s", s);
}
const std::vector<review_chip>& chips()
{
    static const auto list = parse_review_chips(prompts().text("review-chips.txt"));
    return list;
}
}  // namespace

namespace
{
std::string new_auto_id()
{
    static std::atomic_uint serial{0};
    return std::format("auto-{:x}-{}", std::chrono::system_clock::now().time_since_epoch().count() / 10000000, serial++);
}
std::string consent_key(const ai_account& planner, const std::optional<ai_account>& drawer, bool arrange)
{
    return std::format("plans={};draws={};{}", planner.id, drawer ? drawer->id : std::string(), arrange ? "arrange" : "auto");
}
std::string minutes(double s)
{
    return s >= 60 ? std::format("{} min {:02}", int(s) / 60, int(s) % 60) : std::format("{:.0f} s", s);
}
// The run's versions: rounds drawn, and the time and tokens each role took.
struct run_totals
{
    int rounds = 0, versions = 0;
    double seconds = 0;
    uint64_t tokens = 0;
};
run_totals totals(const layer& l, const std::string& run)
{
    run_totals t;
    for (const auto& v : l.versions)
        if (v.run == run)
        {
            ++t.versions;
            t.rounds = std::max(t.rounds, int(v.round));
            t.seconds += v.director.seconds + v.illustrator.seconds;
            t.tokens += v.director.input_tokens + v.director.output_tokens + v.illustrator.input_tokens + v.illustrator.output_tokens;
        }
    return t;
}
std::string auto_summary(const project& r, const auto_run& run)
{
    if (run.stop == auto_stop::plan_only)
        return "Auto · plan ready: " + (run.compiled.summary.empty() ? std::string("Show plan to read it.") : run.compiled.summary);
    const int i = run.item ? r.find_layer(run.item) : -1;
    if (i < 0)
        return "Auto · " + std::string(auto_stop_text(run.stop)) + (run.message.empty() ? "" : ": " + run.message);
    const auto& l = r.layers[size_t(i)];
    const auto t = totals(l, run.id);
    const auto* v = find_version(l, l.version);
    const int issues = v ? std::max(0, v->issues) : 0;
    std::string out = run.stop == auto_stop::asking ? std::format("Auto · round {} of {} done", run.drawings, run.settings.rounds)
                                                    : std::format("Auto · best of {}", t.rounds);
    out += std::format(" · {} · {}", issues == 0 ? std::string("no issues") : std::format("{} {}", issues, issues == 1 ? "issue" : "issues"),
                       minutes(t.seconds));
    if (run.stop != auto_stop::asking && run.stop != auto_stop::passed)
        out += " · " + std::string(auto_stop_text(run.stop));
    if (!run.message.empty() && (run.stop == auto_stop::failed || run.stop == auto_stop::no_drawing))
        out += ": " + run.message;
    return out;
}
}  // namespace

// What one project's Auto run needs between rounds.
struct editor_window::auto_state
{
    std::shared_ptr<auto_run> run;
    ai_account planner;
    std::optional<ai_account> drawer;
    std::filesystem::path parent;
    auto_settings settings;
    bool arrange = false;
    std::string preset_plan;  // Re-run from plan: draw from this, no re-analysis
    // UI copies, updated by progress (the run itself belongs to the worker while it goes).
    std::string plan, step;
    std::chrono::steady_clock::time_point started{};
    bool running = false;
};

// What the Send dialog holds while it is open.
struct editor_window::send_state
{
    std::unique_ptr<rap::window> window;
    std::shared_ptr<project> doc;
    std::shared_ptr<prepared_ai_upload> upload;
    std::filesystem::path parent;
    std::vector<ai_account> entries;  // the default first
    std::vector<std::unique_ptr<rap::image>> thumbs;
    std::vector<raster> previews;
    rap::drop_down* provider = nullptr;
    rap::label *draws = nullptr, *sizes = nullptr;
    rap::combo* instructions = nullptr;
    rap::text_view* prompt = nullptr;
    rap::widget* prompt_box = nullptr;
    bool sent = false;
    const ai_account& chosen() const { return entries[size_t(std::clamp(provider->current(), 0, int(entries.size()) - 1))]; }
};

ai_accounts editor_window::ai_accounts_now() const
{
    return test_accounts_ ? *test_accounts_ : configured_ai_accounts();
}
std::string editor_window::ai_key(const ai_account& a) const
{
    return test_key_ ? test_key_(a) : load_account_key(a);
}
void editor_window::set_ai_test_hooks(ai_accounts accounts, std::function<std::string(const ai_account&)> key, std::filesystem::path folder)
{
    test_accounts_ = std::move(accounts);
    test_key_ = std::move(key);
    test_folder_ = std::move(folder);
}
// Where AI requests and responses are kept (what was sent, what came back,
// each run's plan): beside a saved project, otherwise in Offcut's own folder.
// Never asked for: a folder prompt in the middle of starting an AI action
// reads as a request to save something.
std::optional<std::filesystem::path> editor_window::ai_folder(const project& p) const
{
    if (!test_folder_.empty())
        return test_folder_;
    if (!p.path.empty())
        return p.path.parent_path();
    return settings_directory() / "AI requests";
}
void editor_window::with_ai_folder(std::shared_ptr<project> p, std::function<void(std::filesystem::path)> then)
{
    const auto folder = *ai_folder(*p);
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec)
    {
        app_.ui.message(window_.get(), {.icon = message_spec::icon::error, .title = "AI requests",
                                        .text = "Offcut couldn't create the folder for AI requests:\n" + utf8(folder) + "\n" + ec.message()});
        return;
    }
    // After the menu or button that asked has finished its click.
    auto weak = std::weak_ptr<void>(alive_);
    app_.ui.post(
        [this, weak, p, folder, then = std::move(then)]
        {
            if (!weak.expired() && !p->busy)
                then(folder);
        });
}
bool editor_window::offer_settings()
{
    try
    {
        if (!ai_accounts_now().entries.empty())
            return false;
    }
    catch (const std::exception& e)
    {
        app_.ui.message(window_.get(), {.icon = message_spec::icon::error, .title = "AI providers", .text = e.what()});
        return true;
    }
    // Nothing to send to yet: Send to AI's body says so, with Open Settings.
    struct prompt
    {
        std::unique_ptr<rap::window> window;
    };
    auto dialog = std::make_shared<prompt>();
    auto weak = std::weak_ptr<void>(alive_);
    dialog->window = app_.ui.create(
        L::dialog{"Send to AI — Offcut",
                  {L::vbox{
                      L::label{"No AI provider yet"},
                      L::label{"Add one in Settings → AI providers: OpenAI, Pollinations, or an OpenAI-compatible server. Nothing is uploaded until you "
                               "confirm what is sent."}
                          .wrap(),
                      L::buttons{L::dialog_button{dialog_role::ok, "Open Settings"}, L::cancel},
                  }}}
            .size(520_px, {}),
        window_.get());
    dialog->window->on_finished(
        [this, weak, dialog](dialog_role role) mutable
        {
            auto keep = std::move(dialog);
            if (role == dialog_role::ok && !weak.expired())
                show_settings(app_.ui, window_.get(), settings_page::ai_providers);
            app_.ui.post([keep] {});
        });
    dialog->window->show();
    return true;
}
const layer* editor_window::selected_item() const
{
    auto p = current();
    return p && p->selected_layer >= 0 && p->selected_layer < int(p->layers.size()) ? &p->layers[size_t(p->selected_layer)] : nullptr;
}

// -- Describe it (①) -----------------------------------------------------------

namespace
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
// A drawing's short name for the log: its take's title, its composition,
// or its fix.
std::string drawing_label(const prepared_ai_upload& u)
{
    const auto& look = u.task == ai_task::describe_scene ? u.words.look : u.words.instructions;
    for (const std::string_view key : {"This drawing's composition: ", "This take: ", "Refinement \""})
        if (const auto at = look.find(key); at != std::string::npos)
        {
            auto text = look.substr(at + key.size());
            text = text.substr(0, std::min(text.find_first_of(":.\"\n"), size_t(48)));
            if (key.starts_with("Refinement"))
                text = "refinement: " + text;
            return text;
        }
    return "a drawing";
}
// One refinement direction, worked until clean: the AI refines, Offcut
// tidies and checks, and what's still wrong goes back to the AI the same
// way, with the problems circled; at most `tries` drawings. All on a copy
// of the project, so nothing is built until the user picks.
// Whether a clean result is still the picture the user picked: empty when it
// is, else what has to change (the likeness check).
using likeness_check = std::function<std::string(const project&)>;
struct refined
{
    ai_result result;  // the finished drawing (tidied), as a version's pixels
    std::shared_ptr<prepared_ai_upload> upload;
    int issues = 0;
    bool alike = true;   // passed the likeness check (or there was none)
    std::string unlike;  // when not: what was lost
};
// With `base_counts`, the base's current version (a plan applied by Offcut)
// is judged first, and kept as it is if it's clean and alike: nothing drawn.
refined refine_until_clean(const project& base, uint32_t item, std::shared_ptr<prepared_ai_upload> first, const std::string& direction,
                           const ai_account& drawer, const std::string& key, const std::filesystem::path& parent, const std::atomic_bool* cancel,
                           round_log& log, size_t step, const likeness_check& alike = {}, bool base_counts = false, int tries = 3)
{
    project scratch = base;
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
        const int issues = std::max(0, v.issues);
        std::string unlike;
        if (!issues && alike)
            try
            {
                unlike = alike(scratch);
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
        if (std::pair(issues, !is_alike) < std::pair(best.issues, !best.alike))
        {
            best.result = r;
            best.result.image = v.image;
            best.upload = made_by;
            best.issues = issues;
            best.alike = is_alike;
            best.unlike = unlike;
        }
        log.note(step, issues       ? std::format("{}: {} {} left", label, issues, issues == 1 ? "problem" : "problems")
                       : !is_alike ? std::format("{}: clean, but not the picture: {}", label, unlike)
                                   : std::format("{}: clean{}", label, alike ? " and alike" : ""));
        feedback = issues ? "Problems found (each circled in magenta in problems.png; the circles only point, never draw them): " + v.findings : !is_alike ? "It no longer reads as the picture the user picked. " + unlike : "";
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
        apply_ai_result(scratch, *u, r);
        tidy_locally(scratch, item, 2, nullptr);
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
        }
        if (v->issues > 0)
        {
            const auto g = dimensions(scratch.options);
            attach_problems(next, mark_problems(v->image, validate_sheets(scratch.cuts, scratch.options, {}), g.w, g.h));
        }
        choose_ai_account(next, drawer);
        u = std::make_shared<prepared_ai_upload>(std::move(next));
    }
    // Kept as a refinement of the drawing the user picked.
    auto kept = std::make_shared<prepared_ai_upload>(*best.upload);
    kept->parent = first->parent;
    best.upload = kept;
    return best;
}
}  // namespace
struct editor_window::describe_options
{
    std::weak_ptr<project> doc;
    choose_round round = choose_round::takes;
    std::string description;         // the words the takes were drawn from
    uint32_t item = 0, version = 0;  // compositions and fixes: the drawing they start from
    int tries = 0;                   // Try again: how many times this round was drawn again
    // One per drawing, in step: its request (look, palette, words) and result.
    std::vector<std::shared_ptr<prepared_ai_upload>> uploads;
    std::vector<ai_result> results;
    // Between rounds: the drawing picked, shown while the next four come.
    std::optional<raster> waiting;
    std::string waiting_text;
    // While drawing: the log of steps, shown on the canvas.
    bool working = false;
    std::shared_ptr<round_log> log;
    bool built = false;    // a pick is already in the project (a composition or fix)
    bool unclean = false;  // refinements: none came out clean; these are the best
    std::string instruction;  // refinements: the director's, what they carry out
};
namespace
{
// The description when the box is left empty.
const std::string surprise_me =
    "Surprise me: anything at all that makes a beautiful shadowbox. Each take is a completely different subject, setting and story, "
    "not four versions of one idea.";
// Compositions keep the chosen style and arrange the subject differently:
// two fours, the second for Try again.
const char* const compositions[] = {
    "close: the main subject large, filling most of the frame, at eye level and centred",
    "wide: the subject small in a big panoramic landscape, with lots of depth between the layers",
    "low, looking up: the subject off-centre on a third, a strong diagonal through the frame",
    "framed: looking through something near (an arch, window, branches or doorway) at the subject further back",
    "high, looking down on the whole scene from above",
    "symmetrical: the subject dead centre, with matching shapes either side",
    "a tunnel of layers converging on a far point where the subject stands",
    "the subject seen from behind or side-on, in silhouette against the backing",
};
}  // namespace
void editor_window::describe_scene()
{
    end_rounds({});
    start_round(choose_round::takes, 0, 0, {});
}
void editor_window::start_round(choose_round round, uint32_t item, uint32_t version, const std::string& more, const std::string& said)
{
    // Whatever stops this round from starting also ends the wait for it.
    const auto give_up = [this](const std::string& why)
    {
        if (options_ && (options_->waiting || options_->working))
            end_rounds({});
        if (!why.empty())
            flash(why);
    };
    auto p = current();
    if (!p || p->busy)
        return give_up({});
    if (offer_settings())
        return give_up({});
    ai_accounts accounts;
    try
    {
        accounts = ai_accounts_now();
    }
    catch (const std::exception& e)
    {
        give_up({});
        app_.ui.message(window_.get(), {.icon = message_spec::icon::error, .title = "AI providers", .text = e.what()});
        return;
    }
    const auto* drawer = drawing_account(accounts);
    if (!drawer)
    {
        give_up({});
        flash("Drawing needs an image provider: Settings → AI providers → Draws with.", 20, "AI providers…",
              [this] { show_settings(app_.ui, window_.get(), settings_page::ai_providers); });
        return;
    }
    // Drawing this round again (Try again): what was just shown is passed on.
    const auto previous = options_ && options_->round == round && !options_->waiting ? options_ : nullptr;
    const int tries = previous ? previous->tries + 1 : 0;
    // Refinements carry out the director's instruction, on Try again too.
    const std::string instruction = !said.empty() ? said : previous ? previous->instruction : std::string();
    // Nothing written: surprise me, four completely different scenes.
    auto description = previous ? previous->description : describe_text_->text();
    if (description.find_first_not_of(" \t\r\n") == std::string::npos)
        description = surprise_me;
    const bool extra = more.find_first_not_of(" \t\r\n") != std::string::npos;
    // Takes come from the planning model when there is one: four ideas made
    // for these words, each with its own style, layers and colours. Without
    // one, built-in looks (a second four on Try again).
    const auto* planner = round == choose_round::takes ? planning_account(accounts) : nullptr;
    const std::optional<director_endpoint> plans = planner ? std::optional(director_endpoint_for(*planner)) : std::nullopt;
    // Refinements are planned by it too, when there is one: what is card and
    // what is a hole, four ways, each checked for likeness before it's shown.
    const auto* composer = round == choose_round::fixes ? planning_account(accounts) : nullptr;
    const std::optional<director_endpoint> composes = composer ? std::optional(director_endpoint_for(*composer)) : std::nullopt;
    // What the user sees named by number, for their words: the takes and
    // compositions in words (they're drawn fresh, not as edits, so they
    // don't cling to the old pictures); fixes also attach the old drawings.
    std::string shown_words;
    std::vector<raster> shown_pictures;
    if (previous)
    {
        for (size_t i = 0; i < previous->uploads.size(); ++i)
            shown_words += std::format("{}. {}\n", i + 1, previous->uploads[i]->words.look);
        if (round == choose_round::fixes)
            for (const auto& r : previous->results)
                shown_pictures.push_back(r.image);
    }
    std::string about;
    if (previous && !plans)
        about = round == choose_round::fixes
                    ? "The images named option-1 to option-4 are the four drawings the user was just shown, numbered as they saw them."
                    : "The user was just shown four drawings, numbered:\n" + shown_words + "Draw something new, not one of those.";
    if (extra)
        about += (about.empty() ? "" : "\n") + std::string("The user says: ") + more;
    const auto drawing = *drawer;
    const auto finish = [shown_pictures, drawing](prepared_ai_upload u)
    {
        if (!shown_pictures.empty())
            attach_options(u, shown_pictures);
        choose_ai_account(u, drawing);
        return std::make_shared<prepared_ai_upload>(std::move(u));
    };
    std::vector<std::shared_ptr<prepared_ai_upload>> uploads;
    std::vector<std::string> directions;  // refinements: each one's way, for its later tries
    try
    {
        std::vector<prepared_ai_upload> made;
        if (round == choose_round::takes)
        {
            made = prepare_describe_options(*p, description, {}, tries);
            if (!about.empty())
                for (auto& u : made)
                    u.words.look += "\n" + about;
        }
        else if (round == choose_round::compositions)
        {
            // The style is settled: the chosen take's words, layers and
            // colours, drawn fresh with a different arrangement each.
            if (!chosen_style_)
                throw std::runtime_error("Pick a take first.");
            for (int i = 0; i < 4; ++i)
            {
                auto u = *chosen_style_;
                u.images.clear();
                u.item = item;
                u.parent = version;
                u.words.look += std::string("\nKeep exactly this style: its colours, level of detail and shape language. This drawing's composition: ") +
                                compositions[(size_t(tries % 2) * 4 + size_t(i))] + ".";
                if (!about.empty())
                    u.words.look += "\n" + about;
                made.push_back(std::move(u));
            }
        }
        else
        {
            const int index = p->find_layer(item);
            const auto* v = index >= 0 ? find_version(p->layers[size_t(index)], version) : nullptr;
            if (!v)
                throw std::runtime_error("The drawing these build on was removed.");
            // Every refinement resolves every problem the check found, each
            // its own way; the drawing goes with the problems circled, so all
            // four work on the same places. With the director's instruction,
            // all four carry it out, each its own way.
            static const char* approach[][2] = {
                {"Thicken and join", "thicken each circled thin part to at least the minimum width, and join each loose piece to a neighbour of its own colour"},
                {"Simplify", "simplify: merge the circled small details into the larger shapes beside them, or leave them out"},
                {"Reshape", "reshape each circled piece so it is wider and rests on the ground, the frame or a larger shape of its colour"},
                {"Bolder shapes", "redraw the circled areas with fewer, bolder shapes in the same colours, keeping what they show"},
            };
            static const char* carry_out[][2] = {
                {"Faithful", "change as little as possible to do it"},
                {"Simplify", "do it by simplifying: merge small details into the larger shapes beside them"},
                {"Reshape", "do it by reshaping the pieces involved, so each rests on the ground, the frame or a larger shape of its colour"},
                {"Bolder shapes", "do it with fewer, bolder shapes in the same colours, keeping what they show"},
            };
            const auto g = dimensions(p->options);
            const auto marked = mark_problems(v->image, validate_sheets(p->cuts, p->options, {}), g.w, g.h);
            for (int i = 0; i < 4; ++i)
            {
                std::string direction =
                    instruction.empty()
                        ? std::format("Refinement \"{}\": resolve every problem below; {}. problems.png is this same drawing with each problem circled in "
                                      "magenta (the circles only point; never draw them). Change only the circled places; keep everything else exactly "
                                      "as it is.",
                                      approach[i][0], approach[i][1])
                        : std::format("Refinement \"{}\": {}\nCarry this out this way: {}. problems.png is this same drawing with the places Offcut "
                                      "found circled in magenta (the circles only point; never draw them). Change only what this asks and the circled "
                                      "places; keep everything else exactly as it is: the layering, the cut-outs that show deeper layers, and the "
                                      "details that make the picture.",
                                      carry_out[i][0], instruction, carry_out[i][1]);
                if (!about.empty())
                    direction += "\n" + about;
                directions.push_back(direction);
                auto u = prepare_refinement(*p, item, version, ai_task::refine, direction + "\nProblems found: " + v->findings);
                // Its own colours, front to back, so its layers stay as they are.
                if (auto palette = parse_palette(v->palette); !palette.empty())
                {
                    u.options.layers = int(palette.size());
                    u.words.palette = std::move(palette);
                    assemble(u);
                }
                attach_problems(u, marked);
                made.push_back(std::move(u));
            }
        }
        for (auto& u : made)
            uploads.push_back(finish(std::move(u)));
    }
    catch (const std::exception& e)
    {
        return give_up(e.what());
    }
    const auto account = *drawer;
    auto key_of = test_key_ ? test_key_ : std::function<std::string(const ai_account&)>(load_account_key);
    static const char* doing[] = {"Drawing 4 different takes", "Drawing 4 compositions in your style",
                                  "Refining 4 ways until each is clean"};
    const std::string what = plans      ? std::string("Planning 4 takes, then drawing them")
                             : composes ? std::string("Planning 4 ways to make your pick work as card, then refining each")
                                        : doing[int(round)];
    // The canvas shows what's happening until the four arrive: the pick, if
    // there is one, beside a log of each step with its time.
    auto log = std::make_shared<round_log>();
    {
        auto w = std::make_shared<describe_options>();
        w->doc = p;
        w->round = round;
        w->description = description;
        w->working = true;
        w->log = log;
        w->waiting_text = what;
        if (options_ && options_->waiting)
            w->waiting = options_->waiting;
        w->built = options_ && options_->built;
        options_ = std::move(w);
        option_images_.clear();
        sync_chooser();
        canvas_->invalidate();
        progress_timer_ = app_.ui.timer(500, true, [this] { canvas_->invalidate(); });
    }
    const int token = rounds_token_;
    with_ai_folder(p,
                   [this, p, uploads, account, key_of, round, item, version, description, what, plans, finish, more, shown_words, tries,
                    token, log, directions, drawing, instruction, composes](std::filesystem::path parent)
                   {
                       if (token != rounds_token_)
                           return;
                       if (p->busy)
                       {
                           end_rounds("Offcut is busy with this project; try again when it's done.");
                           return;
                       }
                       // Per drawing: its result, or empty when that request failed.
                       auto results = std::make_shared<std::vector<std::optional<ai_result>>>();
                       auto left = std::make_shared<std::vector<int>>();  // refinements: problems each still has
                       auto drawn = std::make_shared<std::vector<std::shared_ptr<prepared_ai_upload>>>(uploads);
                       auto weak = std::weak_ptr<void>(alive_);
                       p->ai_running = true;
                       app_.task(
                           p, std::format("{} with {} · {}…", what, account.name, uploads.front()->endpoint.model),
                           [drawn, parent, account, key_of, results, plans, finish, description, more, round, shown_words, log, directions, drawing, item,
                            left, composes, version, instruction](project& r)
                           {
                               std::string key;
                               try
                               {
                                   r.activity.clear();
                                   if (round == choose_round::takes && !plans)
                                       r.activity = "Offcut's own looks: with a planning model (Settings → AI providers → Plans with), the takes are made for your words. ";
                                   if (plans)
                                   {
                                       // Plan first; if that fails, draw the built-in looks and say so.
                                       const auto step = log->add(std::format("Planning four takes for your words with {}", plans->model));
                                       try
                                       {
                                           const auto takes = director_takes(*plans, description, r.options.layers, r.options.width_mm, r.options.height_mm,
                                                                             r.options.bridge_mm, more, shown_words, utf8(parent), r.cancel.get());
                                           std::string titles;
                                           for (const auto& t : takes)
                                               titles += (titles.empty() ? "" : " · ") + t.title;
                                           log->done(step, titles);
                                           auto made = prepare_describe_options(r, description, takes);
                                           drawn->clear();
                                           for (auto& u : made)
                                               drawn->push_back(finish(std::move(u)));
                                       }
                                       catch (const ai_cancelled&)
                                       {
                                           throw;
                                       }
                                       catch (const std::exception& e)
                                       {
                                           log->done(step, std::string("failed, so Offcut's own looks instead: ") + e.what(), true);
                                           r.activity = std::string("Planning the takes failed, so these are Offcut's own looks: ") + e.what() + " ";
                                       }
                                   }
                                   // Refinements, planned: per drawing, the copy of the
                                   // project it starts from (its approach applied) and
                                   // its likeness check. Else Offcut's four fixed ways.
                                   auto ways = directions;
                                   std::vector<std::shared_ptr<const project>> bases;
                                   std::vector<likeness_check> checks;
                                   if (round == choose_round::fixes && composes)
                                   {
                                       const auto step = log->add(std::format("Planning what is card and what is a hole, four ways, with {}", composes->model));
                                       try
                                       {
                                           const auto in = composition_input(r, item, version,
                                                                             instruction + (more.empty() ? "" : (instruction.empty() ? "" : "\n") + more));
                                           const auto& picked = *find_version(r.layers[size_t(r.find_layer(item))], version);
                                           const auto depth = estimate_picture_depth(picked.image);
                                           const auto colours = drawing_colours(picked.image, depth ? &*depth : nullptr);
                                           const auto plan = std::make_shared<const composition_plan>(
                                               director_composition(*composes, in, colours, utf8(parent), r.cancel.get()));
                                           std::string titles;
                                           std::vector<std::shared_ptr<prepared_ai_upload>> planned;
                                           std::vector<std::string> planned_ways;
                                           for (const auto& a : plan->approaches)
                                           {
                                               titles += (titles.empty() ? "" : " · ") + a.title;
                                               auto b = std::make_shared<const project>(planned_base(r, item, version, *plan, a));
                                               const auto& bl = b->layers[size_t(b->find_layer(item))];
                                               const auto* bv = find_version(bl, bl.version);
                                               auto way = approach_instructions(*plan, a);
                                               auto u = prepare_refinement(*b, item, bl.version, ai_task::refine,
                                                                           way + (bv->issues > 0 ? "\nProblems found (each circled in magenta in problems.png; the circles "
                                                                                                   "only point, never draw them): " + bv->findings
                                                                                                 : std::string()));
                                               u.options.layers = int(a.cards.size());
                                               u.words.palette = a.cards;
                                               assemble(u);
                                               if (bv->issues > 0)
                                               {
                                                   const auto g = dimensions(b->options);
                                                   attach_problems(u, mark_problems(bv->image, validate_sheets(b->cuts, b->options, {}), g.w, g.h));
                                               }
                                               // On Try again the user's words went to the planner, not
                                               // the old pictures to the illustrator.
                                               choose_ai_account(u, drawing);
                                               planned.push_back(std::make_shared<prepared_ai_upload>(std::move(u)));
                                               planned_ways.push_back(std::move(way));
                                               bases.push_back(b);
                                               checks.push_back(
                                                   [composes, in, plan, a, item, parent, cancel = r.cancel](const project& s)
                                                   {
                                                       auto li = in;
                                                       li.images = {in.images.front(), upload_image("built.png", built_picture(s, item))};
                                                       const auto verdict = director_likeness(*composes, li, *plan, a, utf8(parent), cancel.get());
                                                       if (verdict.pass)
                                                           return std::string();
                                                       std::string lost;
                                                       for (const auto& x : verdict.lost)
                                                           lost += (lost.empty() ? "" : "; ") + x;
                                                       return (lost.empty() ? std::string() : "Lost: " + lost + ". ") + verdict.fix;
                                                   });
                                           }
                                           *drawn = std::move(planned);
                                           ways = std::move(planned_ways);
                                           log->done(step, titles);
                                       }
                                       catch (const ai_cancelled&)
                                       {
                                           throw;
                                       }
                                       catch (const std::exception& e)
                                       {
                                           bases.clear();
                                           checks.clear();
                                           log->done(step, std::string("failed, so Offcut's four fixed ways instead: ") + e.what(), true);
                                       }
                                   }
                                   const auto& uploads = *drawn;
                                   key = key_of(account);
                                   // Each drawing is its own request, all at once.
                                   std::vector<std::future<ai_result>> pending;
                                   // Refinements work on a copy of the project, so nothing is built until a pick.
                                   const auto base = round == choose_round::fixes ? std::make_shared<project>(r) : nullptr;
                                   left->assign(uploads.size(), 0);
                                   for (size_t n = 0; n < uploads.size(); ++n)
                                   {
                                       const auto& u = uploads[n];
                                       const auto step = log->add(std::format("{}. Drawing {} with {}", n + 1, drawing_label(*u), u->endpoint.model));
                                       pending.push_back(std::async(std::launch::async,
                                                                    [u, &key, &parent, &r, log, step, base, n, ways, drawing, item, left, bases, checks, version]
                                                                    {
                                                                        try
                                                                        {
                                                                            if (base)
                                                                            {
                                                                                const bool planned = n < bases.size();
                                                                                auto done = refine_until_clean(planned ? *bases[n] : *base, item, u, ways.at(n), drawing, key,
                                                                                                               parent, r.cancel.get(), *log, step,
                                                                                                               planned ? checks[n] : likeness_check{}, planned);
                                                                                // Shown only clean and alike; else counted as left.
                                                                                (*left)[n] = done.issues + (done.alike ? 0 : 1);
                                                                                *u = *done.upload;
                                                                                u->parent = version;  // a refinement of the pick
                                                                                log->done(step, done.issues  ? std::format("best has {} {} left", done.issues,
                                                                                                                           done.issues == 1 ? "problem" : "problems")
                                                                                                : !done.alike ? "clean, but it lost the picture: " + done.unlike
                                                                                                              : "clean");
                                                                                return done.result;
                                                                            }
                                                                            auto made = u->images.empty() ? request_ai_options(*u, 1, key, parent, r.cancel.get()).at(0)
                                                                                                          : request_ai_image(*u, key, parent, r.cancel.get());
                                                                            log->done(step);
                                                                            return made;
                                                                        }
                                                                        catch (const ai_cancelled&)
                                                                        {
                                                                            log->done(step, "stopped", true);
                                                                            throw;
                                                                        }
                                                                        catch (const std::exception& e)
                                                                        {
                                                                            log->done(step, redact_ai_secret(ai_failure_detail(e), key), true);
                                                                            throw;
                                                                        }
                                                                    }));
                                   }
                                   std::exception_ptr first;
                                   for (auto& f : pending)
                                   {
                                       try
                                       {
                                           results->push_back(f.get());
                                       }
                                       catch (...)
                                       {
                                           results->push_back(std::nullopt);
                                           if (!first)
                                               first = std::current_exception();
                                       }
                                   }
                                   const auto made = std::ranges::count_if(*results, [](const auto& x) { return x.has_value(); });
                                   {
                                       std::ofstream out(std::filesystem::path(parent) / "activity-log.txt", std::ios::app | std::ios::binary);
                                       for (const auto& st : log->copy())
                                           out << std::format("{}  {:.1f} s{}{}\n", st.text, st.took.value_or(0), st.note.empty() ? "" : ": ", st.note);
                                       out << "\n";
                                   }
                                   if (!made)
                                       std::rethrow_exception(first);
                                   r.activity += std::format("{} drawings: pick one on the canvas.", made);
                               }
                               catch (const ai_cancelled&)
                               {
                                   throw;
                               }
                               catch (const std::exception& e)
                               {
                                   throw std::runtime_error(account.name + ": " + redact_ai_secret(ai_failure_detail(e), key));
                               }
                           },
                           [this, weak, p, drawn, results, round, item, version, description, tries, token, left, instruction](bool success)
                           {
                               if (weak.expired() || token != rounds_token_)
                                   return;  // stopped meanwhile: the drawings stay in the AI requests folder
                               progress_timer_ = {};
                               auto o = std::make_shared<describe_options>();
                               o->doc = p;
                               o->round = round;
                               o->item = item;
                               o->version = version;
                               o->description = description;
                               o->tries = tries;
                               o->instruction = instruction;
                               // Refinements: only the clean ones, if any came out clean.
                               const bool any_clean = round == choose_round::fixes &&
                                                      std::ranges::any_of(std::views::iota(size_t(0), results->size()),
                                                                          [&](size_t i) { return (*results)[i] && i < left->size() && !(*left)[i]; });
                               o->unclean = round == choose_round::fixes && !any_clean;
                               if (success)
                                   for (size_t i = 0; i < results->size(); ++i)
                                       if ((*results)[i] && !(any_clean && i < left->size() && (*left)[i]))
                                       {
                                           o->uploads.push_back((*drawn)[i]);
                                           o->results.push_back(std::move(*(*results)[i]));
                                       }
                               if (o->results.empty())
                               {
                                   end_rounds({});
                                   return;
                               }
                               options_ = std::move(o);
                               option_images_.clear();
                               option_hover_ = -1;
                               chooser_more_->set_text("");
                               sync_chooser();
                               canvas_->invalidate();
                           },
                           "Draw options");
                   });
}
void editor_window::try_round_again()
{
    const auto o = options_;
    if (!o || o->waiting || o->working || o->doc.lock() != current())
        return;
    start_round(o->round, o->item, o->version, chooser_more_->text());
}
void editor_window::end_rounds(const std::string& why)
{
    // A round still drawing is cancelled, and its drawings won't show.
    if (options_ && (options_->waiting || options_->working))
        if (auto p = options_->doc.lock(); p && p->ai_running && p->cancel)
            p->cancel->store(true);
    progress_timer_ = {};
    ++rounds_token_;
    options_.reset();
    option_images_.clear();
    sync_chooser();
    if (!why.empty())
        flash(why);
    canvas_->invalidate();
}
void editor_window::escape_rounds()
{
    const bool built = options_ && options_->built, busy = options_ && (options_->waiting || options_->working);
    end_rounds(built  ? "Stopped: your pick is kept, and the next four won't come."
               : busy ? "Stopped drawing."
                      : "None of these: the drawings stay in the AI requests folder.");
    if (built)
        set_stage(work_step::layers);
}
void editor_window::sync_chooser()
{
    const auto o = options_;
    const bool on = o && !o->waiting && !o->working && o->doc.lock() == current();
    chooser_bar_->set_visible(on);
    if (!on)
        return;
    static const char* title[] = {"Not quite? Say more, and draw 4 new takes:", "Not quite? Say more, and draw 4 new compositions:",
                                  "Not quite? Say more, and draw 4 new refinements:"};
    chooser_title_->set_text(title[int(o->round)]);
}
void editor_window::pick_option(int i, bool stop)
{
    const auto o = options_;
    auto p = o ? o->doc.lock() : nullptr;
    if (!o || o->waiting || o->working || !p || p != current() || p->busy || i < 0 || i >= int(o->results.size()))
        return;
    auto upload = o->uploads[size_t(i)];
    auto result = o->results[size_t(i)];
    if (o->round != choose_round::fixes)
    {
        // A take or composition is the whole frame: fitted to the frame's
        // proportions at its own resolution, it's the item's picture and
        // draft. (At the sheets' grid it was soft, and the image model, given
        // it to refine, drew its blur and steps back in.)
        const auto [w, h] = drawing_size(result.image, p->options.width_mm, p->options.height_mm);
        result.image = fit_raster(result.image, w, h);
        upload->composition = result.image;
    }
    const auto round = o->round;
    const auto description = o->description;
    // The pick stays on screen, and the project as it was, while the next
    // four come: a style only settles the look, so nothing is built from it.
    if (round == choose_round::takes)
        chosen_style_ = upload;
    if (!stop)
    {
        auto w = std::make_shared<describe_options>();
        w->doc = p;
        w->round = round;
        w->description = description;
        w->waiting = result.image;
        w->waiting_text = round == choose_round::takes ? "Your style. Drawing 4 compositions in it…" : "Checking your pick…";
        w->built = round != choose_round::takes;
        ++rounds_token_;
        options_ = std::move(w);
        option_images_.clear();
        sync_chooser();
        canvas_->invalidate();
        if (round == choose_round::takes)
        {
            start_round(choose_round::compositions, 0, 0, {});
            return;
        }
    }
    else
        end_rounds({});
    // Kept: built into the project (a new item for a take or composition, a
    // new version for a fix) and checked. The stage stays put until the
    // rounds end.
    struct kept
    {
        uint32_t item = 0, version = 0;
        int issues = 0;
        std::string instruction;  // the director's, for the refinements
        std::string verdict;
        bool planned = false;  // refined by the composition plan, whatever the check found
    };
    auto out = std::make_shared<kept>();
    auto weak = std::weak_ptr<void>(alive_);
    const int token = rounds_token_;
    // With a planning model, a composition goes on to be planned as it was
    // drawn: the refinement round decides what is card and what is a hole
    // (four ways), so it is always refined, even when it builds as it is
    // (building can lose detail a check of the pieces can't see). Without
    // one, Offcut tidies it and refines what's still wrong.
    bool planned = false;
    if (round == choose_round::compositions && !stop)
        try
        {
            planned = planning_account(ai_accounts_now()) != nullptr;
        }
        catch (const std::exception&)
        {
        }
    app_.task(
        p, stop ? "Making the layers from your pick…" : "Checking your pick…",
        [upload, result, description, out, planned](project& r)
        {
            const auto before = r.step;
            const bool new_item = !upload->item;
            const int index = apply_ai_result(r, *upload, result);
            auto& l = r.layers[size_t(index)];
            if (new_item)
                l.notes = description;
            const auto id = l.id;
            std::string said;
            const auto issues = [&]
            {
                const auto& it = r.layers[size_t(r.find_layer(id))];
                const auto* v = find_version(it, it.version);
                return v ? std::max(0, v->issues) : 0;
            };
            // Offcut tidies the geometry itself (thin parts, loose pieces),
            // unless the plan will settle it.
            if (issues() > 0 && !planned)
                tidy_locally(r, id, 2, &said);
            auto& kept_item = r.layers[size_t(r.find_layer(id))];
            r.step = before;
            out->item = id;
            out->version = kept_item.version;
            out->issues = issues();
            out->planned = planned;
            if (!said.empty())
                r.activity = said + (out->issues ? std::format(" {} still to refine.", out->issues) : " Nothing left to refine.");
        },
        [this, weak, out, stop, token, round](bool success)
        {
            if (weak.expired())
                return;
            if (!success || stop || token != rounds_token_)
            {
                if (success)
                    set_stage(work_step::layers);
                if (token == rounds_token_)
                    end_rounds(stop && success ? "Kept it. Draw it differently (in Layers) can carry on later." : "");
                return;
            }
            // One refinement round: after it, Layers, saying what's left.
            if ((out->issues || out->planned) && round != choose_round::fixes)
                start_round(choose_round::fixes, out->item, out->version, {}, out->instruction);
            else
            {
                end_rounds(out->issues ? std::format("Done. {} {} left for you to look at in Layers (marked red).", out->issues,
                                                     out->issues == 1 ? "problem is" : "problems are")
                                       : "Offcut's check found nothing to refine: every piece is held and wide enough to cut.");
                set_stage(work_step::layers);
            }
        },
        "Use a drawing");
}
namespace
{
float wrapped(painter& painter, float x, float y, float width, const std::string& text, const text_style& style)
{
    const float line_h = painter.measure("Ag", style).h * 1.2f;
    std::string line;
    size_t at = 0;
    while (at <= text.size())
    {
        const size_t end = std::min(text.find(' ', at), text.size());
        const auto word = text.substr(at, end - at);
        const auto tried = line.empty() ? word : line + " " + word;
        if (!line.empty() && painter.measure(tried, style).w > width)
        {
            painter.text({x, y}, line, style);
            y += line_h;
            line = word;
        }
        else
            line = tried;
        at = end + 1;
    }
    if (!line.empty())
    {
        painter.text({x, y}, line, style);
        y += line_h;
    }
    return y;
}
}  // namespace
void editor_window::paint_options(painter& painter, size_f size)
{
    option_rects_.clear();
    const auto o = options_;
    if (!o || o->doc.lock() != current())
        return;
    painter.rect({0, 0, size.w, size.h}, 0, color{24, 27, 29}, std::nullopt);
    const text_style heading{.fg = color{231, 224, 209}, .bold = true, .size = 18};
    const text_style body{.fg = color{163, 176, 176}};
    const float pad = 16, text_w = size.w - 48;
    float top = 76;
    if (o->working)
    {
        // Drawing: what's happening, step by step, beside the pick if any.
        top = wrapped(painter, 24, wrapped(painter, 24, 16, text_w, o->waiting_text, heading) + 6, text_w,
                      "Each drawing takes about a minute; they're drawn at the same time. Esc stops.", body) + 12;
        float log_w = size.w - pad * 2;
        if (o->waiting)
        {
            if (option_images_.empty())
            {
                const auto small = contain(*o->waiting, 1200);
                option_images_.push_back(app_.ui.create_image(small.width, small.height, pixel_format::rgba8, small.rgba.data(), size_t(small.width) * 4));
            }
            const auto& image = *option_images_.front();
            log_w = std::max(320.f, size.w * .45f);
            const auto dst = fit_inside({pad * 2 + log_w, top, size.w - log_w - pad * 3, size.h - top - pad}, float(image.width()), float(image.height()));
            painter.image(image, {0, 0, float(image.width()), float(image.height())}, dst);
            painter.rect({dst.x - 3, dst.y - 3, dst.w + 6, dst.h + 6}, 4, std::nullopt, rap::paint{theme_color::highlight});
        }
        const auto now = round_log::clock::now();
        float y = top + 4;
        const text_style line{.fg = color{214, 220, 218}}, note{.fg = color{140, 152, 152}}, bad{.fg = color{232, 120, 104}};
        for (const auto& st : o->log->copy())
        {
            const double secs = st.took ? *st.took : std::chrono::duration<double>(now - st.began).count();
            const char* mark = !st.took ? "…" : st.failed ? "✗" : "✓";
            painter.text({pad + 8, y}, std::format("{}  {}   {:.0f} s", mark, st.text, secs), st.failed ? bad : line);
            y += 24;
            if (!st.note.empty())
            {
                painter.text({pad + 30, y}, st.note.size() > 140 ? st.note.substr(0, 137) + "…" : st.note, note);
                y += 22;
            }
            y += 4;
        }
        (void)log_w;
        return;
    }
    if (o->waiting)
    {
        // Between rounds: the pick, large, while the next four come.
        if (option_images_.empty())
        {
            const auto small = contain(*o->waiting, 1200);
            option_images_.push_back(app_.ui.create_image(small.width, small.height, pixel_format::rgba8, small.rgba.data(), size_t(small.width) * 4));
        }
        const auto& image = *option_images_.front();
        top = wrapped(painter, 24, wrapped(painter, 24, 16, text_w, o->waiting_text, heading) + 6, text_w,
                      "Offcut tidies it, then refines anything left. Esc stops here and keeps it.", body) + 12;
        const auto dst = fit_inside({pad, top, size.w - pad * 2, size.h - top - pad}, float(image.width()), float(image.height()));
        painter.image(image, {0, 0, float(image.width()), float(image.height())}, dst);
        painter.rect({dst.x - 3, dst.y - 3, dst.w + 6, dst.h + 6}, 4, std::nullopt, rap::paint{theme_color::highlight});
        return;
    }
    if (option_images_.size() != o->results.size())
    {
        option_images_.clear();
        for (const auto& r : o->results)
        {
            const auto small = contain(r.image, 720);
            option_images_.push_back(app_.ui.create_image(small.width, small.height, pixel_format::rgba8, small.rgba.data(), size_t(small.width) * 4));
        }
    }
    static const char* heading_text[] = {"Pick a style", "Pick a composition", "Pick a refinement"};
    static const char* body_text[] = {
        "Four different takes. Click one to settle the style, then pick a composition in it. Shift+click keeps it and stops. Esc: none of these.",
        "Your style, four ways. Click one; Offcut checks and tidies it, and offers one round of refinements if anything's left. Shift+click keeps it and stops. Esc: none of these.",
        "Four refinements, each checked and redrawn until Offcut's check found nothing left. Click one to keep it. Esc: none of these."};
    top = wrapped(painter, 24, wrapped(painter, 24, 16, text_w, heading_text[int(o->round)], heading) + 6, text_w,
                  o->unclean ? "None came out fully clean after three tries each; these are the best. What's left shows red in Layers. Esc: none of these."
                             : body_text[int(o->round)],
                  body) + 4;
    const int n = int(option_images_.size());
    const int columns = n > 1 ? 2 : 1, rows = (n + columns - 1) / columns;
    const float cw = (size.w - pad * (columns + 1)) / columns, ch = (size.h - top - pad * (rows + 1)) / rows;
    for (int i = 0; i < n; ++i)
    {
        const auto& image = *option_images_[size_t(i)];
        // Each drawing under its number, as Try again's words can name it.
        constexpr float label = 26;
        const rect_f cell{pad + (i % columns) * (cw + pad), top + pad + (i / columns) * (ch + pad) + label, cw, ch - label};
        const auto dst = fit_inside(cell, float(image.width()), float(image.height()));
        painter.image(image, {0, 0, float(image.width()), float(image.height())}, dst);
        const bool hot = i == option_hover_;
        painter.rect({dst.x - 3, dst.y - 3, dst.w + 6, dst.h + 6}, 4, std::nullopt, hot ? rap::paint{theme_color::highlight} : rap::paint{color{90, 96, 98}});
        if (hot)
            painter.rect({dst.x - 1, dst.y - 1, dst.w + 2, dst.h + 2}, 3, std::nullopt, rap::paint{theme_color::highlight});
        painter.text({dst.x, dst.y - label}, std::to_string(i + 1), text_style{.fg = hot ? color{240, 236, 226} : color{163, 176, 176}, .bold = true, .size = 17});
        option_rects_.push_back(dst);
    }
}
bool editor_window::options_pointer(const pointer_event& e)
{
    if (!options_ || options_->doc.lock() != current())
        return false;
    int at = -1;
    for (size_t i = 0; i < option_rects_.size(); ++i)
    {
        const auto& r = option_rects_[i];
        if (e.pos.x >= r.x && e.pos.x < r.x + r.w && e.pos.y >= r.y && e.pos.y < r.y + r.h)
            at = int(i);
    }
    if (at != option_hover_)
    {
        option_hover_ = at;
        canvas_->invalidate();
    }
    if (e.type == pointer_event_type::press && e.button == 1 && at >= 0)
        pick_option(at, (e.modifiers & mod_shift) != 0);
    return true;  // the drawings cover the canvas
}

// -- Send to AI ----------------------------------------------------------------

void editor_window::reimagine()
{
    auto p = current();
    if (!p || p->busy || p->layers.empty() || offer_settings())
        return;
    with_ai_folder(p,
                   [this, p](std::filesystem::path parent)
                   {
                       auto upload = std::make_shared<prepared_ai_upload>();
                       auto weak = std::weak_ptr<void>(alive_);
                       app_.task(
                           p, "Preparing AI upload…", [upload](project& r) { *upload = prepare_ai_upload(r); },
                           [this, weak, p, upload, parent](bool success)
                           {
                               if (success && !weak.expired())
                                   open_send_dialog(p, upload, parent);
                           });
                   });
}
void editor_window::refine_dialog(int index, uint32_t version, ai_task task)
{
    auto p = current();
    if (!p || p->busy || index < 0 || index >= int(p->layers.size()) || offer_settings())
        return;
    const auto id = p->layers[size_t(index)].id;
    with_ai_folder(p,
                   [this, p, id, version, task](std::filesystem::path parent)
                   {
                       try
                       {
                           auto upload = std::make_shared<prepared_ai_upload>(prepare_refinement(*p, id, version, task, p->instructions));
                           open_send_dialog(p, upload, parent);
                       }
                       catch (const std::exception& e)
                       {
                           flash(e.what());
                       }
                   });
}
void editor_window::open_send_dialog(std::shared_ptr<project> p, std::shared_ptr<prepared_ai_upload> upload, std::filesystem::path parent)
{
    ai_accounts accounts;
    try
    {
        accounts = ai_accounts_now();
    }
    catch (const std::exception& e)
    {
        app_.ui.message(window_.get(), {.icon = message_spec::icon::error, .title = "AI providers", .text = e.what()});
        return;
    }
    if (accounts.entries.empty())
    {
        offer_settings();
        return;
    }
    if (send_ && send_->window)
        send_->window->close();
    auto s = std::make_shared<send_state>();
    s->doc = p;
    s->upload = upload;
    s->parent = parent;
    // The default "Draws with" entry first.
    if (const auto* d = accounts.default_account())
        s->entries.push_back(*d);
    for (const auto& a : accounts.entries)
        if (s->entries.empty() || a.id != s->entries.front().id)
            s->entries.push_back(a);
    std::vector<std::string> names;
    for (const auto& a : s->entries)
        names.push_back(a.name + (a.model.empty() ? "" : " · " + a.model));
    // Exactly what is uploaded, as thumbnails, decoded from what is sent.
    size_t bytes = 0;
    for (const auto& image : upload->images)
        bytes += image.png.size();
    // The pixels behind each upload, in order.
    if (upload->task == ai_task::reimagine && !upload->item)
    {
        s->previews.push_back(contain(upload->composition, 84));
        for (const auto& source : p->layers)
            if (source.visible)
                s->previews.push_back(contain(cropped(current_pixels(source), effective_transform(source, p->options).crop), 84));
    }
    else if (const int i = p->find_layer(upload->item); i >= 0)
    {
        // Refine sends the version refined; Try again the one its sibling came
        // from: both are upload->parent. The original follows as a reference.
        const auto& l = p->layers[size_t(i)];
        const auto* v = upload->parent ? find_version(l, upload->parent) : nullptr;
        s->previews.push_back(contain(v ? v->image : l.image, 84));
        if (upload->parent)
            s->previews.push_back(contain(l.image, 84));
    }
    const bool follow = upload->task != ai_task::reimagine;
    const auto weak_state = std::weak_ptr<send_state>(s);
    const auto describe = [weak_state]
    {
        auto st = weak_state.lock();
        if (!st)
            return;
        try
        {
            const auto& a = st->chosen();
            choose_ai_account(*st->upload, a);
            const auto& e = st->upload->endpoint;
            st->draws->set_text(std::format("{} · {} · {}", host_of(e.base_url), e.model, e.size));
        }
        catch (const std::exception& e)
        {
            st->draws->set_text(e.what());
        }
        if (st->prompt)
            st->prompt->set_text(st->upload->prompt);
    };
    std::string what = upload->task == ai_task::reimagine ? "Reimagine as shadowbox"
                       : upload->task == ai_task::fix_support ? std::format("Fix with AI: version {}", upload->parent)
                                                              : std::format("{}: version {}", ai_task_name(upload->task), upload->parent);
    auto recent = p->recent_instructions;
    s->window = app_.ui.create(
        L::dialog{"Send to AI — Offcut",
                  {L::vbox{
                      L::label{what},
                      L::form{
                          {"Draws", L::drop_down{names, 0}.bind(s->provider).on_changed([describe](int) { describe(); }).stretch()},
                          {"Sends to", L::label{}.bind(s->draws).wrap().selectable()},
                          {"Sees", L::label{"your pictures (below) and the prompt"}},
                          {"Plans and reviews", L::label{"No reasoning model: Offcut sends a template prompt, and you review each drawing."}.wrap()},
                      }
                          .align_group("send"),
                      L::hbox{
                          L::canvas{}
                              .focusable(false)
                              .width(px(float(std::max<size_t>(1, s->previews.size()) * 92)))
                              .height(92_px)
                              .on_paint(
                                  [weak_state](painter& painter, size_f)
                                  {
                                      auto st = weak_state.lock();
                                      if (!st)
                                          return;
                                      float x = 0;
                                      for (const auto& t : st->thumbs)
                                      {
                                          const auto dst = fit_inside({x + 2, 2, 84, 84}, float(t->width()), float(t->height()));
                                          painter.image(*t, {0, 0, float(t->width()), float(t->height())}, dst);
                                          painter.rect(dst, 0, std::nullopt, rap::paint{theme_color::border});
                                          x += 92;
                                      }
                                  }),
                          L::label{std::format("{} {}, {} KB\nexactly what is uploaded", upload->images.size(), upload->images.size() == 1 ? "image" : "images",
                                               (bytes + 1023) / 1024)}
                              .bind(s->sizes),
                      },
                      L::form{
                          {"Your instructions", L::combo{recent, upload->words.instructions}
                                                    .bind(s->instructions)
                                                    .on_changed(
                                                        [weak_state](const std::string& text)
                                                        {
                                                            if (auto st = weak_state.lock())
                                                            {
                                                                set_ai_instructions(*st->upload, text);
                                                                if (st->prompt)
                                                                    st->prompt->set_text(st->upload->prompt);
                                                            }
                                                        })
                                                    .tooltip("This request only; e.g. “plain sky, a hill running off both sides”. The last ten are in the list.")},
                          {"Until", L::hbox{
                                        L::drop_down{{"Review each drawing"}, 0}
                                            .enabled(false)
                                            .tooltip("Auto until good and Plan only need a reasoning model (Settings → AI providers)"),
                                        L::label{"Rounds"},
                                        L::spin{1, 5, 1}.enabled(false).tooltip("More rounds need a reasoning model to judge each drawing"),
                                    }},
                      }
                          .align_group("send"),
                      L::check{"▸ Full prompt", false}.on_toggled(
                          [weak_state](bool on)
                          {
                              if (auto st = weak_state.lock())
                                  st->prompt_box->set_visible(on);
                          }),
                      L::vbox{
                          L::text_view{upload->prompt}.read_only().height(12_lines).bind(s->prompt),
                          L::hbox{L::label{"The exact text sent. Put changes in Your instructions."}.stretch(),
                                  L::button{"Copy"}.on_click(
                                      [this, weak_state]
                                      {
                                          if (auto st = weak_state.lock())
                                              app_.ui.set_clipboard(st->upload->prompt);
                                      })},
                      }
                          .handle(s->prompt_box)
                          .visible(false),
                      L::label{follow ? "Nothing is sent until Send. One drawing from the version above; about a minute."
                                      : "Nothing is sent until Send. One drawing; about a minute."},
                      L::buttons{L::dialog_button{dialog_role::ok, "Send"}, L::cancel},
                  }}}
            .size(640_px, {}),
        window_.get());
    for (const auto& preview : s->previews)
        if (preview.valid())
            s->thumbs.push_back(app_.ui.create_image(preview.width, preview.height, pixel_format::rgba8, preview.rgba.data(), size_t(preview.width) * 4));
    describe();
    send_ = s;
    auto weak = std::weak_ptr<void>(alive_);
    s->window->on_finished(
        [this, weak, weak_state](dialog_role role)
        {
            auto st = weak_state.lock();
            if (!st || weak.expired())
                return;
            if (role == dialog_role::ok && !st->sent)
            {
                st->sent = true;
                const auto text = st->instructions->text();
                set_ai_instructions(*st->upload, text);
                try
                {
                    const auto account = st->chosen();
                    choose_ai_account(*st->upload, account);
                    remember_instruction(*st->doc, text);
                    start_ai(st->doc, st->upload, account, st->parent, false, {});
                }
                catch (const std::exception& e)
                {
                    app_.ui.message(window_.get(), {.icon = message_spec::icon::error, .title = "Send to AI", .text = e.what()});
                }
            }
            else if (!st->sent)
                flash("Nothing was sent.");
            if (send_ == st)
                app_.ui.post([this, weak, st] {
                    if (!weak.expired() && send_ == st)
                        send_.reset();
                });
        });
    s->window->show();
}
rap::window* editor_window::send_dialog_window() const
{
    return send_ ? send_->window.get() : nullptr;
}
bool editor_window::press_send(const std::string& instructions)
{
    auto s = send_;
    if (!s || !s->window || s->sent)
        return false;
    if (!instructions.empty())
    {
        s->instructions->set_text(instructions);
        set_ai_instructions(*s->upload, instructions);
    }
    s->sent = true;
    const auto text = s->instructions->text();
    set_ai_instructions(*s->upload, text);
    try
    {
        const auto account = s->chosen();
        choose_ai_account(*s->upload, account);
        remember_instruction(*s->doc, text);
        start_ai(s->doc, s->upload, account, s->parent, false, {});
    }
    catch (const std::exception& e)
    {
        flash(e.what());
        return false;
    }
    s->window->close();
    return true;
}
void editor_window::start_ai(std::shared_ptr<project> p, std::shared_ptr<prepared_ai_upload> upload, const ai_account& account, std::filesystem::path parent,
                             bool follow, std::function<void(project&)> before)
{
    if (p->busy)
        return;
    p->ai_running = true;
    following_up_ = follow;
    auto key_of = test_key_ ? test_key_ : std::function<std::string(const ai_account&)>(load_account_key);
    const auto label = upload->task == ai_task::reimagine ? std::string("Reimagine as shadowbox") : std::string(ai_task_name(upload->task)) + " with AI";
    auto weak = std::weak_ptr<void>(alive_);
    app_.task(
        p, std::format("Drawing with {} · {}…", account.name, upload->endpoint.model),
        [upload, parent, account, key_of, before](project& r)
        {
            std::string key;
            try
            {
                key = key_of(account);
                const auto result = request_ai_image(*upload, key, parent, r.cancel.get());
                if (r.cancel && r.cancel->load())
                    throw ai_cancelled();
                // The answer that led here is recorded in the same undo step.
                if (before)
                    before(r);
                apply_ai_result(r, *upload, result);
            }
            catch (const ai_cancelled&)
            {
                throw;
            }
            catch (const std::exception& e)
            {
                throw std::runtime_error(account.name + ": " + redact_ai_secret(ai_failure_detail(e), key));
            }
        },
        [this, weak](bool)
        {
            if (weak.expired())
                return;
            following_up_ = false;
            refresh();
        },
        label);
}

// -- review bar ---------------------------------------------------------------

bool editor_window::reviewing() const
{
    return review_shown_;
}
std::string editor_window::review_line() const
{
    return review_line_;
}
void editor_window::sync_review()
{
    auto p = current();
    if (!p || !review_box_)
        return;
    const auto* l = selected_item();
    const auto* v = l && l->version ? find_version(*l, l->version) : nullptr;
    const bool running = p->busy && p->ai_running && following_up_;
    const bool asking = auto_asking();
    // Only AI at work, or an Auto run asking after a round: a new draft is
    // simply the draft, with the others under Earlier drafts.
    const bool show = running || (asking && v && !p->busy);
    review_box_->set_visible(show);
    review_shown_ = show;
    if (!show)
    {
        review_line_.clear();
        return;
    }
    // Pending chips belong to one version of one item.
    if (chips_project_ != p.get() || !l || chips_layer_ != l->id || !v || chips_version_ != v->id)
    {
        chips_.clear();
        chips_project_ = p.get();
        chips_layer_ = l ? l->id : 0;
        chips_version_ = v ? v->id : 0;
    }
    std::string status, text;
    if (running)
    {
        status = "AI";
        text = p->activity;
    }
    else
    {
        const auto issues = v->issues < 0 ? std::string("not checked") : v->issues == 0 ? std::string("no issues") : std::format("{} {}", v->issues, v->issues == 1 ? "issue" : "issues");
        status = std::format("Draft {} · {} · took {}{}", v->id, issues, seconds_text(v->seconds), v->round > 1 ? std::format(" · round {}", v->round) : "");
        if (!v->plan.empty() && !v->run.empty())
        {
            // An Auto run: the best of its rounds, and what the run took in all.
            const auto t = totals(*l, v->run);
            const auto st = auto_of(p.get());
            status = asking && st && st->run ? std::format("Auto · round {} of {} · {} · {}", v->round, st->run->settings.rounds, issues, minutes(t.seconds))
                                             : std::format("Auto · best of {} · {} · {}", t.rounds, issues, minutes(t.seconds));
        }
        if (!chips_.empty())
            text = "Pending: " + chip_review(chips(), chips_);  // the follow-up itself is in the tooltip
        else if (!v->explanation.empty())
            text = "“" + v->explanation + "”";
        else
            text = "New from AI. Does it work as your shadowbox?";
    }
    review_status_->set_text(status);
    review_text_->set_text(text);
    review_text_->set_tooltip(chips_.empty() || running ? text : chip_instruction(chips(), chips_, p->options));
    review_answers_->set_visible(false);
    review_ask_->set_visible(!running && asking);
    review_cancel_->set_visible(running);
    review_cancel_->set_enabled(p->cancel && !p->cancel->load());
    review_send_->set_visible(!running && !chips_.empty());
    show_plan_->set_enabled(v != nullptr);
    review_line_ = status + "   " + text;
}
rap::menu editor_window::chip_menu(const std::string& menu)
{
    rap::menu m;
    for (const auto& c : chips())
        if (c.menu == menu)
        {
            const bool on = std::ranges::any_of(chips_, [&](const chip_choice& x) { return x.id == c.id; });
            m.push_back({.label = c.label,
                         .action =
                             [this, id = c.id, asks = c.asks(), on]
                         {
                             if (!asks || on)
                             {
                                 toggle_chip(id);
                                 return;
                             }
                             // Use… and Lost a feature… name an element.
                             struct ask
                             {
                                 rap::entry* entry = nullptr;
                             };
                             auto a = std::make_shared<ask>();
                             auto weak = std::weak_ptr<void>(alive_);
                             element_window_ = app_.ui.create(
                                 L::dialog{"Review — Offcut",
                                           {L::vbox{
                                               L::form{{id.starts_with("support") ? "Use what?" : "Which feature?",
                                                        L::entry{}.bind(a->entry).placeholder(id.starts_with("support") ? "reeds" : "the white bib")}},
                                               L::buttons{L::dialog_button{dialog_role::ok, "Add"}, L::cancel},
                                           }}}
                                     .size(420_px, {}),
                                 window_.get());
                             element_window_->on_finished(
                                 [this, weak, a, id](dialog_role role)
                                 {
                                     if (weak.expired())
                                         return;
                                     const auto text = a->entry->text();
                                     if (role == dialog_role::ok && !text.empty())
                                         toggle_chip(id, text);
                                     app_.ui.post([this, weak] {
                                         if (!weak.expired())
                                             element_window_.reset();
                                     });
                                 });
                             element_window_->show();
                         },
                         .checked = on});
        }
    return m;
}
void editor_window::toggle_chip(const std::string& id, const std::string& element)
{
    sync_review();
    const auto it = std::ranges::find(chips_, id, &chip_choice::id);
    if (it != chips_.end())
        chips_.erase(it);
    else
        chips_.push_back({id, element});
    sync_review();
}
void editor_window::follow_up(ai_task task, const std::string& instructions, const std::string& chip_list, const std::string& review)
{
    auto p = current();
    const auto* l = selected_item();
    if (!p || p->busy || !l || !l->version)
        return;
    const auto* v = find_version(*l, l->version);
    if (!v)
        return;
    const auto item = l->id, version = v->id;
    // A follow-up in a thread uploads nothing new to that provider: it sends
    // at once, from the review bar, which shows the provider and Cancel. An
    // entry that has gone asks again through Send to AI.
    std::optional<ai_account> account;
    try
    {
        const auto accounts = ai_accounts_now();
        if (const auto* a = accounts.find(v->account))
            account = *a;
    }
    catch (const std::exception&)
    {
    }
    std::optional<std::filesystem::path> parent;
    std::error_code ec;
    if (!v->request.empty() && std::filesystem::is_directory(from_utf8(v->request).parent_path(), ec))
        parent = from_utf8(v->request).parent_path();
    else
        parent = ai_folder(*p);
    std::shared_ptr<prepared_ai_upload> upload;
    try
    {
        upload = std::make_shared<prepared_ai_upload>(prepare_refinement(*p, item, version, task, instructions));
        if (account)
            choose_ai_account(*upload, *account);
    }
    catch (const std::exception& e)
    {
        flash(e.what());
        return;
    }
    const auto record = [item, version, chip_list, review](project& r)
    {
        const int i = r.find_layer(item);
        if (i < 0)
            return;
        if (auto* answered = find_version(r.layers[size_t(i)], version))
        {
            answered->review = review;
            answered->chips = chip_list;
            if (answered->state == review_state::pending)
                answered->state = review_state::answered;
        }
    };
    chips_.clear();
    if (!account || !parent)
    {
        with_ai_folder(p, [this, p, upload](std::filesystem::path folder) { open_send_dialog(p, upload, folder); });
        return;
    }
    start_ai(p, upload, *account, *parent, true, record);
}
void editor_window::review_use()
{
    auto p = current();
    if (!p || p->busy || p->selected_layer < 0 || p->selected_layer >= int(p->layers.size()))
        return;
    auto& l = p->layers[size_t(p->selected_layer)];
    if (auto* v = find_version(l, l.version))
    {
        v->state = review_state::used;
        v->review = "used";
        v->chips.clear();
        chips_.clear();
        edited("Use AI result", {}, false);
        flash(std::format("Using AI result {}.", v->id));
    }
}
void editor_window::review_try_again()
{
    follow_up(ai_task::try_again, {}, {}, "try again");
}
void editor_window::review_send()
{
    auto p = current();
    if (!p || chips_.empty())
        return;
    const auto chosen = chips_;
    if (review_through_director(chip_review(chips(), chosen), chip_ids(chosen), chip_review(chips(), chosen)))
        return;
    follow_up(ai_task::refine, chip_instruction(chips(), chosen, p->options), chip_ids(chosen), chip_review(chips(), chosen));
}
void editor_window::review_discard()
{
    auto p = current();
    const auto* l = selected_item();
    if (!p || p->busy || !l || !l->version)
        return;
    const auto item = l->id, version = l->version;
    chips_.clear();
    app_.task(
        p, std::format("Discarding AI result {}…", version),
        [item, version](project& r)
        {
            const int i = r.find_layer(item);
            if (i < 0 || !discard_version(r.layers[size_t(i)], version))
                throw std::runtime_error("That result is already gone.");
            rebuild_sheets(r);
            r.activity = std::format("Discarded AI result {}. Ctrl+Z brings it back.", version);
        },
        {}, "Discard AI result");
}
void editor_window::write_review()
{
    auto p = current();
    const auto* l = selected_item();
    if (!p || !l || !l->version)
        return;
    struct review
    {
        rap::text_view* text = nullptr;
    };
    auto r = std::make_shared<review>();
    auto weak = std::weak_ptr<void>(alive_);
    const auto initial = chip_instruction(chips(), chips_, p->options);
    // The dialog stays open while the user works on: it's for the result
    // shown now, and Send goes there, whatever is selected by then.
    const std::weak_ptr<project> doc = p;
    const auto item = l->id, version = l->version;
    const auto chips_then = chips_;
    review_window_ = app_.ui.create(
        L::dialog{std::format("Review of {}, result {} — Offcut", l->name, version),
                  {L::vbox{
                      L::label{"What should change? It is sent as one refinement, with what Offcut found."}.wrap(),
                      L::text_view{initial}.height(8_lines).bind(r->text),
                      L::hbox{L::button{"Mark"}.enabled(false).tooltip("Drawing round what should change comes with the next phase"), L::spacer{}},
                      L::buttons{L::dialog_button{dialog_role::ok, "Send"}, L::cancel},
                  }}}
            .size(520_px, {})
            .modeless(),
        window_.get());
    review_window_->on_finished(
        [this, weak, r, doc, item, version, chips_then](dialog_role role)
        {
            if (weak.expired())
                return;
            const auto text = r->text->text();
            if (role == dialog_role::ok && text.find_first_not_of(" \t\r\n") != std::string::npos)
                send_review(doc, item, version, chips_then, text);
            app_.ui.post([this, weak] {
                if (!weak.expired())
                    review_window_.reset();
            });
        });
    review_window_->show();
}
// A written review goes to the result it was written for: that project's tab
// and that item are brought back first, as both routes below send what's
// selected. If the result isn't the one shown any more, nothing is sent.
std::string editor_window::bring_back(const std::shared_ptr<project>& p, uint32_t item)
{
    const auto tab = std::ranges::find_if(tabs_, [&](const project_tab& t) { return p && t.document == p; });
    if (tab == tabs_.end())
        return "its project is closed";
    const int index = item ? p->find_layer(item) : -1;
    if (item && index < 0)
        return "its image has been removed";
    if (p->busy)
        return "Offcut is working on that project; try again when it finishes";
    if (selected_ != tab->id)
    {
        end_crop(true);
        selected_ = tab->id;
        tab_bar_->select(tab->id);
        refresh();
    }
    if (index >= 0 && p->selected_layer != index)
        select_layer(index);
    return {};
}
void editor_window::send_review(const std::weak_ptr<project>& doc, uint32_t item, uint32_t version, const std::vector<chip_choice>& chips_then,
                                const std::string& text)
{
    const auto p = doc.lock();
    const int index = p ? p->find_layer(item) : -1;
    if (index >= 0 && p->layers[size_t(index)].version != version)
    {
        flash(std::format("Result {} isn't the one shown any more, so the review written for it wasn't sent.", version));
        return;
    }
    if (const auto why = bring_back(p, item); !why.empty())
    {
        flash("The review wasn't sent: " + why + ".");
        return;
    }
    // The chips ticked on the review bar meanwhile are this result's own;
    // otherwise those ticked when the review was opened.
    const auto chosen = chips_project_ == p.get() && chips_layer_ == item && chips_version_ == version ? chips_ : chips_then;
    const auto summary = "review: " + text.substr(0, 200);
    if (!review_through_director(text, chip_ids(chosen), summary))
        follow_up(ai_task::refine, text, chip_ids(chosen), summary);
}
void editor_window::show_record(int index, uint32_t version)
{
    if (auto p = current(); p && index >= 0 && index < int(p->layers.size()))
        if (const auto* v = find_version(p->layers[size_t(index)], version); v && !v->plan.empty())
        {
            show_plan(v->plan, index, version);
            return;
        }
    show_record_details(index, version);
}
void editor_window::show_record_details(int index, uint32_t version)
{
    auto p = current();
    if (!p || index < 0 || index >= int(p->layers.size()))
        return;
    const auto& l = p->layers[size_t(index)];
    const auto* v = find_version(l, version);
    if (!v)
    {
        flash("Version 0 is the original: it has no plan or prompt.");
        return;
    }
    std::string record = std::format(
        "{} · version {} (from {}) · run {} round {}\n{} · {} · {}\n{} · {} · issues {} · score {}\nPrompt files: {}\nRequest: {}\n{}{}{}",
        v->task, v->id, v->parent, v->run.empty() ? "–" : v->run, v->round, v->provider, v->model, v->created, seconds_text(v->seconds),
        v->illustrator.input_tokens + v->illustrator.output_tokens ? std::format("{} + {} tokens", v->illustrator.input_tokens, v->illustrator.output_tokens)
                                                                   : std::string("tokens not reported"),
        v->issues, v->score, v->prompt_files, v->request, v->findings.empty() ? "" : "Found: " + v->findings + "\n",
        v->review.empty() ? "" : "Answer: " + v->review + (v->chips.empty() ? "" : " (" + v->chips + ")") + "\n",
        v->plan.empty() ? "Plan: none (template prompt; a reasoning model writes plans)\n" : "Plan: " + v->plan + "\n");
    record_window_ = app_.ui.create(L::dialog{std::format("Version {} — Offcut", v->id),
                                              {L::vbox{
                                                  L::label{record}.wrap().selectable(),
                                                  L::label{"Prompt sent"},
                                                  L::text_view{v->prompt}.read_only().height(14_lines),
                                                  L::text_view{v->measurements}.read_only().monospace().height(4_lines),
                                                  L::buttons{L::dialog_button{dialog_role::close}},
                                              }}}
                                        .size(680_px, {})
                                        .modeless(),
                                    window_.get());
    auto weak = std::weak_ptr<void>(alive_);
    record_window_->on_finished(
        [this, weak](dialog_role)
        {
            app_.ui.post([this, weak] {
                if (!weak.expired())
                    record_window_.reset();
            });
        });
    record_window_->show();
}

// -- Drafts ---------------------------------------------------------------------

void editor_window::show_version(int index, uint32_t version)
{
    auto p = current();
    if (!p || p->busy || index < 0 || index >= int(p->layers.size()))
        return;
    const auto item = p->layers[size_t(index)].id;
    if (p->layers[size_t(index)].version == version)
        return;
    app_.task(
        p, std::format("Showing version {}…", version),
        [item, version](project& r)
        {
            const int i = r.find_layer(item);
            if (i < 0 || !set_current_version(r.layers[size_t(i)], version))
                throw std::runtime_error("That version is gone.");
            const auto found = rebuild_sheets(r);
            r.activity = std::format("Version {} is current: {}.", version,
                                     found.count() ? std::format("{} {}", found.count(), found.count() == 1 ? "issue" : "issues") : std::string("no issues"));
        },
        {}, std::format("Show version {}", version));
}
void editor_window::sync_versions()
{
    const auto* l = selected_item();
    auto p = current();
    const bool show = p && l && !l->versions.empty();
    placement_box_->set_visible(!l || l->type != layer_type::ai_illustration);
    versions_box_->set_visible(show);
    if (!show)
        return;

}
const rap::image* editor_window::version_thumbnail(const layer& l, uint32_t version)
{
    const auto* v = version ? find_version(l, version) : nullptr;
    const auto& image = v ? v->image : l.image;
    if (!image.valid())
        return nullptr;
    const auto key = std::format("v{}:{}:{}", l.id, version, static_cast<const void*>(image.rgba.data()));
    auto& slot = version_thumbs_[key];
    if (!slot)
    {
        if (version_thumbs_.size() > 256)
        {
            version_thumbs_.clear();
            return version_thumbnail(l, version);
        }
        const auto small = contain(image, 140);
        slot = app_.ui.create_image(small.width, small.height, pixel_format::rgba8, small.rgba.data(), size_t(small.width) * 4);
    }
    return slot.get();
}
rap::menu editor_window::version_menu()
{
    auto p = current();
    const auto* l = selected_item();
    if (!p || !l)
        return {};
    const uint32_t id = strip_focus_ && (find_version(*l, strip_focus_) || strip_focus_ == 0) ? strip_focus_ : l->version;
    const int index = p->selected_layer;
    const bool ready = !p->busy;
    return {
        {.label = std::format("Version {}", id), .enabled = false},
        {.label = "Show _plan and prompt", .action = [this, index, id] { show_record(index, id); }, .enabled = id != 0},
        {.label = "_Refine…", .action = [this, index, id] { refine_dialog(index, id, ai_task::refine); }, .enabled = ready},
        {.label = "_Try again",
         .action =
             [this, index, id]
         {
             if (auto q = current(); q && index < int(q->layers.size()) && q->layers[size_t(index)].version != id)
             {
                 // Try again acts on the current version: show this one first.
                 flash("Click the version first, then Try again.");
                 return;
             }
             review_try_again();
         },
         .enabled = ready && id != 0},
        {.label = "_Discard",
         .action =
             [this, index, id]
         {
             auto q = current();
             if (!q || q->busy || index >= int(q->layers.size()))
                 return;
             const auto item = q->layers[size_t(index)].id;
             app_.task(
                 q, std::format("Discarding version {}…", id),
                 [item, id](project& r)
                 {
                     const int i = r.find_layer(item);
                     if (i < 0 || !discard_version(r.layers[size_t(i)], id))
                         throw std::runtime_error("That version is already gone.");
                     rebuild_sheets(r);
                 },
                 {}, "Discard AI result");
         },
         .enabled = ready && id != 0},
    };
}

// -- Auto with AI ----------------------------------------------------------------
// docs/ux-design.md section 8, "Using it": the split button, one consent per
// run, progress in the guidance bar, Show plan, and the review bar at the end.


struct editor_window::consent_state
{
    std::unique_ptr<rap::window> window;
    std::shared_ptr<project> doc;
    std::shared_ptr<auto_state> run;
    std::vector<std::unique_ptr<rap::image>> thumbs;
    rap::combo* instructions = nullptr;
    rap::drop_down* until = nullptr;
    rap::spin* rounds = nullptr;
    rap::label* ceiling = nullptr;
    rap::check* remember = nullptr;
    bool started = false;
    auto_settings settings() const
    {
        auto_settings s;
        s.instructions = instructions->text();
        s.until = auto_until(std::clamp(until->current(), 0, 2));
        s.rounds = std::clamp(int(rounds->value()), 1, 5);
        return s;
    }
};
std::shared_ptr<editor_window::auto_state> editor_window::auto_of(const project* p) const
{
    const auto it = autos_.find(p);
    return it == autos_.end() ? nullptr : it->second;
}
bool editor_window::auto_running() const
{
    const auto st = auto_of(current().get());
    return st && st->running;
}
bool editor_window::auto_asking() const
{
    const auto p = current();
    const auto st = auto_of(p.get());
    return st && !st->running && st->run && st->run->stop == auto_stop::asking && p && !p->busy;
}
std::string editor_window::auto_paused_text() const
{
    if (!auto_asking())
        return {};
    const auto st = auto_of(current().get());
    return std::format("Auto paused after round {} of {}", st->run->drawings, st->run->settings.rounds);
}
void editor_window::show_paused_result()
{
    const auto p = current();
    const auto st = auto_of(p.get());
    if (!p || !auto_asking())
        return;
    const auto it = std::ranges::find(p->layers, st->run->item, &layer::id);
    if (it == p->layers.end())
        return;
    if (p->step != work_step::layers)  // drafts and their versions are Layers'
        set_stage(work_step::layers);
    select_layer(int(it - p->layers.begin()));
}
double editor_window::auto_elapsed() const
{
    const auto st = auto_of(current().get());
    return st && st->running ? std::chrono::duration<double>(std::chrono::steady_clock::now() - st->started).count() : 0;
}
std::string editor_window::auto_plan_now() const
{
    const auto st = auto_of(current().get());
    return st ? st->plan : std::string();
}
rap::menu editor_window::auto_menu()
{
    auto p = current();
    const bool ready = p && !p->busy && !p->layers.empty();
    bool plans = false;
    try
    {
        plans = planning_account(ai_accounts_now()) != nullptr;
    }
    catch (const std::exception&)
    {
    }
    const auto until = p ? auto_until(std::clamp(p->auto_until, 0, 2)) : auto_until::good;
    // Each item runs once the menu and its button have finished the click: a
    // dialog opened from inside it fights the popup (it flashes, reopens,
    // and the dialog waits until the menu is dismissed).
    auto weak = std::weak_ptr<void>(alive_);
    const auto later = [this, weak](std::function<void()> f)
    {
        return [this, weak, f = std::move(f)]
        {
            app_.ui.post(
                [weak, f]
                {
                    if (!weak.expired())
                        f();
                });
        };
    };
    return {
        {.label = "_Auto", .action = later([this] { auto_button(); }), .shortcut = "Ctrl+G", .enabled = ready},
        {.label = "_Local only", .action = later([this] { generate(); }), .enabled = ready},
        {.label = "_Plan only…", .action = later([this] { auto_with_ai(auto_until::plan_only); }), .enabled = ready && plans},
        {.label = "A_rrange for me…", .action = later([this] { auto_with_ai(auto_until::good, true); }), .enabled = ready && plans},
        menu_item::separator(),
        {.label = std::format("_Options… ({}, {} rounds)", auto_until_name(until), p ? p->auto_rounds : 3), .action = later([this] { auto_options(); }),
         .enabled = p && !p->busy},
    };
}
void editor_window::auto_button()
{
    auto p = current();
    if (!p || p->busy || p->layers.empty())
        return;
    ai_accounts accounts;
    try
    {
        accounts = ai_accounts_now();
    }
    catch (const std::exception& e)
    {
        // Still makes the sheets, but says it didn't use AI and why.
        generate(
            [this, why = std::string(e.what())]
            {
                flash("Ran on this computer: AI providers couldn't be read (" + why + ").", 20, "AI providers…",
                      [this] { show_settings(app_.ui, window_.get(), settings_page::ai_providers); });
            });
        return;
    }
    switch (native_ai_supported() ? auto_route_for(accounts) : auto_route::local)
    {
        case auto_route::local:
            generate();
            return;
        case auto_route::template_draw:
            reimagine();  // one drawing from the template prompt, as before a director
            return;
        case auto_route::plan_and_arrange:
            auto_with_ai(auto_until(std::clamp(p->auto_until, 0, 2)), true);
            return;
        case auto_route::loop:
            auto_with_ai(auto_until(std::clamp(p->auto_until, 0, 2)));
            return;
    }
}
void editor_window::auto_with_ai(auto_until until, bool arrange, std::string plan, bool replace)
{
    auto p = current();
    if (!p || p->busy || p->layers.empty())
        return;
    if (!replace && auto_asking())
    {
        // A new run would drop the paused one: the user says which.
        auto weak = std::weak_ptr<void>(alive_);
        app_.ui.message(window_.get(),
                        {.icon = message_spec::icon::question,
                         .title = "Auto",
                         .text = auto_paused_text() + ". Continue it?",
                         .detail = "Yes continues the paused run. No starts a new run; the paused one stops where it is, and its results stay in Versions.",
                         .buttons = {dialog_role::yes, dialog_role::no, dialog_role::cancel}},
                        [this, weak, until, arrange, plan](dialog_role role)
                        {
                            if (weak.expired())
                                return;
                            if (role == dialog_role::yes)
                                auto_continue();
                            else if (role == dialog_role::no)
                                auto_with_ai(until, arrange, plan, true);
                        });
        return;
    }
    ai_accounts accounts;
    try
    {
        accounts = ai_accounts_now();
    }
    catch (const std::exception& e)
    {
        app_.ui.message(window_.get(), {.icon = message_spec::icon::error, .title = "AI providers", .text = e.what()});
        return;
    }
    const auto* planner = planning_account(accounts);
    if (!planner)
    {
        flash("Plan only and Arrange for me need a reasoning model: Settings → AI providers → Plans and reviews with.");
        return;
    }
    auto st = std::make_shared<auto_state>();
    st->planner = *planner;
    if (const auto* d = drawing_account(accounts); d && !arrange)
        st->drawer = *d;
    st->arrange = arrange || !st->drawer;
    st->settings.rounds = std::clamp(p->auto_rounds, 1, 5);
    st->settings.until = until;
    st->settings.instructions = p->instructions;
    st->preset_plan = std::move(plan);
    if (!st->preset_plan.empty() && !st->drawer)
    {
        flash("Re-run from plan draws: choose a provider under Settings → AI providers → Draws with.");
        return;
    }
    with_ai_folder(p,
                   [this, p, st](std::filesystem::path parent)
                   {
                       st->parent = parent;
                       // Remembered for this project and these providers: no dialog.
                       if (!p->auto_consent.empty() && p->auto_consent == consent_key(st->planner, st->drawer, st->arrange))
                       {
                           start_auto(p, st, true);
                           return;
                       }
                       auto upload = std::make_shared<prepared_ai_upload>();
                       auto weak = std::weak_ptr<void>(alive_);
                       app_.task(
                           p, "Preparing Auto…", [upload](project& r) { *upload = prepare_ai_upload(r); },
                           [this, weak, p, st, upload](bool success)
                           {
                               if (success && !weak.expired())
                                   open_consent(p, st, upload);
                           });
                   });
}
void editor_window::open_consent(std::shared_ptr<project> p, std::shared_ptr<auto_state> st, std::shared_ptr<prepared_ai_upload> upload)
{
    if (consent_ && consent_->window)
        consent_->window->close();
    auto c = std::make_shared<consent_state>();
    c->doc = p;
    c->run = st;
    std::vector<raster> previews;
    previews.push_back(contain(upload->composition, 84));
    for (const auto& source : p->layers)
        if (source.visible)
            previews.push_back(contain(cropped(current_pixels(source), effective_transform(source, p->options).crop), 84));
    size_t bytes = 0;
    for (const auto& image : upload->images)
        bytes += image.png.size();
    const auto& a = st->planner;
    const auto plans = std::format("{} · {} · {}", a.name, a.reasoning_model, host_of(a.base_url));
    const auto draws = st->drawer ? std::format("{} · {} · {}", st->drawer->name, st->drawer->model, host_of(st->drawer->base_url))
                                  : std::string("Nothing draws: Offcut arranges the picture itself");
    const bool plan_only = st->settings.until == auto_until::plan_only;
    const auto title = st->arrange ? "Arrange for me with AI" : plan_only ? "Plan with AI" : "Auto with AI";
    const auto weak_state = std::weak_ptr<consent_state>(c);
    const auto update = [weak_state]
    {
        if (auto s = weak_state.lock())
            s->ceiling->set_text(auto_ceiling(s->settings(), s->run->drawer.has_value() && !s->run->arrange));
    };
    c->window = app_.ui.create(
        L::dialog{std::string(title) + " — Offcut",
                  {L::vbox{
                      L::form{
                          {"Plans and reviews", L::vbox{L::label{plans}.selectable(),
                                                        L::label{"sees: your pictures, each drawing, issue overlays and Offcut's measurements"}}},
                          {"Draws", L::vbox{L::label{draws}.selectable(),
                                            L::label{st->drawer ? "sees: your pictures, the prompt" : "nothing is drawn or uploaded for drawing"}}},
                      }
                          .align_group("consent"),
                      L::hbox{
                          L::canvas{}
                              .focusable(false)
                              .width(px(float(std::max<size_t>(1, previews.size()) * 92)))
                              .height(92_px)
                              .on_paint(
                                  [weak_state](painter& painter, size_f)
                                  {
                                      auto s = weak_state.lock();
                                      if (!s)
                                          return;
                                      float x = 0;
                                      for (const auto& t : s->thumbs)
                                      {
                                          const auto dst = fit_inside({x + 2, 2, 84, 84}, float(t->width()), float(t->height()));
                                          painter.image(*t, {0, 0, float(t->width()), float(t->height())}, dst);
                                          painter.rect(dst, 0, std::nullopt, rap::paint{theme_color::border});
                                          x += 92;
                                      }
                                  }),
                          L::label{std::format("{} {}, {} KB\nexactly what is uploaded", upload->images.size(), upload->images.size() == 1 ? "image" : "images",
                                               (bytes + 1023) / 1024)},
                      },
                      L::form{
                          {"Your instructions", L::combo{p->recent_instructions, st->settings.instructions}
                                                    .bind(c->instructions)
                                                    .tooltip("This run only; e.g. “plain sky; she is called Taco”. The director folds it into its plan.")},
                          {"Until", L::hbox{
                                        L::drop_down{{"Auto until good", "Ask after each round", "Plan only"}, int(st->settings.until)}
                                            .bind(c->until)
                                            .enabled(!st->arrange)
                                            .on_changed([update](int) { update(); }),
                                        L::label{"Rounds"},
                                        L::spin{1, 5, double(st->settings.rounds)}.bind(c->rounds).enabled(!st->arrange).on_changed([update](double) { update(); }),
                                    }},
                      }
                          .align_group("consent"),
                      L::label{}.bind(c->ceiling),
                      L::check{"Don't ask again for this project and these providers", false}.bind(c->remember),
                      L::buttons{L::dialog_button{dialog_role::ok, "Start"}, L::cancel},
                  }}}
            .size(660_px, {}),
        window_.get());
    for (const auto& preview : previews)
        if (preview.valid())
            c->thumbs.push_back(app_.ui.create_image(preview.width, preview.height, pixel_format::rgba8, preview.rgba.data(), size_t(preview.width) * 4));
    update();
    consent_ = c;
    auto weak = std::weak_ptr<void>(alive_);
    c->window->on_finished(
        [this, weak, weak_state](dialog_role role)
        {
            auto s = weak_state.lock();
            if (!s || weak.expired())
                return;
            if (role == dialog_role::ok && !s->started)
                press_start();
            else if (!s->started)
                flash("Nothing was sent.");
            if (consent_ == s)
                app_.ui.post([this, weak, s] {
                    if (!weak.expired() && consent_ == s)
                        consent_.reset();
                });
        });
    c->window->show();
}
rap::window* editor_window::consent_window() const
{
    return consent_ ? consent_->window.get() : nullptr;
}
bool editor_window::press_start(const std::string& instructions, bool remember)
{
    auto c = consent_;
    if (!c || !c->window || c->started || c->doc->busy)
        return false;
    if (!instructions.empty())
        c->instructions->set_text(instructions);
    if (remember)
        c->remember->set_checked(true);
    c->started = true;
    auto& st = *c->run;
    st.settings = c->settings();
    auto& p = *c->doc;
    p.auto_rounds = st.settings.rounds;
    if (st.settings.until != auto_until::plan_only)
        p.auto_until = int(st.settings.until);
    p.instructions = st.settings.instructions;
    remember_instruction(p, st.settings.instructions);
    p.auto_consent = c->remember->checked() ? consent_key(st.planner, st.drawer, st.arrange) : std::string();
    p.dirty = true;
    start_auto(c->doc, c->run, true);
    c->window->close();
    return true;
}
auto_roles editor_window::auto_roles_for(std::shared_ptr<project> p, std::shared_ptr<auto_state> st)
{
    auto_roles roles;
    const auto endpoint = director_endpoint_for(st->planner);
    roles.plan = [endpoint](const director_input& in, const std::filesystem::path& parent, const std::atomic_bool* cancel)
    { return director_plan(endpoint, in, utf8(parent), cancel); };
    roles.critique = [endpoint](const director_input& in, const std::filesystem::path& parent, const std::atomic_bool* cancel)
    { return director_critique(endpoint, in, utf8(parent), cancel); };
    if (st->drawer && !st->arrange)
    {
        roles.illustrator = *st->drawer;
        auto key_of = test_key_ ? test_key_ : std::function<std::string(const ai_account&)>(load_account_key);
        roles.draw = [key_of, account = *st->drawer](const prepared_ai_upload& u, const std::filesystem::path& parent, const std::atomic_bool* cancel)
        {
            std::string key;
            try
            {
                key = key_of(account);
                return request_ai_image(u, key, parent, cancel);
            }
            catch (const ai_cancelled&)
            {
                throw;
            }
            catch (const std::exception& e)
            {
                throw std::runtime_error(account.name + ": " + redact_ai_secret(ai_failure_detail(e), key));
            }
        };
    }
    auto weak = std::weak_ptr<void>(alive_);
    auto doc = std::weak_ptr<project>(p);
    roles.progress = [this, weak, doc, st](const auto_progress& a)
    {
        app_.ui.post(
            [this, weak, doc, st, a]
            {
                auto q = doc.lock();
                if (weak.expired() || !q || !q->busy)
                    return;
                st->step = a.step;
                if (!a.plan.empty())
                    st->plan = a.plan;
                q->activity = "Auto · " + a.step;
                if (a.snapshot)
                {
                    // Each round's version appears in the Versions strip as it lands.
                    q->layers = a.snapshot->layers;
                    q->cuts = a.snapshot->cuts;
                    q->options = a.snapshot->options;
                    if (!q->moved)  // where the user went meanwhile stays
                    {
                        q->selected_layer = a.snapshot->selected_layer;
                        q->step = a.snapshot->step;
                        q->view = a.snapshot->view;
                    }
                }
                refresh();
            });
    };
    return roles;
}
void editor_window::start_auto(std::shared_ptr<project> p, std::shared_ptr<auto_state> st, bool fresh)
{
    if (p->busy)
        return;
    if (fresh)
    {
        auto run = std::make_shared<auto_run>();
        run->id = new_auto_id();
        run->settings = st->settings;
        run->mode = st->arrange ? auto_mode::arrange : auto_mode::full;
        run->folder = st->parent / run->id;
        if (!st->preset_plan.empty())
        {
            run->plan = st->preset_plan;
            run->compiled = validate_director_plan(run->plan, 32);
            run->next = auto_run::step::draw;
        }
        st->run = run;
        st->plan = run->plan;
    }
    st->running = true;
    st->started = std::chrono::steady_clock::now();
    st->step.clear();
    autos_[p.get()] = st;
    chips_.clear();
    following_up_ = false;
    p->ai_running = true;
    auto roles = auto_roles_for(p, st);
    auto run = st->run;
    auto weak = std::weak_ptr<void>(alive_);
    auto_timer_ = app_.ui.timer(1000, true,
                                [this, weak]
                                {
                                    if (!weak.expired())
                                        sync_guidance();
                                });
    const auto first = run->next == auto_run::step::measure_plan ? std::string("Measuring…") : std::string("Compiling the plan…");
    app_.task(
        p, "Auto · " + first,
        [run, roles](project& r)
        {
            run_auto(r, *run, roles, r.cancel.get());
            r.activity = auto_summary(r, *run);
        },
        [this, weak, p, st, run](bool success)
        {
            if (weak.expired())
                return;
            st->running = false;
            st->plan = run->plan;
            // Another tab's run may still be going: its elapsed time keeps ticking.
            if (std::ranges::none_of(autos_, [](const auto& kv) { return kv.second->running; }))
                auto_timer_ = {};
            refresh();
            if (!success)
                return;
            if (run->stop == auto_stop::plan_only)
                show_plan(run->plan);
            else if (run->stop == auto_stop::failed || run->stop == auto_stop::no_drawing)
                app_.ui.message(window_.get(), {.icon = message_spec::icon::warning, .title = "Auto", .text = run->message});
            else if (run->stop == auto_stop::cancelled || run->stop == auto_stop::arranged)
                flash(p->activity);
        },
        st->arrange ? "Arrange for me" : "Auto with AI");
}
void editor_window::auto_continue()
{
    auto p = current();
    auto st = auto_of(p.get());
    if (!p || p->busy || !st || !st->run || st->run->stop != auto_stop::asking)
        return;
    start_auto(p, st, false);
}
void editor_window::auto_stop()
{
    auto p = current();
    auto st = auto_of(p.get());
    if (!p || p->busy || !st || !st->run || st->run->stop != auto_stop::asking)
        return;
    auto run = st->run;
    app_.task(
        p, "Auto · choosing the best round…",
        [run](project& r)
        {
            finish_auto(r, *run);
            r.activity = auto_summary(r, *run);
        },
        {}, "Auto: best round");
}
bool editor_window::review_through_director(const std::string& text, const std::string& chip_list, const std::string& review)
{
    // With a director, chips and reviews are critique input: it writes the
    // concrete refinement or local ops, and the loop runs one more round.
    auto p = current();
    const auto* l = selected_item();
    if (!p || p->busy || !l || !l->version)
        return false;
    const auto* v = find_version(*l, l->version);
    if (!v || v->plan.empty() || v->run.empty())
        return false;
    ai_accounts accounts;
    try
    {
        accounts = ai_accounts_now();
    }
    catch (const std::exception&)
    {
        return false;
    }
    const auto* planner = planning_account(accounts);
    if (!planner)
        return false;
    auto st = std::make_shared<auto_state>();
    st->planner = *planner;
    if (const auto* d = drawing_account(accounts))
        st->drawer = *d;
    try
    {
        st->run = std::make_shared<auto_run>(resume_auto_from(*p, l->id, v->id, text));
    }
    catch (const std::exception& e)
    {
        flash(e.what());
        return false;
    }
    if (st->run->folder.empty())
    {
        const auto folder = ai_folder(*p);
        if (!folder)
            return false;
        st->run->folder = *folder / st->run->id;
    }
    st->settings = st->run->settings;
    st->plan = st->run->plan;
    st->parent = st->run->folder.parent_path();
    // The answer is recorded on the version first, in the same undo step.
    const auto version = v->id;
    if (auto* answered = find_version(p->layers[size_t(p->selected_layer)], version))
    {
        answered->review = review;
        answered->chips = chip_list;
        answered->state = review_state::answered;
    }
    chips_.clear();
    start_auto(p, st, false);
    return true;
}
void editor_window::auto_options()
{
    auto p = current();
    if (!p || p->busy)
        return;
    struct options
    {
        std::unique_ptr<rap::window> window;
        rap::drop_down* until = nullptr;
        rap::spin* rounds = nullptr;
        rap::combo* instructions = nullptr;
    };
    auto o = std::make_shared<options>();
    auto weak = std::weak_ptr<void>(alive_);
    o->window = app_.ui.create(
        L::dialog{"Auto options — Offcut",
                  {L::vbox{
                      L::form{
                          {"Until", L::drop_down{{"Auto until good", "Ask after each round"}, std::clamp(p->auto_until, 0, 1)}.bind(o->until)},
                          {"Rounds", L::spin{1, 5, double(std::clamp(p->auto_rounds, 1, 5))}.bind(o->rounds).tooltip("Drawings per run, 1–5; 3 is the default")},
                          {"Your instructions", L::combo{p->recent_instructions, p->instructions}.bind(o->instructions)},
                      },
                      L::label{"Auto plans and reviews with the “Plans and reviews with” entry and draws with the “Draws with” entry "
                               "(Settings → AI providers). Without them it runs on this computer."}
                          .wrap(),
                      L::label{auto_asking() ? auto_paused_text() + ": Until and Rounds apply to it when you Continue; your instructions, to the next run."
                                             : std::string()}
                          .wrap()
                          .visible(auto_asking()),
                      L::buttons{L::ok, L::cancel},
                  }}}
            .size(520_px, {}),
        window_.get());
    o->window->on_finished(
        [this, weak, o, p](dialog_role role) mutable
        {
            if (weak.expired())
                return;
            if (role == dialog_role::ok && !p->busy)
            {
                p->auto_until = std::clamp(o->until->current(), 0, 1);
                p->auto_rounds = std::clamp(int(o->rounds->value()), 1, 5);
                // A paused run takes the new Until and Rounds for its next rounds.
                if (auto st = auto_of(p.get()); st && !st->running && st->run && st->run->stop == auto_stop::asking)
                {
                    st->settings.until = st->run->settings.until = auto_until(p->auto_until);
                    st->settings.rounds = st->run->settings.rounds = p->auto_rounds;
                }
                p->instructions = o->instructions->text();
                remember_instruction(*p, p->instructions);
                p->dirty = true;
                refresh();
            }
            app_.ui.post([keep = std::move(o)] {});
        });
    o->window->show();
}

// -- Show plan -------------------------------------------------------------------

namespace
{
using detail::json_value;
json_value* member(json_value& n, const std::string& key)
{
    if (n.kind != json_value::object)
        return nullptr;
    const auto it = n.members.find(key);
    return it == n.members.end() ? nullptr : &it->second;
}
std::string text_of(json_value* n)
{
    return n && n->kind == json_value::string ? n->text : std::string();
}
json_value string_value(std::string s)
{
    json_value v;
    v.kind = json_value::string;
    v.text = std::move(s);
    return v;
}
json_value null_value()
{
    json_value v;
    v.text = "null";
    return v;
}
std::array<uint8_t, 3> card_of(const std::string& hex)
{
    const auto p = parse_palette(hex);
    return p.empty() ? std::array<uint8_t, 3>{128, 128, 128} : p.front();
}
}  // namespace
struct editor_window::plan_state
{
    json_value root;
    std::weak_ptr<project> doc;
    int layer = -1;
    uint32_t item = 0;  // that layer's id: what Re-run goes back to, wherever it has moved
    uint32_t version = 0;
    rap::list *sheet_list = nullptr, *feature_list = nullptr;
    rap::drop_down *kind = nullptr, *sheet = nullptr;
    rap::text_view* directions = nullptr;
    rap::label* status = nullptr;
    bool syncing = false;
    std::vector<json_value>& sheets() { return member(root, "sheets")->items; }
    std::vector<json_value>& features() { return member(root, "features")->items; }
    std::string json()
    {
        // The scene directions as edited, one per line.
        auto& d = *member(root, "scene_directions");
        d.items.clear();
        std::string text = directions ? directions->text() : std::string();
        size_t at = 0;
        while (at <= text.size())
        {
            auto end = text.find('\n', at);
            if (end == std::string::npos)
                end = text.size();
            auto line = text.substr(at, end - at);
            line.erase(0, line.find_first_not_of(" \t\r-•"));
            line.erase(line.find_last_not_of(" \t\r") + 1);
            if (!line.empty())
                d.items.push_back(string_value(line));
            at = end + 1;
        }
        return detail::json_dump(root, {});
    }
    class sheet_rows : public rap::list_model
    {
    public:
        explicit sheet_rows(plan_state& s) : s_(s) {}
        size_t row_count() const override { return s_.sheets().size(); }
        std::string text(size_t row, size_t column) const override
        {
            auto& x = s_.sheets()[row];
            switch (column)
            {
                case 0:
                    return text_of(member(x, "card"));
                case 1:
                    return text_of(member(x, "id"));
                case 2:
                    return text_of(member(x, "role"));
                default:
                    return text_of(member(x, "holds"));
            }
        }
        rap::text_style style(size_t row, size_t column) const override
        {
            if (column != 0)
                return {};
            const auto c = card_of(text_of(member(s_.sheets()[row], "card")));
            const bool dark = c[0] * 299 + c[1] * 587 + c[2] * 114 < 128000;
            return {.fg = rap::paint{rap::color{uint8_t(dark ? 255 : 0), uint8_t(dark ? 255 : 0), uint8_t(dark ? 255 : 0), 255}},
                    .bg = rap::paint{rap::color{c[0], c[1], c[2], 255}}};
        }

    private:
        plan_state& s_;
    };
    class feature_rows : public rap::list_model
    {
    public:
        explicit feature_rows(plan_state& s) : s_(s) {}
        size_t row_count() const override { return s_.features().size(); }
        std::string text(size_t row, size_t column) const override
        {
            auto& f = s_.features()[row];
            auto* a = member(f, "arrangement");
            const auto shape = a ? text_of(member(*a, "kind")) : std::string();
            switch (column)
            {
                case 0:
                    return text_of(member(f, "label"));
                case 1:
                    return text_of(member(f, "keep"));
                case 2:
                    if (text_of(member(f, "keep")) == "drop" || !a || a->kind != json_value::object)
                        return "–";
                    if (shape == "hole")
                    {
                        std::string through;
                        if (auto* t = member(*a, "through"))
                            for (const auto& x : t->items)
                                through += (through.empty() ? "" : ", ") + x.text;
                        return "hole through " + through;
                    }
                    if (shape == "merge")
                        return "merged with " + text_of(member(*a, "merge_with"));
                    return "own sheet";
                case 3:
                    return a && a->kind == json_value::object ? text_of(member(*a, "sheet")) : std::string("–");
                case 4:
                {
                    auto* sup = member(f, "support");
                    return sup && sup->kind == json_value::object ? text_of(member(*sup, "by")) : std::string("–");
                }
                default:
                    return text_of(member(f, "simplify_to"));
            }
        }
        void changed(size_t row) { notify_changed(row, 1); }

    private:
        plan_state& s_;
    };
    std::unique_ptr<sheet_rows> sheet_model;
    std::unique_ptr<feature_rows> feature_model;
    std::unique_ptr<rap::window> window;  // last: destroyed before the models its lists show
};
rap::window* editor_window::plan_window() const
{
    return plan_ ? plan_->window.get() : nullptr;
}
void editor_window::show_plan(const std::string& plan_json, int layer, uint32_t version)
{
    auto s = std::make_shared<plan_state>();
    try
    {
        s->root = detail::json_reader(plan_json).parse();
        if (!member(s->root, "sheets") || !member(s->root, "features") || !member(s->root, "scene_directions"))
            throw std::runtime_error("This plan is incomplete.");
    }
    catch (const std::exception& e)
    {
        flash(std::string("The plan can't be shown: ") + e.what());
        return;
    }
    if (plan_ && plan_->window)
        plan_->window->close();
    s->doc = current();
    s->layer = layer;
    if (auto d = s->doc.lock(); d && layer >= 0 && layer < int(d->layers.size()))
        s->item = d->layers[size_t(layer)].id;
    s->version = version;
    s->sheet_model = std::make_unique<plan_state::sheet_rows>(*s);
    s->feature_model = std::make_unique<plan_state::feature_rows>(*s);
    std::string directions, notes;
    for (const auto& d : member(s->root, "scene_directions")->items)
        directions += (directions.empty() ? "" : "\n") + d.text;
    for (const auto* key : {"avoid", "risks"})
        if (auto* a = member(s->root, key); a && !a->items.empty())
        {
            notes += std::string(notes.empty() ? "" : "\n") + (std::string(key) == "avoid" ? "Avoid: " : "Risks:\n");
            for (size_t i = 0; i < a->items.size(); ++i)
                notes += std::string(key) == "avoid" ? (i ? "; " : "") + a->items[i].text : "- " + a->items[i].text + "\n";
        }
    std::vector<std::string> sheet_names;
    for (auto& x : s->sheets())
        sheet_names.push_back(text_of(member(x, "id")) + " · " + text_of(member(x, "role")));
    const auto weak_state = std::weak_ptr<plan_state>(s);
    // The selected feature's form follows the list; edits change the plan.
    const auto selected = [weak_state]() -> json_value*
    {
        auto st = weak_state.lock();
        if (!st || !st->feature_list)
            return nullptr;
        const auto row = st->feature_list->current();
        return row && *row < st->features().size() ? &st->features()[*row] : nullptr;
    };
    const auto fill = [weak_state, selected]
    {
        auto st = weak_state.lock();
        if (!st)
            return;
        auto* f = selected();
        auto* a = f ? member(*f, "arrangement") : nullptr;
        const bool editable = a && a->kind == json_value::object && text_of(member(*f, "keep")) != "drop";
        st->syncing = true;
        st->kind->set_enabled(editable);
        st->sheet->set_enabled(editable);
        if (editable)
        {
            const auto kind = text_of(member(*a, "kind"));
            st->kind->set_current(kind == "hole" ? 1 : kind == "merge" ? 2 : 0);
            const auto sheet = text_of(member(*a, "sheet"));
            for (size_t i = 0; i < st->sheets().size(); ++i)
                if (text_of(member(st->sheets()[i], "id")) == sheet)
                    st->sheet->set_current(int(i));
        }
        st->syncing = false;
    };
    const auto edit = [weak_state, selected]
    {
        auto st = weak_state.lock();
        if (!st || st->syncing)
            return;
        auto* f = selected();
        auto* a = f ? member(*f, "arrangement") : nullptr;
        if (!a || a->kind != json_value::object)
            return;
        const int k = st->kind->current(), sheet = std::clamp(st->sheet->current(), 0, int(st->sheets().size()) - 1);
        const auto sheet_id = text_of(member(st->sheets()[size_t(sheet)], "id"));
        a->members["kind"] = string_value(k == 1 ? "hole" : k == 2 ? "merge" : "sheet");
        a->members["sheet"] = string_value(sheet_id);
        // A hole cuts the sheets in front of the one it shows; a merge needs a neighbour.
        json_value through;
        through.kind = json_value::array;
        if (k == 1)
            for (int i = 0; i < sheet; ++i)
                through.items.push_back(string_value(text_of(member(st->sheets()[size_t(i)], "id"))));
        a->members["through"] = through;
        if (k == 2)
        {
            if (text_of(member(*a, "merge_with")).empty())
                for (auto& other : st->features())
                    if (&other != f && text_of(member(other, "keep")) != "drop")
                    {
                        a->members["merge_with"] = string_value(text_of(member(other, "id")));
                        break;
                    }
        }
        else
            a->members["merge_with"] = null_value();
        st->status->set_text(k == 1 && sheet == 0 ? "A hole shows a deeper sheet: choose one behind the front." : "Edited: Re-run from plan draws from it.");
        st->feature_model->changed(*st->feature_list->current());
    };
    const auto summary = text_of(member(s->root, "summary"));
    s->window = app_.ui.create(
        L::dialog{"Plan — Offcut",
                  {L::vbox{
                      L::label{summary}.wrap().selectable(),
                      L::label{"Sheets, near to far"},
                      L::list{{{"Card", 9_ch}, {"Sheet", 6_ch}, {"Role", 9_ch}, {"Holds", {}, true}}, s->sheet_model.get()}
                          .selection(selection_mode::none)
                          .compact()
                          .height(px(float(32 + 25 * std::min<size_t>(6, s->sheets().size())))),
                      L::label{"Features"},
                      L::list{{{"Feature", 26_ch}, {"Keep", 8_ch}, {"Shown as", 18_ch}, {"Sheet", 6_ch}, {"Held by", 9_ch}, {"Simplify to", {}, true}},
                              s->feature_model.get()}
                          .bind(s->feature_list)
                          .selection(selection_mode::single)
                          .compact()
                          .height(px(float(32 + 25 * std::clamp<size_t>(s->features().size(), 3, 8))))
                          .on_selection_changed(fill),
                      L::form{
                          {"Selected feature", L::hbox{
                                                   L::drop_down{{"Own sheet", "Hole", "Merged with a neighbour"}, 0}
                                                       .bind(s->kind)
                                                       .enabled(false)
                                                       .on_changed([edit](int) { edit(); }),
                                                   L::label{"on sheet"},
                                                   L::drop_down{sheet_names, 0}.bind(s->sheet).enabled(false).on_changed([edit](int) { edit(); }),
                                               }},
                      },
                      L::label{"Scene directions, one per line: the illustrator draws from these"},
                      L::text_view{directions}.height(7_lines).bind(s->directions),
                      L::text_view{notes}.read_only().height(5_lines),
                      L::label{" "}.bind(s->status).ellipsize(),
                      L::hbox{
                          L::button{"Copy"}.tooltip("The plan as text, then as JSON").on_click(
                              [this, weak_state]
                              {
                                  if (auto st = weak_state.lock())
                                  {
                                      const auto json = st->json();
                                      app_.ui.set_clipboard(plan_text(json) + "\n" + json);
                                      st->status->set_text("Copied.");
                                  }
                              }),
                          L::button{"Prompt and record…"}.tooltip("What was sent for this version, and its record").enabled(version != 0).on_click(
                              [this, weak_state]
                              {
                                  if (auto st = weak_state.lock())
                                      show_record_details(st->layer, st->version);
                              }),
                          L::spacer{},
                          L::button{"Re-run from plan"}
                              .tooltip("Compile and draw from this plan as edited, without analysing again")
                              .on_click(
                                  [this, weak_state]
                                  {
                                      auto st = weak_state.lock();
                                      if (!st)
                                          return;
                                      const auto json = st->json();
                                      try
                                      {
                                          validate_director_plan(json, 32);
                                      }
                                      catch (const std::exception& e)
                                      {
                                          st->status->set_text(std::string("Can't draw from this plan: ") + e.what());
                                          return;
                                      }
                                      // This plan's own project and image, whatever is shown by now.
                                      auto p = st->doc.lock();
                                      if (const auto why = bring_back(p, st->item); !why.empty())
                                      {
                                          st->status->set_text("Can't draw from this plan: " + why + ".");
                                          return;
                                      }
                                      st->window->close();
                                      auto_with_ai(auto_until(std::clamp(p->auto_until, 0, 1)), false, json);
                                  }),
                          L::button{"Close"}.on_click(
                              [weak_state]
                              {
                                  if (auto st = weak_state.lock())
                                      st->window->close();
                              }),
                      },
                  }}}
            .size(900_px, {})
            .modeless(),
        window_.get());
    plan_ = s;
    auto weak = std::weak_ptr<void>(alive_);
    s->window->on_finished(
        [this, weak, weak_state](dialog_role)
        {
            auto st = weak_state.lock();
            if (weak.expired() || !st)
                return;
            app_.ui.post([this, weak, st] {
                if (!weak.expired() && plan_ == st)
                    plan_.reset();
            });
        });
    s->window->show();
}
}  // namespace offcut
