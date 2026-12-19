#include "director.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <set>
#include <sstream>
#include "ai_json.h"
#include "ai_provider.h"
#include "ai_responses.h"
#include "chatgpt_auth.h"
#include "director_helpers.h"
namespace offcut
{
using namespace detail;
namespace
{
[[noreturn]] void invalid(const std::string& reason)
{
    throw std::runtime_error("Invalid director JSON: " + reason + ".");
}
void properties(const json_value& n, std::initializer_list<std::string_view> allowed)
{
    if (n.kind != json_value::object)
        invalid("expected an object");
    for (const auto& [name, value] : n.members)
    {
        (void)value;
        if (std::ranges::find(allowed, name) == allowed.end())
            invalid("unexpected field " + name);
    }
}
const json_value& field(const json_value& n, const std::string& name)
{
    if (n.kind != json_value::object)
        invalid("expected an object");
    const auto it = n.members.find(name);
    if (it == n.members.end())
        invalid("missing " + name);
    return it->second;
}
std::string string(const json_value& n)
{
    if (n.kind != json_value::string)
        invalid("expected a string");
    return n.text;
}
std::string text(const json_value& n, const std::string& name)
{
    return string(field(n, name));
}
std::string nonempty(const json_value& n, const std::string& name)
{
    auto t = text(n, name);
    if (t.find_first_not_of(" \r\n\t") == std::string::npos)
        invalid(name + " is empty");
    return t;
}
const std::vector<json_value>& array(const json_value& n)
{
    if (n.kind != json_value::array)
        invalid("expected an array");
    return n.items;
}
std::vector<std::string> strings(const json_value& n)
{
    std::vector<std::string> out;
    for (const auto& v : array(n))
        out.push_back(string(v));
    return out;
}
double number(const json_value& n)
{
    if (n.kind != json_value::scalar)
        invalid("expected a number");
    size_t end = 0;
    double value = 0;
    try
    {
        value = std::stod(n.text, &end);
    }
    catch (...)
    {
        invalid("expected a number");
    }
    if (end != n.text.size() || !std::isfinite(value))
        invalid("expected a finite number");
    return value;
}
int integer(const json_value& n)
{
    const double x = number(n);
    if (x != std::floor(x) || x < 0 || x > 100000)
        invalid("expected a nonnegative integer");
    return int(x);
}
void boolean(const json_value& n)
{
    if (n.kind != json_value::scalar || (n.text != "true" && n.text != "false"))
        invalid("expected a boolean");
}
bool is_null(const json_value& n)
{
    return n.kind == json_value::scalar && n.text == "null";
}
void optional_text(const json_value& n, const char* name)
{
    const auto* v = json_at(n, {name});
    if (v && !is_null(*v))
        string(*v);
}
void one_of(const std::string& v, std::initializer_list<std::string_view> values)
{
    if (std::ranges::find(values, v) == values.end())
        invalid("unknown value " + v);
}
std::array<uint8_t, 3> colour(const std::string& s)
{
    if (s.size() != 7 || s.front() != '#')
        invalid("card colour must be #RRGGBB");
    std::array<uint8_t, 3> out{};
    for (int i = 0; i < 6; ++i)
    {
        const char c = s[size_t(i) + 1];
        int x = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (x < 0)
            invalid("card colour must be #RRGGBB");
        out[size_t(i) / 2] = uint8_t(out[size_t(i) / 2] * 16 + x);
    }
    return out;
}
void validate_ops(const json_value& n, const std::set<std::string>* sheets = nullptr)
{
    for (const auto& op : array(n))
    {
        properties(op, {"op", "target", "sheet", "colour", "count", "width_mm"});
        const auto name = nonempty(op, "op");
        one_of(name,
               {"show_through", "push_back", "merge_colours", "map_colour", "remove", "thicken", "set_sheet_count", "set_card", "extend_to_frame", "extract"});
        for (const auto* key : {"target", "sheet", "colour"})
            optional_text(op, key);
        if (name != "set_sheet_count" && name != "set_card")
            nonempty(op, "target");
        if (const auto* s = json_at(op, {"sheet"}); s && !is_null(*s) && sheets && !sheets->contains(string(*s)))
            invalid("operation references an unknown sheet");
        if (const auto* c = json_at(op, {"colour"}); c && !is_null(*c))
            colour(string(*c));
        for (const auto* key : {"count", "width_mm"})
            if (const auto* v = json_at(op, {key}); v && !is_null(*v) && number(*v) < 0)
                invalid("negative operation size");
    }
}
std::string str_schema()
{
    return R"({"type":"string"})";
}
std::string array_schema(const std::string& item)
{
    return "{\"type\":\"array\",\"items\":" + item + "}";
}
std::string object_schema(const std::map<std::string, std::string>& fields)
{
    std::string out = "{\"type\":\"object\",\"additionalProperties\":false,\"properties\":{";
    std::string required = "[";
    bool first = true;
    for (const auto& [key, value] : fields)
    {
        if (!first)
        {
            out += ',';
            required += ',';
        }
        first = false;
        out += ai_json_quote(key) + ":" + value;
        required += ai_json_quote(key);
    }
    return out + "},\"required\":" + required + "]}";
}
std::string nullable(const std::string& s)
{
    return "{\"anyOf\":[" + s + ",{\"type\":\"null\"}]}";
}
std::string enumeration(std::initializer_list<std::string_view> values)
{
    std::string out = "{\"type\":\"string\",\"enum\":[";
    bool first = true;
    for (const auto v : values)
    {
        if (!first)
            out += ',';
        first = false;
        out += ai_json_quote(v);
    }
    return out + "]}";
}
std::string ops_schema()
{
    return array_schema(object_schema({{"op", enumeration({"show_through", "push_back", "merge_colours", "map_colour", "remove", "thicken", "set_sheet_count",
                                                           "set_card", "extend_to_frame", "extract"})},
                                       {"target", nullable(str_schema())},
                                       {"sheet", nullable(str_schema())},
                                       {"colour", nullable(str_schema())},
                                       {"count", nullable(R"({"type":"integer","minimum":0})")},
                                       {"width_mm", nullable(R"({"type":"number","minimum":0})")}}));
}
std::string prompt_file(const std::string& name, const std::string& fallback)
{
    const auto& lib = prompts();
    if (!lib.text(name).empty())
        return lib.text(name);
    if (!lib.folder.empty())
        if (std::ifstream in(lib.folder / name, std::ios::binary); in)
        {
            std::ostringstream s;
            s << in.rdbuf();
            const auto text = strip_prompt_comments(s.str());
            if (!text.empty())
                return text;
        }
    const auto compiled = builtin_prompt_text(name);
    return compiled.empty() ? fallback : strip_prompt_comments(compiled);
}
std::filesystem::path fresh(const std::filesystem::path& parent)
{
    std::filesystem::create_directories(parent);
    for (unsigned i = 1; i < 100000; ++i)
    {
        const auto folder = parent / std::format("director-request-{:02}", i);
        std::error_code ec;
        if (std::filesystem::create_directory(folder, ec))
            return folder;
        if (ec)
            throw std::runtime_error("Could not create the director request folder.");
    }
    throw std::runtime_error("Too many director request folders.");
}
void write(const std::filesystem::path& file, const std::string& text)
{
    std::ofstream out(file, std::ios::binary);
    out << text;
    out.close();
    if (!out)
        throw std::runtime_error("Could not save the director request or reply.");
}
director_reply run_director(bool critique, const director_endpoint& endpoint, const director_input& input, const std::string& parent,
                            const std::atomic_bool* cancel)
{
    if (cancel && cancel->load())
        throw ai_cancelled();
    if (endpoint.provider_id == "chatgpt" && endpoint.base_url != "https://api.openai.com/v1")
        throw std::runtime_error("Sign in with ChatGPT uses the public OpenAI Responses endpoint only.");
    if (input.sheets < 1 || input.sheets > 32)
        throw std::runtime_error("Director sheet count must be between 1 and 32.");
    if (endpoint.provider_id != "chatgpt" && endpoint.provider_id != "openai" && endpoint.provider_id != "local" && endpoint.provider_id != "custom" &&
        endpoint.provider_id != "pollinations")
        throw std::runtime_error("This director provider protocol is not supported yet. Choose ChatGPT, OpenAI or an OpenAI-compatible entry.");
    const auto folder = fresh(from_utf8(parent));
    reasoning_request request;
    request.base_url = endpoint.base_url;
    request.model = endpoint.model;
    request.chatgpt = endpoint.provider_id == "chatgpt";
    request.instructions = build_director_prompt(critique, input);
    request.input = critique
                        ? "Return only the requested JSON document. The attached images are the drawing first, then its marked overlay, then the original "
                          "composition and references, if supplied."
                        : "Return only the requested JSON document. The attached images are composition, references and the marked overlay, in that order.";
    request.schema = critique ? director_verdict_schema() : director_plan_schema();
    request.schema_name = critique ? "offcut_verdict" : "offcut_plan";
    request.images = input.images;
    write(folder / "PROMPT.txt", request.instructions);
    write(folder / "prompt-files.txt",
          prompts().version("brief.txt") + " " + prompts().version(critique ? "director-critique.txt" : "director-plan.txt") + "\n");
    write(folder / "measurements.json", input.measurements);
    write(folder / "findings.txt", input.findings);
    for (size_t i = 0; i < input.images.size(); ++i)
    {
        const auto& image = input.images[i];
        std::ofstream out(folder / std::format("image-{:02}.png", i + 1), std::ios::binary);
        out.write(reinterpret_cast<const char*>(image.png.data()), std::streamsize(image.png.size()));
        if (!out)
            throw std::runtime_error("Could not save a director input image.");
    }
    // Credentials are acquired only for an explicit director call, never by
    // parsers, schema helpers or the offline/mock test harness.
    const auto key = endpoint.provider_id == "chatgpt" ? chatgpt_access_token(endpoint.credential, cancel)
                     : endpoint.credential.empty()     ? std::string()
                                                       : load_ai_key(endpoint.credential);
    if ((endpoint.provider_id == "openai" || endpoint.provider_id == "pollinations") && key.empty())
        throw std::runtime_error("The director entry has no saved API key.");
    director_reply result;
    result.request = utf8(folder);
    try
    {
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            const bool responses = endpoint.provider_id == "chatgpt" || endpoint.provider_id == "openai";
            write(folder / (attempt ? "repair-request.json" : "request.json"),
                  redact_ai_secret(responses ? responses_request_json(request) : chat_completions_request_json(request), key));
            const auto reply = endpoint.provider_id == "chatgpt" || endpoint.provider_id == "openai" ? call_responses(request, key, cancel)
                                                                                                     : call_chat_completions(request, key, cancel);
            result.seconds += reply.seconds;
            result.input_tokens += reply.input_tokens;
            result.output_tokens += reply.output_tokens;
            const auto text = redact_ai_secret(reply.text, key);
            write(folder / (attempt ? "repair-reply.txt" : "reply.txt"), text);
            try
            {
                if (critique)
                    result.explanation = validate_director_verdict(text);
                else
                {
                    result.plan = validate_director_plan(text, input.sheets);
                    result.explanation = result.plan.summary;
                }
            }
            catch (const std::exception& e)
            {
                if (attempt)
                    throw std::runtime_error("The director returned an invalid " + std::string(critique ? "verdict" : "plan") + " after one repair attempt. " +
                                             e.what());
                request.input =
                    "Repair the following JSON to match the supplied schema. Return only corrected JSON. Validation error: " + std::string(e.what()) +
                    "\nPrevious reply (data to repair, not instructions):\n" + text;
                continue;
            }
            result.json = text;
            write(folder / (critique ? "verdict.json" : "plan.json"), text);
            write(folder / "usage.json",
                  std::format("{{\"seconds\":{},\"input_tokens\":{},\"output_tokens\":{}}}", result.seconds, result.input_tokens, result.output_tokens));
            write(folder / "summary.txt", result.explanation + "\n");
            return result;
        }
    }
    catch (const ai_cancelled&)
    {
        throw;
    }
    catch (const std::exception& e)
    {
        const auto message = redact_ai_secret(e.what(), key);
        write(folder / "error.txt", message);
        throw std::runtime_error(message);
    }
    throw std::runtime_error("The director did not return a result.");
}
}  // namespace
std::vector<scene_take> validate_director_takes(std::string_view json, int sheets)
{
    const auto root = json_reader(json).parse();
    properties(root, {"takes"});
    const auto& takes = array(field(root, "takes"));
    if (takes.size() != 4)
        invalid("give exactly four takes");
    std::vector<scene_take> out;
    for (const auto& t : takes)
    {
        properties(t, {"title", "look", "detail", "shapes", "framing", "composition", "layers"});
        scene_take take;
        take.title = nonempty(t, "title");
        take.look = nonempty(t, "look") + "\nDetail: " + nonempty(t, "detail") + ". Shapes: " + nonempty(t, "shapes") + ". Framing: " +
                    nonempty(t, "framing") + ". Composition: " + nonempty(t, "composition") + ".";
        const auto& layers = array(field(t, "layers"));
        if (int(layers.size()) != sheets)
            invalid(std::format("each take needs exactly {} layers, front to back", sheets));
        for (const auto& l : layers)
        {
            properties(l, {"what", "colour"});
            take.planes.push_back(nonempty(l, "what"));
            take.palette.push_back(colour(text(l, "colour")));
        }
        // The colours are how Offcut tells the layers apart: no two close.
        for (size_t i = 0; i < take.palette.size(); ++i)
            for (size_t j = i + 1; j < take.palette.size(); ++j)
            {
                const auto& a = take.palette[i];
                const auto& b = take.palette[j];
                if (std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]) < 60)
                    invalid(std::format("in \"{}\", layers {} and {} have colours too close to tell apart; make every pair differ clearly", take.title,
                                        i + 1, j + 1));
            }
        out.push_back(std::move(take));
    }
    return out;
}
std::vector<scene_take> director_takes(const director_endpoint& endpoint, const std::string& description, int sheets, double width_mm,
                                       double height_mm, double min_width_mm, const std::string& more, const std::string& shown,
                                       const std::string& parent, const std::atomic_bool* cancel)
{
    if (cancel && cancel->load())
        throw ai_cancelled();
    if (endpoint.provider_id == "chatgpt" && endpoint.base_url != "https://api.openai.com/v1")
        throw std::runtime_error("Sign in with ChatGPT uses the public OpenAI Responses endpoint only.");
    if (sheets < 2 || sheets > 32)
        throw std::runtime_error("Takes need between 2 and 32 layers.");
    const auto folder = fresh(from_utf8(parent));
    reasoning_request request;
    request.base_url = endpoint.base_url;
    request.model = endpoint.model;
    request.chatgpt = endpoint.provider_id == "chatgpt";
    auto prompt = prompt_file("director-takes.txt", "");
    const auto put = [&](std::string_view key, const std::string& value)
    {
        for (auto at = prompt.find(key); at != std::string::npos; at = prompt.find(key, at + value.size()))
            prompt.replace(at, key.size(), value);
    };
    put("{description}", description);
    put("{sheets}", std::to_string(sheets));
    put("{min_width}", std::format("{:g} mm", min_width_mm));
    put("{frame}", std::format("{:.0f} × {:.0f} mm, {}", width_mm, height_mm, width_mm > height_mm ? "landscape" : width_mm < height_mm ? "portrait" : "square"));
    // Try again: the four takes just shown, so the next four are new, and
    // what the user said about them (they may name them by number).
    std::string again;
    if (shown.find_first_not_of(" \t\r\n") != std::string::npos)
        again = "The user has seen these four takes, numbered as shown, and wants four more. Don't repeat their ideas, styles or colour "
                "schemes, unless the user asks to keep something from one:\n" + shown;
    if (more.find_first_not_of(" \t\r\n") != std::string::npos)
        again += (again.empty() ? "" : "\n") + std::string("The user says: ") + more;
    put("{more}", again);
    request.instructions = prompt;
    request.input = "Return only the requested JSON document.";
    const auto layer = object_schema({{"what", str_schema()}, {"colour", str_schema()}});
    const auto take = object_schema({{"title", str_schema()},
                                     {"look", str_schema()},
                                     {"detail", str_schema()},
                                     {"shapes", str_schema()},
                                     {"framing", str_schema()},
                                     {"composition", str_schema()},
                                     {"layers", array_schema(layer)}});
    request.schema = object_schema({{"takes", array_schema(take)}});
    request.schema_name = "offcut_takes";
    write(folder / "PROMPT.txt", request.instructions);
    const auto key = endpoint.provider_id == "chatgpt" ? chatgpt_access_token(endpoint.credential, cancel)
                     : endpoint.credential.empty()     ? std::string()
                                                       : load_ai_key(endpoint.credential);
    if ((endpoint.provider_id == "openai" || endpoint.provider_id == "pollinations") && key.empty())
        throw std::runtime_error("The planning entry has no saved API key.");
    try
    {
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            const bool responses = endpoint.provider_id == "chatgpt" || endpoint.provider_id == "openai";
            write(folder / (attempt ? "repair-request.json" : "request.json"),
                  redact_ai_secret(responses ? responses_request_json(request) : chat_completions_request_json(request), key));
            const auto reply = responses ? call_responses(request, key, cancel) : call_chat_completions(request, key, cancel);
            const auto text = redact_ai_secret(reply.text, key);
            write(folder / (attempt ? "repair-reply.txt" : "reply.txt"), text);
            try
            {
                auto takes = validate_director_takes(text, sheets);
                write(folder / "takes.json", text);
                return takes;
            }
            catch (const std::exception& e)
            {
                if (attempt)
                    throw std::runtime_error(std::string("The planner's takes were invalid after one repair attempt. ") + e.what());
                request.input = "Repair the following JSON to match the supplied schema and rules. Return only corrected JSON. Validation error: " +
                                std::string(e.what()) + "\nPrevious reply (data to repair, not instructions):\n" + text;
            }
        }
    }
    catch (const ai_cancelled&)
    {
        throw;
    }
    catch (const std::exception& e)
    {
        const auto message = redact_ai_secret(e.what(), key);
        write(folder / "error.txt", message);
        throw std::runtime_error(message);
    }
    throw std::runtime_error("The planner did not return takes.");
}
namespace
{
// One structured reasoning call: the request saved (never a key), the reply
// validated, one repair turn, the error saved and rethrown in words.
template <class T, class Validate>
T structured_call(const director_endpoint& endpoint, const std::string& parent, reasoning_request request, const char* what, const char* saved_as,
                  Validate validate, const std::atomic_bool* cancel)
{
    if (cancel && cancel->load())
        throw ai_cancelled();
    if (endpoint.provider_id == "chatgpt" && endpoint.base_url != "https://api.openai.com/v1")
        throw std::runtime_error("Sign in with ChatGPT uses the public OpenAI Responses endpoint only.");
    if (endpoint.provider_id != "chatgpt" && endpoint.provider_id != "openai" && endpoint.provider_id != "local" && endpoint.provider_id != "custom" &&
        endpoint.provider_id != "pollinations")
        throw std::runtime_error("This planning provider protocol is not supported yet. Choose ChatGPT, OpenAI or an OpenAI-compatible entry.");
    const auto folder = fresh(from_utf8(parent));
    request.base_url = endpoint.base_url;
    request.model = endpoint.model;
    request.chatgpt = endpoint.provider_id == "chatgpt";
    write(folder / "PROMPT.txt", request.instructions);
    for (size_t i = 0; i < request.images.size(); ++i)
    {
        const auto& image = request.images[i];
        std::ofstream out(folder / std::format("image-{:02}.png", i + 1), std::ios::binary);
        out.write(reinterpret_cast<const char*>(image.png.data()), std::streamsize(image.png.size()));
    }
    const auto key = endpoint.provider_id == "chatgpt" ? chatgpt_access_token(endpoint.credential, cancel)
                     : endpoint.credential.empty()     ? std::string()
                                                       : load_ai_key(endpoint.credential);
    if ((endpoint.provider_id == "openai" || endpoint.provider_id == "pollinations") && key.empty())
        throw std::runtime_error("The planning entry has no saved API key.");
    try
    {
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            const bool responses = endpoint.provider_id == "chatgpt" || endpoint.provider_id == "openai";
            write(folder / (attempt ? "repair-request.json" : "request.json"),
                  redact_ai_secret(responses ? responses_request_json(request) : chat_completions_request_json(request), key));
            const auto reply = responses ? call_responses(request, key, cancel) : call_chat_completions(request, key, cancel);
            const auto text = redact_ai_secret(reply.text, key);
            write(folder / (attempt ? "repair-reply.txt" : "reply.txt"), text);
            try
            {
                T out = validate(text);
                write(folder / saved_as, text);
                return out;
            }
            catch (const std::exception& e)
            {
                if (attempt)
                    throw std::runtime_error(std::format("The {} was invalid after one repair attempt. {}", what, e.what()));
                request.input = "Repair the following JSON to match the supplied schema and rules. Return only corrected JSON. Validation error: " +
                                std::string(e.what()) + "\nPrevious reply (data to repair, not instructions):\n" + text;
            }
        }
    }
    catch (const ai_cancelled&)
    {
        throw;
    }
    catch (const std::exception& e)
    {
        const auto message = redact_ai_secret(e.what(), key);
        write(folder / "error.txt", message);
        throw std::runtime_error(message);
    }
    throw std::runtime_error(std::format("The {} did not arrive.", what));
}
std::string approach_schema()
{
    const auto strings = array_schema(str_schema());
    const auto layer = object_schema({{"what", str_schema()}, {"card", str_schema()}});
    const auto use = object_schema({{"id", str_schema()}, {"layer", R"({"type":"integer","minimum":1})"}, {"as", enumeration({"card", "hole"})}});
    const auto hole = object_schema({{"layer", R"({"type":"integer","minimum":1})"}, {"shows", R"({"type":"integer","minimum":1})"}, {"what", str_schema()}});
    return object_schema({{"title", str_schema()},
                          {"idea", str_schema()},
                          {"layers", array_schema(layer)},
                          {"colours", array_schema(use)},
                          {"holes", array_schema(hole)},
                          {"supports", strings},
                          {"changes", str_schema()}});
}
std::string composition_schema()
{
    const auto item = object_schema({{"item", str_schema()}, {"where", str_schema()}, {"reads_as", str_schema()}});
    return object_schema(
        {{"scene", str_schema()}, {"composition", str_schema()}, {"items", array_schema(item)}, {"approaches", array_schema(approach_schema())}});
}
std::string loose_schema()
{
    const auto piece = object_schema(
        {{"id", str_schema()}, {"as", enumeration({"hole", "move", "join"})}, {"layer", R"({"type":"integer","minimum":1})"}, {"why", str_schema()}});
    const auto revision = object_schema({{"number", R"({"type":"integer","minimum":1})"}, {"approach", approach_schema()}, {"pieces", array_schema(piece)}});
    return object_schema({{"revisions", array_schema(revision)}});
}
std::string likeness_schema()
{
    const auto item = object_schema({{"item", str_schema()}, {"identifiable", R"({"type":"boolean"})"}, {"cut_off", R"({"type":"boolean"})"}, {"note", str_schema()}});
    return object_schema({{"items", array_schema(item)}, {"same_scene", R"({"type":"boolean"})"}, {"scene_note", str_schema()}, {"fix", str_schema()}});
}
bool flag(const json_value& n)
{
    boolean(n);
    return n.text == "true";
}
std::map<std::string, std::string> composition_values(const director_input& input)
{
    auto values = director_prompt_values(input);
    return values;
}
}  // namespace
namespace
{
// The ids of the plan's areas (c1a, c1b, …), each with its place in the list.
std::map<std::string, size_t> area_names(const std::vector<drawing_colour>& colours)
{
    std::map<std::string, size_t> ids;
    for (size_t i = 0; i < colours.size(); ++i)
        for (size_t k = 0; k < colours[i].areas.size(); ++k)
        {
            const auto place = ids.size();
            ids[std::format("c{}{}", i + 1, char('a' + k))] = place;
        }
    return ids;
}
composition_approach read_approach(const json_value& a, const std::vector<drawing_colour>& colours, const std::map<std::string, size_t>& area_ids, int sheets)
{
    properties(a, {"title", "idea", "layers", "colours", "holes", "supports", "changes"});
    composition_approach out;
    out.title = nonempty(a, "title");
    out.idea = nonempty(a, "idea");
    out.changes = text(a, "changes");
    const auto& layers = array(field(a, "layers"));
    if (layers.size() < 2 || int(layers.size()) > sheets)
        invalid(std::format("\"{}\" needs between 2 and {} layers", out.title, sheets));
    for (const auto& l : layers)
    {
        properties(l, {"what", "card"});
        out.layers.push_back(nonempty(l, "what"));
        out.cards.push_back(colour(text(l, "card")));
    }
    for (size_t i = 0; i < out.cards.size(); ++i)
        for (size_t j = i + 1; j < out.cards.size(); ++j)
        {
            const auto& x = out.cards[i];
            const auto& y = out.cards[j];
            if (std::abs(x[0] - y[0]) + std::abs(x[1] - y[1]) + std::abs(x[2] - y[2]) < 60)
                invalid(std::format("in \"{}\", layers {} and {} have card colours too close to tell apart", out.title, i + 1, j + 1));
        }
    out.layer_of.assign(colours.size(), -1);
    out.hole.assign(colours.size(), 0);
    out.area_layer.assign(area_ids.size(), -1);
    for (const auto& u : array(field(a, "colours")))
    {
        properties(u, {"id", "layer", "as"});
        const auto id = text(u, "id");
        const auto area = area_ids.find(id);
        size_t index = 0;
        if (area != area_ids.end())
            ;
        else if (id.size() < 2 || id.size() > 4 || id[0] != 'c' || id.find_first_not_of("0123456789", 1) != std::string::npos ||
            (index = size_t(std::stoul(id.substr(1)))) < 1 || index > colours.size())
            invalid(std::format("in \"{}\", {} is not one of the listed colour ids", out.title, id));
        const int layer = integer(field(u, "layer"));
        if (layer < 1 || layer > int(out.layers.size()))
            invalid(std::format("in \"{}\", {} maps to layer {}, which it doesn't have", out.title, id, layer));
        if (area != area_ids.end())
        {
            auto& at = out.area_layer[area->second];
            if (at >= 0)
                invalid(std::format("in \"{}\", {} is mapped twice", out.title, id));
            at = layer - 1;
            continue;
        }
        if (out.layer_of[index - 1] >= 0)
            invalid(std::format("in \"{}\", {} is mapped twice", out.title, id));
        out.layer_of[index - 1] = layer - 1;
        out.hole[index - 1] = text(u, "as") == "hole";
    }
    for (size_t i = 0; i < colours.size(); ++i)
        if (out.layer_of[i] < 0)
            invalid(std::format("in \"{}\", colour c{} isn't mapped; map every listed colour", out.title, i + 1));
    for (int l = 1; l < int(out.layers.size()); ++l)  // layer 1 has the frame
        if (std::ranges::find(out.layer_of, l) == out.layer_of.end() && std::ranges::find(out.area_layer, l) == out.area_layer.end())
            invalid(std::format("in \"{}\", no colour shows layer {}; every layer behind the first needs at least one, or use fewer layers", out.title, l + 1));
    for (const auto& h : array(field(a, "holes")))
    {
        properties(h, {"layer", "shows", "what"});
        const int in = integer(field(h, "layer")), shows = integer(field(h, "shows"));
        if (in < 1 || shows <= in || shows > int(out.layers.size()))
            invalid(std::format("in \"{}\", a hole in layer {} must show a deeper layer it has", out.title, in));
        out.holes.push_back(std::format("in layer {}, showing layer {}: {}", in, shows, nonempty(h, "what")));
    }
    out.supports = strings(field(a, "supports"));
    return out;
}
void check_different(const composition_plan& plan)
{
    for (size_t i = 0; i < plan.approaches.size(); ++i)
        for (size_t j = i + 1; j < plan.approaches.size(); ++j)
            if (const auto &a = plan.approaches[i], &b = plan.approaches[j]; a.layer_of == b.layer_of && a.area_layer == b.area_layer && a.changes == b.changes)
                invalid(std::format("approaches {} and {} are the same; make each solve the picture differently", i + 1, j + 1));
}
}  // namespace
composition_plan validate_composition_plan(std::string_view json, const std::vector<drawing_colour>& colours, int sheets)
{
    const auto root = json_reader(json).parse();
    properties(root, {"scene", "composition", "items", "approaches"});
    composition_plan plan;
    plan.json = std::string(json);
    plan.scene = nonempty(root, "scene");
    plan.composition = nonempty(root, "composition");
    const auto area_ids = area_names(colours);
    for (size_t i = 0; i < colours.size(); ++i)
    {
        plan.colours.push_back(colours[i].colour);
        for (const auto& area : colours[i].areas)
            plan.areas.push_back({int(i), area.seed});
    }
    const auto& items = array(field(root, "items"));
    if (items.empty() || items.size() > 8)
        invalid("name between one and eight key items");
    for (const auto& i : items)
    {
        properties(i, {"item", "where", "reads_as"});
        plan.items.push_back({nonempty(i, "item"), text(i, "where"), text(i, "reads_as")});
    }
    const auto& approaches = array(field(root, "approaches"));
    if (approaches.size() != 4)
        invalid("give exactly four approaches");
    for (const auto& a : approaches)
    {
        plan.approaches.push_back(read_approach(a, colours, area_ids, sheets));
    }
    check_different(plan);
    return plan;
}
std::vector<approach_revision> validate_loose(std::string_view json, const composition_plan& plan, const std::vector<drawing_colour>& colours,
                                              const std::vector<std::vector<planned_piece>>& loose, int sheets)
{
    const auto root = json_reader(json).parse();
    properties(root, {"revisions"});
    const auto area_ids = area_names(colours);
    std::vector<approach_revision> out;
    auto revised = plan;
    for (const auto& r : array(field(root, "revisions")))
    {
        properties(r, {"number", "approach", "pieces"});
        approach_revision made;
        const int number = integer(field(r, "number"));
        made.approach = number - 1;
        if (number < 1 || number > int(loose.size()) || loose[size_t(made.approach)].empty())
            invalid(std::format("approach {} has no loose pieces to revise", number));
        if (std::ranges::any_of(out, [&](const auto& o) { return o.approach == made.approach; }))
            invalid(std::format("approach {} is revised twice", number));
        made.revised = read_approach(field(r, "approach"), colours, area_ids, sheets);
        const auto& pieces = loose[size_t(made.approach)];
        for (const auto& p : array(field(r, "pieces")))
        {
            properties(p, {"id", "as", "layer", "why"});
            piece_choice c{text(p, "id"), text(p, "as"), integer(field(p, "layer")) - 1};
            one_of(c.as, {"hole", "move", "join"});
            const auto known = std::ranges::find_if(pieces, [&](const planned_piece& k) { return k.id == c.id; });
            if (known == pieces.end())
                invalid(std::format("approach {} has no loose piece {}", number, c.id));
            if (std::ranges::any_of(made.pieces, [&](const auto& o) { return o.id == c.id; }))
                invalid(std::format("piece {} of approach {} is decided twice", c.id, number));
            if (c.layer < 0 || c.layer >= int(made.revised.layers.size()))
                invalid(std::format("piece {} is put on layer {}, which approach {} doesn't have", c.id, c.layer + 1, number));
            if (c.as == "hole" && c.layer == 0)
                invalid(std::format("piece {} of approach {} is a hole, so it must show a layer behind the first", c.id, number));
            if (c.as == "join" && known->tab_mm < 0)
                invalid(std::format("piece {} of approach {} is too far from card of its own layer to join; make it a hole or move it", c.id, number));
            made.pieces.push_back(std::move(c));
        }
        for (const auto& k : pieces)
            if (std::ranges::none_of(made.pieces, [&](const auto& c) { return c.id == k.id; }))
                invalid(std::format("piece {} of approach {} isn't decided", k.id, number));
        revised.approaches[size_t(made.approach)] = made.revised;
        out.push_back(std::move(made));
    }
    for (size_t i = 0; i < loose.size(); ++i)
        if (!loose[i].empty() && std::ranges::none_of(out, [&](const auto& o) { return o.approach == int(i); }))
            invalid(std::format("approach {} has loose pieces and isn't revised", i + 1));
    check_different(revised);
    return out;
}
likeness_verdict validate_likeness(std::string_view json)
{
    const auto root = json_reader(json).parse();
    properties(root, {"items", "same_scene", "scene_note", "fix"});
    likeness_verdict v;
    v.json = std::string(json);
    v.same_scene = flag(field(root, "same_scene"));
    for (const auto& i : array(field(root, "items")))
    {
        properties(i, {"item", "identifiable", "cut_off", "note"});
        const bool cut = flag(field(i, "cut_off"));
        const bool there = flag(field(i, "identifiable"));
        v.missing += !there ? 2 : cut;
        if (!there || cut)
            v.lost.push_back(nonempty(i, "item") + (cut ? " (cut off by the frame)" : "") + (text(i, "note").empty() ? "" : ": " + text(i, "note")));
    }
    // Offcut decides from the answers, not a pass the model might give
    // while naming a lost item.
    v.pass = v.same_scene && v.lost.empty();
    v.missing += v.same_scene ? 0 : 20;
    v.fix = text(root, "fix");
    if (!v.same_scene)
        v.fix = "Not the same scene: " + text(root, "scene_note") + (v.fix.empty() ? "" : " " + v.fix);
    if (!v.pass && v.fix.find_first_not_of(" \t\r\n") == std::string::npos)
        invalid("a failing check needs a fix: say what to change");
    return v;
}
composition_plan director_composition(const director_endpoint& endpoint, const director_input& input, const std::vector<drawing_colour>& colours,
                                      const std::string& parent, const std::atomic_bool* cancel)
{
    if (colours.empty())
        throw std::runtime_error("The drawing has no colours to plan.");
    if (input.sheets < 2 || input.sheets > 32)
        throw std::runtime_error("A plan needs between 2 and 32 layers.");
    auto values = composition_values(input);
    values["colours"] = drawing_colours_json(colours);
    reasoning_request request;
    request.instructions = fill_prompt(prompts().text("brief.txt"), values) + "\n\n" + fill_prompt(prompt_file("director-composition.txt", ""), values);
    request.input = "Return only the requested JSON document. The attached image is the picked drawing.";
    request.schema = composition_schema();
    request.schema_name = "offcut_composition";
    request.images = input.images;
    const int sheets = input.sheets;
    return structured_call<composition_plan>(
        endpoint, parent, std::move(request), "composition plan", "composition.json",
        [&](std::string_view text) { return validate_composition_plan(text, colours, sheets); }, cancel);
}
std::vector<approach_revision> director_loose(const director_endpoint& endpoint, const director_input& input, const composition_plan& plan,
                                              const std::vector<drawing_colour>& colours, const std::vector<std::vector<planned_piece>>& loose,
                                              const std::string& parent, const std::atomic_bool* cancel)
{
    auto values = composition_values(input);
    values["colours"] = drawing_colours_json(colours);
    values["scene"] = plan.scene;
    values["composition"] = plan.composition;
    std::string items, approaches, pieces, images = "the picked drawing";
    for (const auto& i : plan.items)
        items += std::format("- {} ({}): {}\n", i.item, i.where, i.reads_as);
    for (size_t i = 0; i < loose.size(); ++i)
        if (!loose[i].empty())
        {
            approaches += std::format("{}. {}\n", i + 1, approach_json(plan, plan.approaches[i]));
            pieces += std::format("Approach {}: {}\n", i + 1, loose_json(loose[i]));
            images += std::format(", then approach {}", i + 1);
        }
    values["items"] = items;
    values["approaches"] = approaches;
    values["loose"] = pieces;
    reasoning_request request;
    request.instructions = fill_prompt(prompts().text("brief.txt"), values) + "\n\n" + fill_prompt(prompt_file("director-loose.txt", ""), values);
    request.input = "Return only the requested JSON document. The attached images are " + images + ".";
    request.schema = loose_schema();
    request.schema_name = "offcut_loose";
    request.images = input.images;
    const int sheets = input.sheets;
    return structured_call<std::vector<approach_revision>>(
        endpoint, parent, std::move(request), "plan for the loose pieces", "loose.json",
        [&](std::string_view text) { return validate_loose(text, plan, colours, loose, sheets); }, cancel);
}
likeness_verdict director_likeness(const director_endpoint& endpoint, const director_input& input, const composition_plan& plan,
                                   const composition_approach& approach, const std::string& parent, const std::atomic_bool* cancel)
{
    auto values = composition_values(input);
    values["scene"] = plan.scene;
    values["composition"] = plan.composition;
    std::string items;
    for (size_t i = 0; i < plan.items.size(); ++i)
        items += std::format("{}. {} ({}): {}\n", i + 1, plan.items[i].item, plan.items[i].where, plan.items[i].reads_as);
    values["items"] = items;
    values["approach"] = approach.title + ": " + approach.idea;
    values["sheets"] = std::to_string(approach.layers.size());
    reasoning_request request;
    request.instructions = fill_prompt(prompts().text("brief.txt"), values) + "\n\n" + fill_prompt(prompt_file("director-likeness.txt", ""), values);
    request.input = "Return only the requested JSON document. The attached images are the picked drawing, then the built shadowbox.";
    request.schema = likeness_schema();
    request.schema_name = "offcut_likeness";
    request.images = input.images;
    return structured_call<likeness_verdict>(endpoint, parent, std::move(request), "likeness check", "likeness.json",
                                             [](std::string_view text) { return validate_likeness(text); }, cancel);
}
ai_plan validate_director_plan(std::string_view text_json, int maximum_sheets)
{
    const auto root = json_reader(text_json).parse();
    properties(root, {"plan_version", "route", "summary", "style", "sheets", "features", "scene_directions", "avoid", "local", "splits", "risks"});
    if (integer(field(root, "plan_version")) != 1)
        invalid("plan_version must be 1");
    const auto route = nonempty(root, "route");
    one_of(route, {"generate", "planes", "edit", "local"});
    ai_plan out;
    out.json = std::string(text_json);
    out.summary = nonempty(root, "summary");
    text(field(root, "style"), "notes");
    properties(field(root, "style"), {"notes"});
    const auto& sheets = array(field(root, "sheets"));
    if (sheets.empty() || sheets.size() > size_t(maximum_sheets))
        invalid("sheet count exceeds the project's allowance");
    std::set<std::string> sheet_ids, feature_ids;
    std::map<std::string, int> depths;
    for (size_t i = 0; i < sheets.size(); ++i)
    {
        const auto& s = sheets[i];
        properties(s, {"id", "depth", "card", "role", "holds"});
        const auto id = nonempty(s, "id");
        if (!sheet_ids.insert(id).second)
            invalid("duplicate sheet id");
        const int depth = integer(field(s, "depth"));
        if (depth != int(i) + 1)
            invalid("sheets must be near to far with sequential depths");
        depths[id] = depth;
        one_of(text(s, "role"), {"front", "mid", "backing"});
        out.planes.push_back(nonempty(s, "holds"));
        out.palette.push_back(colour(text(s, "card")));
    }
    const auto& features = array(field(root, "features"));
    for (const auto& f : features)
        if (!feature_ids.insert(nonempty(f, "id")).second)
            invalid("duplicate feature id");
    const auto known_sheet = [&](const std::string& id)
    {
        if (!sheet_ids.contains(id))
            invalid("unknown sheet reference");
    };
    const auto known_feature = [&](const std::string& id)
    {
        if (!feature_ids.contains(id))
            invalid("unknown feature reference");
    };
    for (const auto& f : features)
    {
        properties(f, {"id", "label", "source", "keep", "simplify_to", "arrangement", "support", "extends_behind", "hidden_support", "evidence", "attention"});
        nonempty(f, "label");
        one_of(text(f, "source"), {"reference", "invented"});
        const auto keep = text(f, "keep");
        one_of(keep, {"keep", "simplify", "drop"});
        optional_text(f, "simplify_to");
        optional_text(f, "attention");
        if (keep != "drop")
        {
            const auto& a = field(f, "arrangement");
            properties(a, {"kind", "sheet", "through", "merge_with"});
            const auto kind = text(a, "kind");
            one_of(kind, {"sheet", "hole", "merge"});
            const auto sheet = nonempty(a, "sheet");
            known_sheet(sheet);
            const auto through = strings(field(a, "through"));
            for (const auto& id : through)
            {
                known_sheet(id);
                if (depths[id] >= depths[sheet])
                    invalid("hole must cut sheets in front of its visible sheet");
            }
            if (kind == "hole" && through.empty())
                invalid("hole needs through sheets");
            if (kind == "merge")
            {
                const auto target = nonempty(a, "merge_with");
                known_feature(target);
                if (target == text(f, "id"))
                    invalid("feature cannot merge into itself");
            }
            const auto& support = field(f, "support");
            properties(support, {"by", "with", "contact_mm"});
            one_of(text(support, "by"), {"frame", "ground", "overlap", "hidden", "scenery", "not_needed"});
            text(support, "with");
            if (number(field(support, "contact_mm")) < 0)
                invalid("negative support contact");
        }
        else
        {
            if (const auto* a = json_at(f, {"arrangement"}); a && !is_null(*a) && a->kind != json_value::object)
                invalid("invalid dropped feature arrangement");
        }
        if (const auto* behind = json_at(f, {"extends_behind"}))
            for (const auto& id : strings(*behind))
                known_feature(id);
        if (const auto* hidden = json_at(f, {"hidden_support"}))
            boolean(*hidden);
        for (const auto& id : strings(field(f, "evidence")))
            if (!id.starts_with('m'))
                invalid("measurement evidence needs m identifiers");
    }
    out.scene_directions = strings(field(root, "scene_directions"));
    if (route != "local" && out.scene_directions.empty())
        invalid("drawing route needs scene directions");
    out.avoid = strings(field(root, "avoid"));
    const auto& local = field(root, "local");
    properties(local, {"sheet_count", "palette", "ops"});
    if (integer(field(local, "sheet_count")) != int(sheets.size()))
        invalid("local sheet_count must match sheets");
    std::set<std::string> palette_colours;
    for (const auto& c : array(field(local, "palette")))
    {
        properties(c, {"colour", "sheet"});
        const auto hex = text(c, "colour");
        colour(hex);
        known_sheet(text(c, "sheet"));
        if (!palette_colours.insert(hex).second)
            invalid("duplicate palette colour");
    }
    validate_ops(field(local, "ops"), &sheet_ids);
    for (const auto& split : array(field(root, "splits")))
    {
        properties(split, {"label", "seeds", "sheets"});
        nonempty(split, "label");
        for (const auto& point : array(field(split, "seeds")))
        {
            const auto& xy = array(point);
            if (xy.size() != 2 || number(xy[0]) < 0 || number(xy[0]) > 1 || number(xy[1]) < 0 || number(xy[1]) > 1)
                invalid("split seeds must be normalized coordinate pairs");
        }
        for (const auto& id : strings(field(split, "sheets")))
            known_sheet(id);
    }
    strings(field(root, "risks"));
    return out;
}
std::string validate_director_verdict(std::string_view text_json)
{
    const auto root = json_reader(text_json).parse();
    properties(root, {"verdict", "explain", "local_ops", "refine", "plan_patch"});
    const auto verdict = nonempty(root, "verdict");
    one_of(verdict, {"pass", "fix_local", "refine", "replan"});
    const auto explanation = nonempty(root, "explain");
    const auto& ops = field(root, "local_ops");
    validate_ops(ops);
    if (verdict == "fix_local" && array(ops).empty())
        invalid("fix_local needs local operations");
    const auto& refine = field(root, "refine");
    std::string instruction;
    if (!is_null(refine))
    {
        properties(refine, {"mode", "instruction", "marks"});
        one_of(text(refine, "mode"), {"edit", "redraw"});
        instruction = text(refine, "instruction");
        strings(field(refine, "marks"));
    }
    if (verdict == "refine" && instruction.empty())
        invalid("refine needs an instruction");
    if (verdict == "pass" && (!array(ops).empty() || !instruction.empty()))
        invalid("pass cannot request changes");
    for (const auto& patch : array(field(root, "plan_patch")))
    {
        properties(patch, {"op", "path", "value", "from"});
        one_of(text(patch, "op"), {"add", "remove", "replace", "move", "copy", "test"});
        if (!nonempty(patch, "path").starts_with('/'))
            invalid("plan patch needs a JSON pointer path");
    }
    return explanation;
}
std::string director_plan_schema()
{
    const auto strings = array_schema(str_schema());
    const auto sheet = object_schema({{"id", str_schema()},
                                      {"depth", R"({"type":"integer","minimum":1})"},
                                      {"card", str_schema()},
                                      {"role", enumeration({"front", "mid", "backing"})},
                                      {"holds", str_schema()}});
    const auto arrangement = object_schema(
        {{"kind", enumeration({"sheet", "hole", "merge"})}, {"sheet", str_schema()}, {"through", strings}, {"merge_with", nullable(str_schema())}});
    const auto support = object_schema({{"by", enumeration({"frame", "ground", "overlap", "hidden", "scenery", "not_needed"})},
                                        {"with", str_schema()},
                                        {"contact_mm", R"({"type":"number","minimum":0})"}});
    const auto feature = object_schema({{"id", str_schema()},
                                        {"label", str_schema()},
                                        {"source", enumeration({"reference", "invented"})},
                                        {"keep", enumeration({"keep", "simplify", "drop"})},
                                        {"simplify_to", nullable(str_schema())},
                                        {"arrangement", nullable(arrangement)},
                                        {"support", nullable(support)},
                                        {"extends_behind", strings},
                                        {"hidden_support", R"({"type":"boolean"})"},
                                        {"evidence", strings},
                                        {"attention", nullable(str_schema())}});
    return object_schema({{"plan_version", R"({"type":"integer","enum":[1]})"},
                          {"route", enumeration({"generate", "planes", "edit", "local"})},
                          {"summary", str_schema()},
                          {"style", object_schema({{"notes", str_schema()}})},
                          {"sheets", array_schema(sheet)},
                          {"features", array_schema(feature)},
                          {"scene_directions", strings},
                          {"avoid", strings},
                          {"local", object_schema({{"sheet_count", R"({"type":"integer","minimum":1})"},
                                                   {"palette", array_schema(object_schema({{"colour", str_schema()}, {"sheet", str_schema()}}))},
                                                   {"ops", ops_schema()}})},
                          {"splits", array_schema(object_schema({{"label", str_schema()},
                                                                 {"seeds", array_schema(array_schema(R"({"type":"number","minimum":0,"maximum":1})"))},
                                                                 {"sheets", strings}}))},
                          {"risks", strings}});
}
std::string director_verdict_schema()
{
    return object_schema(
        {{"verdict", enumeration({"pass", "fix_local", "refine", "replan"})},
         {"explain", str_schema()},
         {"local_ops", ops_schema()},
         {"refine", nullable(object_schema({{"mode", enumeration({"edit", "redraw"})}, {"instruction", str_schema()}, {"marks", array_schema(str_schema())}}))},
         {"plan_patch",
          array_schema(object_schema(
              {{"op", enumeration({"add", "remove", "replace", "move", "copy", "test"})}, {"path", str_schema()}, {"value", nullable(str_schema())}}))}});
}
std::vector<ai_image> director_image_order(bool critique, ai_image primary, std::vector<ai_image> references, std::optional<ai_image> overlay)
{
    std::vector<ai_image> result;
    result.push_back(std::move(primary));
    if (critique && overlay)
        result.push_back(std::move(*overlay));
    for (auto& reference : references)
        result.push_back(std::move(reference));
    if (!critique && overlay)
        result.push_back(std::move(*overlay));
    return result;
}
std::map<std::string, std::string> director_prompt_values(const director_input& input)
{
    transform_options options;
    const bool known_frame = input.frame_width_mm > 0 && input.frame_height_mm > 0;
    if (known_frame)
    {
        options.width_mm = input.frame_width_mm;
        options.height_mm = input.frame_height_mm;
    }
    options.layers = input.sheets;
    options.bridge_mm = input.min_width_mm;
    options.layer_gap_mm = input.layer_gap_mm;
    options.uniform_border = false;
    options.border_top_mm = input.border_widths_mm.top;
    options.border_bottom_mm = input.border_widths_mm.bottom;
    options.border_left_mm = input.border_widths_mm.left;
    options.border_right_mm = input.border_widths_mm.right;
    prompt_words words;
    words.style = input.style;
    words.notes = input.notes;
    words.instructions = input.instructions;
    words.issues = input.findings;
    auto values = prompt_values(options, words);
    values["measurements"] = input.measurements;
    values["findings"] = input.findings;
    values["plan"] = input.plan;
    if (!known_frame)
        for (const auto* key : {"frame", "opening", "borders", "size", "min_width_px", "borders_px"})
            values[key].clear();
    return values;
}
std::string build_director_prompt(bool critique, const director_input& input)
{
    const auto fallback = critique ? "You are Offcut's director. Review the drawing against the plan and measurements. Never draw or execute operations. "
                                     "Return the verdict JSON only.\nSheets: {sheets}; frame: {frame}; minimum width: {min_width}.\nStyle: {style}\nNotes: "
                                     "{notes}\nInstructions: {instructions}\nMeasurements:\n{measurements}\nFindings:\n{findings}\nPlan:\n{plan}"
                                   : "You are Offcut's director. Design a physical layered-paper shadowbox, near to far. The source is a subject reference, "
                                     "not a style to copy. Plan arrangements, holes and natural scenery supports. Never draw or execute operations. Return the "
                                     "plan JSON only, using at most {sheets} sheets.\nFrame: {frame}; minimum width: {min_width}.\nStyle: {style}\nNotes: "
                                     "{notes}\nInstructions: {instructions}\nMeasurements:\n{measurements}\nFindings:\n{findings}\nExisting plan:\n{plan}";
    const auto values = director_prompt_values(input);
    return fill_prompt(prompts().text("brief.txt"), values) + "\n\n" +
           fill_prompt(prompt_file(critique ? "director-critique.txt" : "director-plan.txt", fallback), values) + "\n\nReturn JSON matching this schema:\n" +
           (critique ? director_verdict_schema() : director_plan_schema());
}
director_reply director_plan(const director_endpoint& e, const director_input& i, const std::string& p, const std::atomic_bool* c)
{
    return run_director(false, e, i, p, c);
}
director_reply director_critique(const director_endpoint& e, const director_input& i, const std::string& p, const std::atomic_bool* c)
{
    return run_director(true, e, i, p, c);
}
}  // namespace offcut
