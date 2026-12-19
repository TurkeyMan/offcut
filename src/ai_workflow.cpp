#include "ai_workflow.h"
#include <cstring>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <format>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include "director_helpers.h"
#include "export.h"
#include "versions.h"
namespace offcut
{
namespace
{
std::string now_iso()
{
    const std::time_t t = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%S", &local);
    return text;
}
std::string new_run_id()
{
    static std::atomic_uint serial{0};
    return std::format("{:x}-{}", std::chrono::system_clock::now().time_since_epoch().count() / 10000, serial++);
}
const layer& item_of(const project& p, uint32_t id)
{
    const int i = p.find_layer(id);
    if (i < 0)
        throw std::runtime_error("That item is no longer in the project.");
    return p.layers[size_t(i)];
}
const raster& version_pixels(const layer& l, uint32_t version)
{
    if (!version)
        return l.image;
    const auto* v = find_version(l, version);
    if (!v)
        throw std::runtime_error("That version is no longer in the item's thread.");
    return v->image;
}
// What goes over the wire: at most 1024 px on the long side (image models
// work at about that size, and providers charge for input pixels).
std::vector<uint8_t> upload_png(const raster& r)
{
    constexpr int limit = 1024;
    if (std::max(r.width, r.height) <= limit)
        return encode_png(r);
    const double k = double(limit) / std::max(r.width, r.height);
    return encode_png(fit_raster(r, std::max(1, int(std::lround(r.width * k))), std::max(1, int(std::lround(r.height * k)))));
}
std::string joined(const std::vector<std::string>& parts)
{
    std::string out;
    for (const auto& s : parts)
        out += (out.empty() ? "" : "; ") + s;
    return out;
}
}  // namespace
std::vector<std::string> describe_planes(int sheets)
{
    sheets = std::max(2, sheets);
    std::vector<std::string> planes{"the frame border and the nearest foreground, along the bottom and reaching in from the sides"};
    if (sheets >= 3)
        planes.push_back("the main subject, large, standing on the ground");
    static const char* distance[] = {"the middle distance", "the far distance", "the farther distance, paler", "the farthest distance, palest",
                                     "high clouds meeting the top border"};
    for (int i = 0; int(planes.size()) < sheets - 1; ++i)
        planes.push_back(distance[std::min(i, 4)]);
    planes.push_back("the sky or background, one flat colour, nothing in it");
    return planes;
}
prepared_ai_upload prepare_describe(const project& p, const std::string& description)
{
    if (description.find_first_not_of(" \t\r\n") == std::string::npos)
        throw std::runtime_error("Say what the box should show.");
    prepared_ai_upload out;
    out.task = ai_task::describe_scene;
    out.options = p.options;
    out.run = new_run_id();
    out.frame_width_mm = p.options.width_mm;
    out.frame_height_mm = p.options.height_mm;
    out.words.task = ai_task::describe_scene;
    out.words.description = description;
    out.words.style = p.ai_style;
    out.words.planes = describe_planes(p.options.layers);
    return out;
}
std::vector<prepared_ai_upload> prepare_describe_options(const project& p, const std::string& description, const std::vector<scene_take>& takes, int set)
{
    if (!takes.empty())
    {
        std::vector<prepared_ai_upload> out;
        for (const auto& t : takes)
        {
            auto u = prepare_describe(p, description);
            u.words.look = "This take: " + t.title + ". " + t.look;
            u.words.planes = t.planes;
            u.words.palette = t.palette;
            u.options.layers = int(t.planes.size());
            out.push_back(std::move(u));
        }
        return out;
    }
    using rgb = std::array<uint8_t, 3>;
    struct look
    {
        const char* words;
        rgb front;
        std::array<rgb, 7> middle;
        rgb back;
    };
    static const look looks[] = {
        {"This take: storybook. Bright, saturated colours on a sunny day.\nDetail: bold and graphic, a few big flat shapes. Shapes: round and "
         "bubbly. Framing: close, at eye level. Composition: the subject large and centred.", {}, {}, {}},
        {"This take: moonlit night. Cool blues, violets and teals, a glowing moon low in the sky, mysterious and calm.\nDetail: intricate "
         "filigree, lace-like cutwork with many small openings. Shapes: flowing and curvilinear. Framing: wide and panoramic, looking "
         "through tall trees. Composition: a tunnel of layers converging on the moon.",
         {0x14, 0x1a, 0x2e},
         {{{0x3d, 0x5a, 0x9e}, {0x9a, 0x6f, 0xd0}, {0x2f, 0x8a, 0x8a}, {0xd0, 0xc0, 0xf0}, {0x5f, 0x96, 0xd8}, {0x1f, 0x5a, 0x4a}, {0x88, 0xc8, 0xc0}}},
         {0xf0, 0xe0, 0xa0}},
        {"This take: golden hour. Warm ambers, rusts and gold in long evening light.\nDetail: moderate. Shapes: angular and "
         "geometric, faceted. Framing: low, looking up. Composition: the subject off-centre on a third, strong diagonals.",
         {0x3b, 0x1f, 0x14},
         {{{0xb0, 0x44, 0x2a}, {0xf0, 0xa0, 0x40}, {0x6e, 0x7d, 0x2a}, {0xf8, 0xe0, 0x70}, {0x8a, 0x3a, 0x5a}, {0xd0, 0x78, 0x68}, {0xb0, 0xb0, 0x60}}},
         {0xff, 0xf0, 0xd8}},
        {"This take: winter morning. Soft, muted pastels and misty layers, quiet and airy.\nDetail: delicate, fine "
         "edges. Shapes: soft and blobby, stylised folk-art. Framing: narrow, seen through an arch. Composition: symmetrical, a "
         "silhouette against a big open sky.",
         {0x2e, 0x3a, 0x40},
         {{{0x6f, 0x93, 0xb6}, {0xd0, 0x90, 0xa6}, {0x93, 0xb8, 0x8e}, {0xe8, 0xd0, 0xa0}, {0x9a, 0x8a, 0xc8}, {0x5a, 0x74, 0x68}, {0xc0, 0xe0, 0xe8}}},
         {0xf8, 0xf8, 0xfa}},
        // A second four, for Try again without a planning model.
        {"This take: papercut folk art. Warm reds, cream and teal, cheerful and handmade.\nDetail: moderate, decorative patterns cut into "
         "big shapes. Shapes: stylised folk-art, symmetrical motifs, scalloped edges. Framing: eye level, flat and frontal. Composition: "
         "symmetrical, the subject centred with matching ornaments either side.",
         {0x5a, 0x14, 0x14},
         {{{0xc8, 0x3a, 0x2a}, {0xf0, 0xe0, 0xc0}, {0x2a, 0x7a, 0x78}, {0xe8, 0xa0, 0x30}, {0x8a, 0x4a, 0x7a}, {0xa8, 0xc8, 0x90}, {0x40, 0x50, 0x8a}}},
         {0xf8, 0xf4, 0xe8}},
        {"This take: noir. Black, greys and one red accent, dramatic and tense.\nDetail: bold and graphic, hard-edged silhouettes. "
         "Shapes: angular, sharp, long shadows. Framing: high, looking down at a steep angle. Composition: a strong diagonal across the "
         "frame, the subject small at one end.",
         {0x0a, 0x0a, 0x0c},
         {{{0x3a, 0x3a, 0x40}, {0xd0, 0x30, 0x30}, {0x70, 0x70, 0x7a}, {0xa8, 0xa8, 0xb0}, {0x50, 0x58, 0x60}, {0xd8, 0xd0, 0xc0}, {0x8a, 0x20, 0x20}}},
         {0xf4, 0xf2, 0xee}},
        {"This take: art deco. Deep teal, gold and cream, elegant and grand.\nDetail: fine and precise, repeated lines and sunbursts. "
         "Shapes: geometric, stepped and fanned, crisp curves. Framing: wide, looking along an avenue or through a grand arch. Composition: "
         "a tunnel of layers converging on a far point.",
         {0x10, 0x30, 0x3a},
         {{{0xc8, 0xa0, 0x40}, {0x1e, 0x7a, 0x70}, {0xe8, 0xd8, 0xa8}, {0x6a, 0x3a, 0x5a}, {0xa8, 0x78, 0x30}, {0x78, 0xb8, 0xa8}, {0x30, 0x58, 0x90}}},
         {0xf6, 0xef, 0xe0}},
        {"This take: pastel dawn. Peach, lilac and pale blue, soft and dreamy.\nDetail: simple, few shapes. Shapes: soft, blobby and "
         "rounded, like cut felt. Framing: narrow and close on one part of the scene. Composition: off-centre, the subject low on a third "
         "under a big sky.",
         {0x4a, 0x3a, 0x5a},
         {{{0xe8, 0x9a, 0x8a}, {0x8a, 0xb0, 0xc8}, {0xf0, 0xc8, 0xa0}, {0xa0, 0x88, 0xb8}, {0xc8, 0xd8, 0xa0}, {0xd0, 0xa0, 0xc0}, {0x78, 0x90, 0x70}}},
         {0xfc, 0xf4, 0xf0}},
    };
    std::vector<prepared_ai_upload> out;
    const size_t first = size_t(set % 2) * 4;
    for (size_t i = first; i < first + 4; ++i)
    {
        const auto& l = looks[i];
        auto u = prepare_describe(p, description);
        u.words.look = l.words;
        if (i == 0)
            u.words.palette = default_palette(p.options.layers);
        else
        {
            std::vector<rgb> palette{l.front};
            // Past seven middle layers, the colours come round again mixed
            // halfway to the back colour, so no two layers share one.
            for (size_t m = 0; int(palette.size()) < std::max(p.options.layers, 2) - 1; ++m)
            {
                auto c = l.middle[m % l.middle.size()];
                if (m >= l.middle.size())
                    for (int k = 0; k < 3; ++k)
                        c[k] = uint8_t((c[k] + l.back[k]) / 2);
                palette.push_back(c);
            }
            palette.push_back(l.back);
            u.words.palette = std::move(palette);
        }
        out.push_back(std::move(u));
    }
    return out;
}
void attach_problems(prepared_ai_upload& u, const raster& marked)
{
    u.images.push_back({"problems.png", upload_png(marked)});
}
void attach_options(prepared_ai_upload& u, const std::vector<raster>& shown)
{
    for (size_t i = 0; i < shown.size(); ++i)
        u.images.push_back({std::format("option-{}.png", i + 1), upload_png(shown[i])});
}
prepared_ai_upload prepare_ai_upload(const project& p)
{
    if (std::ranges::none_of(p.layers, [](const auto& s) { return s.visible && s.image.valid(); }))
        throw std::runtime_error("Add at least one visible source image before generating with AI.");
    prepared_ai_upload out;
    out.task = ai_task::reimagine;
    out.options = p.options;
    out.run = new_run_id();
    out.frame_width_mm = p.options.width_mm;
    out.frame_height_mm = p.options.height_mm;
    out.words = reimagine_words(p);
    out.composition = flatten(p.layers, p.options);
    out.width = out.composition.width;
    out.height = out.composition.height;
    out.images.push_back({"composition.png", upload_png(out.composition)});
    for (size_t i = 0; i < p.layers.size(); ++i)
    {
        const auto& source = p.layers[i];
        if (source.visible)
            out.images.push_back({std::format("reference-{:02}.png", i + 1), upload_png(cropped(current_pixels(source), effective_transform(source, p.options).crop))});
    }
    assemble(out);
    return out;
}
prepared_ai_upload prepare_refinement(const project& p, uint32_t item, uint32_t version, ai_task task, const std::string& instructions)
{
    const auto& l = item_of(p, item);
    prepared_ai_upload out;
    out.task = task;
    out.options = p.options;
    out.item = item;
    out.frame_width_mm = p.options.width_mm;
    out.frame_height_mm = p.options.height_mm;
    out.words.task = task;
    out.words.style = p.ai_style;
    out.words.notes = l.notes;
    out.words.instructions = instructions;
    // The original as a second reference, unless it is the picture being
    // sent already (a described scene's first drawing is its original).
    const auto add_original = [&](const raster& sent)
    {
        if (l.image.valid() && !(l.image.width == sent.width && l.image.height == sent.height && l.image.rgba == sent.rgba))
            out.images.push_back({"original.png", upload_png(l.image)});
    };
    if (task == ai_task::try_again)
    {
        // Same plan or prompt, a new drawing from the same input, as a sibling.
        const auto* v = version ? find_version(l, version) : nullptr;
        if (!v)
            throw std::runtime_error("Try again needs an AI result.");
        out.parent = v->parent;
        out.resend = v->prompt;
        out.prompt_files = v->prompt_files;
        out.palette = v->palette;
        out.run = v->run;
        out.round = v->round + 1;
        out.words.style = v->style;
        out.words.notes = v->notes;
        out.words.instructions = v->instructions;
        out.plan = v->plan;
        const auto& input = version_pixels(l, v->parent);
        out.images.push_back({v->parent ? std::format("version-{}.png", v->parent) : std::string("composition.png"), upload_png(input)});
        if (v->parent)
            add_original(input);
        out.width = input.width;
        out.height = input.height;
    }
    else
    {
        // Stateless refinement: the version itself, the original as a second
        // reference, earlier rounds summarised, and what validation found.
        out.parent = version;
        const auto* v = version ? find_version(l, version) : nullptr;
        out.run = v ? v->run : new_run_id();
        out.round = v ? v->round + 1 : 1;
        const auto& input = version_pixels(l, version);
        out.images.push_back({version ? std::format("version-{}.png", version) : std::string("original.png"), upload_png(input)});
        if (version)
            add_original(input);
        out.width = input.width;
        out.height = input.height;
        out.words.done = joined(thread_requests(l, version));
        if (v)
            out.words.issues = v->findings;
    }
    assemble(out);
    return out;
}
banding request_bands(const prepared_ai_upload& u)
{
    const auto x = u.endpoint.size.find('x');
    if (u.images.empty() || x == std::string::npos)
        return {};
    return bands_for(u.width, u.height, std::atoi(u.endpoint.size.c_str()), std::atoi(u.endpoint.size.c_str() + x + 1));
}
namespace
{
void assemble_words(prepared_ai_upload&);
}
void leave_out_original(prepared_ai_upload& u)
{
    if (u.images.size() > 1)
        u.images.erase(std::remove_if(u.images.begin() + 1, u.images.end(), [](const ai_image& i) { return i.filename == "original.png"; }), u.images.end());
    assemble(u);
}
void assemble(prepared_ai_upload& u)
{
    u.words.original = u.images.size() > 1 && u.images[1].filename == "original.png";
    const auto bands = request_bands(u);
    if (bands.needed())
        u.words.width = bands.w, u.words.height = bands.h;  // the picture's part of the canvas
    assemble_words(u);
    constexpr std::string_view told = "The plain grey bands";
    if (bands.needed() && !u.prompt.contains(told))
        u.prompt += std::format("\n{} at the {} are not part of the picture; they only fill the canvas. Return the same canvas, {} × {} pixels, with the "
                                "same plain grey bands in the same places, and draw the whole picture, its border included, between them. Don't zoom in, "
                                "move or crop it, and draw nothing on the bands.",
                                told, bands.w != bands.width ? "left and right" : "top and bottom", bands.width, bands.height);
}
namespace
{
void assemble_words(prepared_ai_upload& u)
{
    if (!u.resend.empty())
    {
        u.prompt = u.resend;
        return;
    }
    if (!u.plan.empty())
    {
        const auto plan = validate_director_plan(u.plan, 32);
        const auto a = assemble_prompt(prompts(), u.options, u.words, &plan);
        std::string change;
        if (u.task != ai_task::reimagine && u.parent && u.words.instructions.find_first_not_of(" \t\r\n") != std::string::npos)
        {
            change = "Change the first attached image, the drawing made from these directions, and keep the rest of it as it is: " + u.words.instructions;
            if (!u.refine_marks.empty())
                change += "\nWhere to look: " + u.refine_marks + ".";
            change += "\n\n";
        }
        u.prompt = change + a.text;
        u.prompt_files = a.files;
        u.palette = a.palette;
        return;
    }
    const auto a = assemble_prompt(prompts(), u.options, u.words);
    u.prompt = a.text;
    u.prompt_files = a.files;
    u.palette = a.palette;
}
}  // namespace
void set_ai_instructions(prepared_ai_upload& u, const std::string& text)
{
    u.words.instructions = text;
    assemble(u);
}
void choose_ai_account(prepared_ai_upload& u, const ai_account& a)
{
    u.endpoint = account_image_endpoint(a, u.frame_width_mm, u.frame_height_mm);
    u.account_id = a.id;
    u.account_name = a.name;
    if (u.task != ai_task::reimagine && supports_input_fidelity(u.endpoint))
        u.endpoint.input_fidelity = "high";
    if (const auto x = u.endpoint.size.find('x'); x != std::string::npos)
    {
        u.words.width = std::atoi(u.endpoint.size.c_str());
        u.words.height = std::atoi(u.endpoint.size.c_str() + x + 1);
    }
    assemble(u);
}
// What the sheets are made from: the settings, and each image's version,
// visibility and placement (an item's versions never change once made), and
// its pixels' fingerprint: copies of a project share the cache, and a copy
// worked on apart (a refinement's) makes versions with the same ids as
// another's.
struct sheet_inputs
{
    transform_options options;
    struct item
    {
        uint32_t id, version;
        uint64_t pixels;
        bool visible;
        image_transform transform;
        bool operator==(const item&) const = default;
    };
    std::vector<item> items;
    bool operator==(const sheet_inputs&) const = default;
};
struct sheet_cache
{
    std::mutex lock;
    std::vector<std::pair<sheet_inputs, std::shared_ptr<const sheet_result>>> made;  // most recent last
};
namespace
{
sheet_result cached_sheets(project& p)
{
    sheet_inputs in{p.options, {}};
    for (const auto& l : p.layers)
    {
        const auto& r = current_pixels(l);
        uint64_t h = 1469598103934665603ull ^ (uint64_t(r.width) << 32 | uint32_t(r.height));
        size_t i = 0;
        for (uint64_t word; i + 8 <= r.rgba.size(); i += 8)
        {
            std::memcpy(&word, r.rgba.data() + i, 8);
            h = (h ^ word) * 1099511628211ull;
        }
        for (; i < r.rgba.size(); ++i)
            h = (h ^ r.rgba[i]) * 1099511628211ull;
        in.items.push_back({l.id, l.version, h, l.visible, l.transform});
    }
    if (!p.sheets_made)
        p.sheets_made = std::make_shared<sheet_cache>();
    auto& cache = *p.sheets_made;
    {
        std::scoped_lock hold(cache.lock);
        const auto it = std::ranges::find(cache.made, in, &decltype(cache.made)::value_type::first);
        if (it != cache.made.end())
        {
            auto found = *it;
            cache.made.erase(it);
            cache.made.push_back(found);
            return *found.second;
        }
    }
    auto built = std::make_shared<const sheet_result>(make_sheets(p.layers, p.options));
    std::scoped_lock hold(cache.lock);
    cache.made.emplace_back(std::move(in), built);
    if (cache.made.size() > 12)
        cache.made.erase(cache.made.begin());
    return *built;
}
}  // namespace
validation rebuild_sheets(project& p)
{
    auto built = cached_sheets(p);
    p.cuts = std::move(built.layers);
    p.split_method = built.method;
    p.selected_cut = std::clamp(p.selected_cut, 0, std::max(0, int(p.cuts.size()) - 1));
    p.stale = false;
    p.dirty = true;
    auto v = validate_sheets(p.cuts, p.options, built.removed);
    v.tones_found = built.tones_found;
    v.tones_wanted = built.tones_found ? (built.tones_wanted ? built.tones_wanted : p.options.layers) : 0;
    return v;
}
namespace
{
// Keeps the usage figures Offcut can read from the provider's JSON.
void read_usage(item_version::role_usage& u, const std::string& json)
{
    const auto number = [&](std::string_view key) -> uint64_t
    {
        const auto at = json.find("\"" + std::string(key) + "\"");
        if (at == std::string::npos)
            return 0;
        const auto colon = json.find(':', at);
        return colon == std::string::npos ? 0 : std::strtoull(json.c_str() + colon + 1, nullptr, 10);
    };
    u.input_tokens = number("input_tokens");
    u.output_tokens = number("output_tokens");
}
}  // namespace
ai_image upload_image(std::string name, const raster& r)
{
    return {std::move(name), upload_png(r)};
}
int apply_ai_result(project& p, const prepared_ai_upload& u, const ai_result& r)
{
    int index = -1;
    if ((u.task == ai_task::reimagine || u.task == ai_task::describe_scene) && !u.item)
    {
        // A new item over its sources, which are hidden, not deleted.
        layer item;
        int n = 1;
        for (const auto& l : p.layers)
            n += l.type == layer_type::ai_illustration;
        item.name = u.task == ai_task::describe_scene ? "Described scene" : n == 1 ? "AI illustration" : std::format("AI illustration {}", n);
        item.type = layer_type::ai_illustration;
        item.image = u.composition;
        item.notes = u.words.notes;
        for (auto it = p.layers.rbegin(); it != p.layers.rend(); ++it)
            if (it->visible && !item.derived_from)
                item.derived_from = it->id;
        for (auto& l : p.layers)
            l.visible = false;
        // It fills the frame, at whatever resolution it was kept.
        item.transform.mm_per_pixel = p.options.width_mm / std::max(1, item.image.width);
        item.transform.x_mm = item.image.width * item.transform.mm_per_pixel / 2;
        item.transform.y_mm = item.image.height * item.transform.mm_per_pixel / 2;
        item.transform.crop = full_crop(item.image);
        p.layers.push_back(std::move(item));
        p.assign_layer_ids();
        index = int(p.layers.size()) - 1;
    }
    else
    {
        index = p.find_layer(u.item);
        if (index < 0)
            throw std::runtime_error("The item this result belongs to was removed.");
    }
    auto& l = p.layers[size_t(index)];
    item_version v;
    v.parent = u.parent;
    v.image = r.image;
    v.prompt = u.prompt;
    v.task = std::string(ai_task_name(u.task));
    v.instructions = u.words.instructions;
    v.style = u.words.style;
    v.notes = u.words.notes;
    v.prompt_files = u.prompt_files;
    v.palette = u.palette;
    v.account = u.account_id;
    v.provider = u.account_name;
    v.model = u.endpoint.model;
    v.created = now_iso();
    v.seconds = r.seconds;
    v.usage = r.usage;
    v.request = utf8(r.folder);
    v.run = u.run;
    v.round = u.round;
    v.plan = u.plan;
    v.illustrator.seconds = r.seconds;
    read_usage(v.illustrator, r.usage);
    const auto id = add_version(l, std::move(v));
    const auto found = rebuild_sheets(p);
    auto* added = find_version(p.layers[size_t(index)], id);
    added->issues = found.count();
    added->findings = describe_findings(found, p.options);
    added->score = found.score(p.options);
    added->measurements = measurements_json(found, p.options);
    p.selected_layer = index;
    p.step = work_step::layers;
    p.view = view_mode::assembled;
    p.activity = std::format("AI result {}: {}.", id, found.count() ? std::format("{} {} to review", found.count(), found.count() == 1 ? "issue" : "issues")
                                                                       : std::string("no issues found"));
    return index;
}
}  // namespace offcut
