// The AI loop's network half (docs/ux-design.md section 8): sending a
// prepared request and decoding the reply. Split from ai_workflow.cpp, which
// is in offcut_core for the tests, because decoding images needs Rapport.
#include <cmath>
#include <format>
#include <fstream>
#include <iomanip>
#include <sstream>
#include "ai_workflow.h"
#include "export.h"
#include "image_io.h"
namespace offcut
{
ai_result request_ai_image(const prepared_ai_upload& upload, const std::string& key, const std::filesystem::path& parent, const std::atomic_bool* cancel)
{
    if (cancel && cancel->load())
        throw ai_cancelled();
    validate_ai_endpoint(upload.endpoint);
    // The request exactly as uploaded, written only once sending is
    // authorised. No key enters these files.
    std::vector<std::pair<std::string, std::vector<uint8_t>>> files;
    // Pictures of the frame's shape (the input, the original, the marked
    // drawing, the options shown) get the bands; references go as they are.
    const auto bands = request_bands(upload);
    auto images = upload.images;
    if (bands.needed())
        for (auto& i : images)
        {
            const auto picture = decode_picture(i.png);
            if (std::abs(double(picture.width) / picture.height / (double(upload.width) / upload.height) - 1) <= .02)
                i.png = encode_png(add_bands(picture, bands));
        }
    for (const auto& i : images)
        files.emplace_back(i.filename, i.png);
    ai_result result;
    result.folder = write_ai_request(parent, upload.prompt, files);
    const auto reply = edit_ai_image(upload.endpoint, upload.prompt, images, key, cancel);
    if (cancel && cancel->load())
        throw ai_cancelled();
    const auto response = result.folder / ("response" + ai_image_extension(reply.png));
    {
        std::ofstream out(response, std::ios::binary);
        out.write(reinterpret_cast<const char*>(reply.png.data()), std::streamsize(reply.png.size()));
        out.close();
        if (!out)
            throw std::runtime_error("Could not save the generated image.");
    }
    result.image = trim_bands(read_image(response, 2048).image, bands);
    result.seconds = reply.seconds;
    result.usage = reply.usage_json;
    std::ostringstream metadata;
    metadata << "{\n  \"model\": " << ai_json_quote(redact_ai_secret(upload.endpoint.model, key))
             << ",\n  \"endpoint\": " << ai_json_quote(redact_ai_secret(upload.endpoint.base_url, key)) << ",\n  \"seconds\": " << std::fixed
             << std::setprecision(3) << reply.seconds << ",\n  \"usage\": " << reply.usage_json << "\n}\n";
    std::ofstream out(result.folder / "response.json", std::ios::binary);
    out << metadata.str();
    out.close();
    if (!out)
        throw std::runtime_error("Could not save AI response metadata.");
    return result;
}
std::vector<ai_result> request_ai_options(const prepared_ai_upload& upload, int count, const std::string& key, const std::filesystem::path& parent,
                                          const std::atomic_bool* cancel)
{
    if (cancel && cancel->load())
        throw ai_cancelled();
    validate_ai_endpoint(upload.endpoint);
    const auto folder = write_ai_request(parent, upload.prompt, {});
    const auto replies = generate_ai_images(upload.endpoint, upload.prompt, count, key, cancel);
    if (cancel && cancel->load())
        throw ai_cancelled();
    std::vector<ai_result> out;
    for (size_t i = 0; i < replies.size(); ++i)
    {
        const auto& reply = replies[i];
        const auto file = folder / std::format("response-{}{}", i + 1, ai_image_extension(reply.png));
        std::ofstream save(file, std::ios::binary);
        save.write(reinterpret_cast<const char*>(reply.png.data()), std::streamsize(reply.png.size()));
        save.close();
        if (!save)
            throw std::runtime_error("Could not save the generated image.");
        ai_result r;
        r.image = read_image(file, 2048).image;
        r.seconds = reply.seconds;
        r.usage = reply.usage_json;
        r.folder = folder;
        out.push_back(std::move(r));
    }
    std::ofstream meta(folder / "response.json", std::ios::binary);
    meta << "{\n  \"model\": " << ai_json_quote(redact_ai_secret(upload.endpoint.model, key)) << ",\n  \"images\": " << out.size()
         << ",\n  \"seconds\": " << std::fixed << std::setprecision(3) << (out.empty() ? 0. : out.front().seconds)
         << ",\n  \"usage\": " << (replies.empty() ? std::string("null") : replies.front().usage_json) << "\n}\n";
    return out;
}
std::filesystem::path run_ai_roundtrip(project& p, const prepared_ai_upload& upload, const std::string& key, const std::filesystem::path& parent,
                                       const std::atomic_bool* cancel)
{
    const auto result = request_ai_image(upload, key, parent, cancel);
    if (cancel && cancel->load())
        throw ai_cancelled();
    apply_ai_result(p, upload, result);
    p.activity += " Saved request and response to " + utf8(result.folder) + ".";
    return result.folder;
}
}  // namespace offcut
