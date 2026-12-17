#include "mod_settings.hpp"
#include <cassert>
#include <string>

static_assert(retro::effect_settings_poll_ms > 0 && retro::effect_settings_poll_ms <= 100);

int main()
{
    using hud::Mode;
    const char saved[] = "adapter_index = 0\n"
                         "mods_settings = {\n"
                         "\tDMF = {\n"
                         "\t\topen_dmf_options = [\n\t\t\t\"f4\"\n\t\t]\n"
                         "\t\toptions_menu_mod_scroll_offsets = {\n\t\t\tretro = 640\n\t\t}\n"
                         "\t}\n"
                         "\tretro = {\n"
                         "\t\teffect_cell = 12\n"
                         "\t\tfacet_scope = \"all\"\n"
                         "\t\tfacets = false\n"
                         "\t\tfire_cell = 6.0\n"
                         "\t\thud_mode = \"palette\"\n"
                         "\t\topacity_floor = 40.5\n"
                         "\t\tpalette_dither = false\n"
                         "\t\tpixel_effects = true\n"
                         "\t\tpixel_textures = true\n"
                         "\t\ttransparency_grid = 75\n"
                         "\t\twater_cell = 2\n"
                         "\t}\n"
                         "\tscoreboard = {\n\t\trows = [\n\t\t\t{\n\t\t\t\tname = \"retro\"\n\t\t\t}\n\t\t]\n\t}\n"
                         "}\n"
                         "render_settings = {\n\tlod_object_multiplier = 0.5\n}\n";
    retro::ModSettings settings;
    assert(retro::read_mod_settings(saved, settings));
    assert(settings.found);
    assert(settings.facets == false && settings.effects == true && settings.dither == false);
    assert(settings.pixel_textures == true);
    assert(settings.facet_everything == true);
    assert(settings.fire_cell == 6u && settings.effect_cell == 12u && settings.water_cell == 2u);
    assert(settings.opacity_floor == 41u);
    assert(settings.transparency_grid == 75u);
    assert(settings.hud == Mode::palette);

    const std::string full(saved);
    for (size_t cut = 1; cut < full.size(); ++cut) {
        const auto prefix = full.substr(0, cut);
        retro::ModSettings partial;
        const bool complete = retro::read_mod_settings(prefix, partial);
        if (complete && partial.found)
            assert(partial.water_cell == 2u && partial.fire_cell == 6u && partial.hud == Mode::palette);
        if (!complete)
            assert(!partial.found && !partial.fire_cell);
    }

    const char rewritten[] = "mods_settings = {\n"
                             "\tDMF = {\n\t\toptions_menu_collapsed_mods = {\n\t\t\tretro = 0\n\t\t}\n\t}\n"
                             "\tretro = {\n"
                             "\t\teffect_cell = 2\n"
                             "\t\tfacet_scope = \"all\"\n"
                             "\t\tfacets = true\n"
                             "\t\tfire_cell = 2\n"
                             "\t\thud_mode = \"clean\"\n"
                             "\t\topacity_floor = 0\n"
                             "\t\tpalette_dither = true\n"
                             "\t\tpixel_effects = true\n"
                             "\t\tpixel_textures = false\n"
                             "\t\ttransparency_grid = 0\n"
                             "\t\twater_cell = 2\n"
                             "\t}\n"
                             "}\n";
    assert(retro::read_mod_settings(rewritten, settings) && settings.found);
    assert(settings.fire_cell == 2u && settings.effect_cell == 2u && settings.water_cell == 2u);
    assert(settings.opacity_floor == 0u && settings.hud == Mode::clean && settings.facet_everything == true);
    assert(settings.pixel_textures == false && settings.facets == true);
    assert(settings.transparency_grid == 0u);
    assert(retro::read_mod_settings("mods_settings = { retro = { facets = true } }", settings));
    assert(settings.found && !settings.pixel_textures && !settings.transparency_grid);
    assert(retro::read_mod_settings("mods_settings = { retro = { pixel_textures = \"true\" } }", settings));
    assert(!settings.pixel_textures);

    assert(retro::read_mod_settings("render_settings = {\n\tdlss = 2\n}\n", settings));
    assert(!settings.found && !settings.facets && !settings.fire_cell && !settings.hud);
    assert(retro::read_mod_settings("", settings) && !settings.found);
    assert(retro::read_mod_settings("\xef\xbb\xbfmods_settings = { other = { retro = { facets = false } } }", settings));
    assert(!settings.found);

    const char quoted[] = "// written by hand\nmods_settings = { \"retro\" = { \"facets\" = true, hud_mode = \"clean\" /* x */ "
                          "fire_cell = -3 effect_cell = \"8\" water_cell = 1e1 facet_scope = \"everything\" "
                          "title = \"a \\\" } b\" } }";
    assert(retro::read_mod_settings(quoted, settings));
    assert(settings.found && settings.facets == true && settings.hud == Mode::clean);
    assert(settings.fire_cell == 0u && !settings.effect_cell && !settings.water_cell && !settings.facet_everything);

    assert(retro::read_mod_settings("mods_settings = { retro = { hud_mode = \"PALETTE\" opacity_floor = 7 } }", settings));
    assert(settings.hud == Mode::palette && settings.opacity_floor == 7u);
    assert(retro::read_mod_settings("mods_settings = { retro = { transparency_grid = 49.5 } }", settings));
    assert(settings.transparency_grid == 50u);
    assert(retro::read_mod_settings("mods_settings = { retro = { transparency_grid = \"50\" } }", settings));
    assert(settings.found && !settings.transparency_grid);
    assert(retro::read_mod_settings("mods_settings = { retro = { hud_mode = \"pixel\" facets = 1 } }", settings));
    assert(settings.found && !settings.hud && !settings.facets);

    for (const auto broken : {"mods_settings = {", "mods_settings = { retro = { facets = true }", "a = \"open", "a b",
                              "a = }", "mods_settings = { retro = { facets = true } } }", "a = /* open", "a = /x",
                              "= 1", "mods_settings = { retro = { facets } }"}) {
        settings.found = true;
        assert(!retro::read_mod_settings(broken, settings));
        assert(!settings.found);
    }
}
