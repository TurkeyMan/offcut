#ifdef OFFCUT_HAS_DEPTH
#include <cmath>
#include <format>
#include "composition.h"
#include "depth.h"
#include "export.h"
#include "image_io.h"
#endif
#include <cstdio>
#include <cstdlib>
#include "app.h"
#include "director_cli.h"
#include "settings.h"
#include "smoke.h"
#include "window.h"
int main(int argc, char** argv)
{
    auto ui = rap::ui::load(argc, argv);
    if (!ui)
    {
        std::fprintf(stderr, "offcut: %s\n", ui.error().c_str());
        return 1;
    }
    if (const int result = offcut::director_command(argc, argv); result >= 0)
        return result;
    // offcut --colours <image>: the drawing's colours as the composition
    // planner is given them (with how near each is, when depth is here).
    if (argc == 3 && std::string_view(argv[1]) == "--colours")
    {
        try
        {
            const auto picture = offcut::read_image(offcut::from_utf8(argv[2])).image;
            std::optional<offcut::depth_field> depth;
#ifdef OFFCUT_HAS_DEPTH
            depth = offcut::estimate_depth(picture);
#endif
            std::printf("%s\n", offcut::drawing_colours_json(offcut::drawing_colours(picture, depth ? &*depth : nullptr)).c_str());
            return 0;
        }
        catch (const std::exception& e)
        {
            std::fprintf(stderr, "offcut --colours: %s\n", e.what());
            return 1;
        }
    }
#ifdef OFFCUT_HAS_DEPTH
    // offcut --depth <image> <folder>: the depth estimate and its bands, as
    // pictures, to see what the split works from.
    if (argc == 4 && std::string_view(argv[1]) == "--depth")
    {
        try
        {
            const auto picture = offcut::read_image(offcut::from_utf8(argv[2])).image;
            const auto folder = offcut::from_utf8(argv[3]);
            std::filesystem::create_directories(folder);
            const auto d = offcut::estimate_depth(picture);
            if (!d)
                throw std::runtime_error("No depth estimate.");
            offcut::raster grey{d->width, d->height, std::vector<uint8_t>(size_t(d->width) * d->height * 4, 255)};
            for (size_t i = 0; i < d->nearness.size(); ++i)
                std::fill_n(grey.rgba.begin() + i * 4, 3, uint8_t(std::lround(d->nearness[i] * 255)));
            offcut::write_png(grey, folder / "depth.png");
            const auto regions = offcut::find_depth_regions(picture, *d);
            for (int n : {3, 5, 7})
                for (float spread : {0.f, .5f, 1.f})
            {
                const auto map = offcut::band_depth_regions(regions, n, spread);
                offcut::raster bands{map.width, map.height, std::vector<uint8_t>(map.indices.size() * 4, 255)};
                for (size_t i = 0; i < map.indices.size(); ++i)
                    std::fill_n(bands.rgba.begin() + i * 4, 3, uint8_t(255 - map.indices[i] * 255 / std::max(1, n - 1)));
                offcut::write_png(bands, folder / std::format("bands-{}-{}.png", n, int(spread * 10)));
            }
            std::printf("Wrote depth.png and bands-3/5/7.png (white is near) to %s\n", argv[3]);
            return 0;
        }
        catch (const std::exception& e)
        {
            std::fprintf(stderr, "offcut --depth: %s\n", e.what());
            return 1;
        }
    }
    offcut::install_depth_estimator();  // the local split by depth
#endif
    offcut::application app(**ui);
    offcut::apply_saved_appearance(**ui);
    // offcut --ai-live <entry|default> <image> <out> [instructions]: one real
    // provider request (uploads the image; billed to that entry's key).
    if ((argc == 5 || argc == 6) && std::string_view(argv[1]) == "--ai-live")
    {
        try
        {
            auto run = offcut::ai_live_run(app, argv[2], offcut::from_utf8(argv[3]), offcut::from_utf8(argv[4]), argc == 6 ? argv[5] : "");
            return (*ui)->run();
        }
        catch (const std::exception& e)
        {
            std::fprintf(stderr, "%s\n", e.what());
            return 1;
        }
    }
    if (argc == 5 && std::string_view(argv[1]) == "--ai-smoke-test")
    {
        try
        {
            auto smoke = offcut::ai_smoke_test(app, argv[2], offcut::from_utf8(argv[3]), offcut::from_utf8(argv[4]));
            return (*ui)->run();
        }
        catch (const std::exception& e)
        {
            std::fprintf(stderr, "%s\n", e.what());
            return 1;
        }
    }
    // offcut --scene arrange|sheets out.png [images...]: a screenshot of that state.
    if (argc >= 4 && std::string_view(argv[1]) == "--scene")
    {
        try
        {
            std::vector<std::filesystem::path> images;
            for (int i = 4; i < argc; ++i)
                images.push_back(offcut::from_utf8(argv[i]));
            auto scene = offcut::scene_snapshot(app, argv[2], std::move(images), offcut::from_utf8(argv[3]));
            return (*ui)->run();
        }
        catch (const std::exception& e)
        {
            std::fprintf(stderr, "%s\n", e.what());
            return 1;
        }
    }
    if (argc == 4 && std::string_view(argv[1]) == "--smoke-test")
    {
        try
        {
            auto smoke = offcut::smoke_test(app, offcut::from_utf8(argv[2]), offcut::from_utf8(argv[3]));
            return (*ui)->run();
        }
        catch (const std::exception& e)
        {
            std::fprintf(stderr, "%s\n", e.what());
            return 1;
        }
    }
    std::vector<std::string> paths;
    for (int i = 1; i < argc; ++i)
        paths.emplace_back(argv[i]);
    // A project file (.offcut) opens as the project; images start a new one.
    const bool project_file = paths.size() == 1 && paths.front().ends_with(".offcut");
    auto& window = project_file ? app.open(std::make_shared<offcut::project>(offcut::load_project(offcut::from_utf8(paths.front())))) : app.open();
    auto* opened = &window;
    if (!project_file && !paths.empty())
        window.load_paths(std::move(paths), true);
    rap::subscription snapshot;
    // OFFCUT_SETTINGS_PAGE=general|ai-providers opens Settings at that
    // page; with OFFCUT_SNAPSHOT, that page is captured instead of the main
    // window, after its checks have had a few seconds.
    const std::string_view page = std::getenv("OFFCUT_SETTINGS_PAGE") ? std::getenv("OFFCUT_SETTINGS_PAGE") : "";
    const auto settings_page = page == "ai-providers" ? offcut::settings_page::ai_providers : offcut::settings_page::general;
    rap::window* settings = nullptr;
    int ticks = 0;
    if (!page.empty() && !std::getenv("OFFCUT_SNAPSHOT"))
        (*ui)->post([&] { offcut::show_settings(**ui, &window.native(), settings_page); });
    if (const char* path = std::getenv("OFFCUT_SNAPSHOT"))
        snapshot = (*ui)->timer(500, true,
                                [&, path = std::string(path)]
                                {
                                    if (window.busy())
                                        return;
                                    window.native().show();
                                    if (!page.empty() && !settings)
                                    {
                                        settings = offcut::show_settings(**ui, &window.native(), settings_page);
                                        return;
                                    }
                                    if (settings && ++ticks < 6)
                                        return;
                                    // OFFCUT_STAGE=layers: the snapshot shows that stage.
                                    if (const char* stage = std::getenv("OFFCUT_STAGE"); stage && std::string_view(stage) == "layers" && ++ticks < 3)
                                    {
                                        opened->set_stage(offcut::work_step::layers);
                                        return;
                                    }
                                    (*ui)->save_snapshot(settings ? *settings : opened->native(), path);
                                    (*ui)->quit();
                                });
    return (*ui)->run();
}
