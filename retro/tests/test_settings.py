from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import retro_settings


class SettingsTests(unittest.TestCase):
    def test_window_can_take_the_player_resolution(self):
        original = (b'screen_mode = "fullscreen"\nfullscreen = true\nborderless_fullscreen = false\n'
                    b'screen_resolution = [ 1920 1080 ]\nlast_windowed_resolution = [ 1920 1080 ]\n')
        result = retro_settings.windowed(original, size=(2560, 1440))
        self.assertIn(b'screen_resolution = [2560 1440]', result)
        self.assertIn(b'last_windowed_resolution = [2560 1440]', result)
        self.assertIn(b'screen_mode = "window"', result)

    def test_deployed_preset_uses_a_fixed_window_and_leaves_lighting_alone(self):
        original = (b'master_render_settings = {}\r\nrender_settings = { bloom_enabled = true }\r\n'
                    b'screen_mode = "fullscreen"\r\nscreen_resolution = [ 2560 1440 ]\r\n')
        result = retro_settings.preset(original)
        self.assertIn(b'screen_mode = "window"', result)
        self.assertIn(b'screen_resolution = [1280 720]', result)
        self.assertIn(b'last_windowed_resolution = [1280 720]', result)
        self.assertIn(b'fullscreen = false', result)
        self.assertIn(b'borderless_fullscreen = false', result)
        self.assertIn(b'fsr_quality = 0', result)
        self.assertIn(b'fsr_enabled = false', result)
        self.assertIn(b'anti_aliasing_solution = 0', result)
        self.assertIn(b'taa_enabled = false', result)
        self.assertIn(b'jitter_enabled = false', result)
        self.assertIn(b'lod_object_multiplier = 0.5', result)
        self.assertIn(b'bloom_enabled = true', result)
        self.assertNotIn(b'\n', result.replace(b'\r\n', b''))
        self.assertEqual(retro_settings.preset(result), result)
        legacy = retro_settings.preset(original, native=False)
        self.assertIn(b'fsr_quality = 1', legacy)
        self.assertEqual(retro_settings.preset(legacy), result)

    def test_profile_changes_only_the_upscaler_and_lod(self):
        original = (b'master_render_settings = { dlss_master = "on" dlss = 2 }\n'
                    b'render_settings = { dlss_enabled = true bloom_enabled = true vertical_fov = 85 }\n'
                    b'screen_resolution = [1280 720]\n')
        pixels = retro_settings.edit(original, retro_settings.profile())
        self.assertIn(b'lod_object_multiplier = 0.5', pixels)
        self.assertIn(b'dlss_master = "off"', pixels)
        self.assertIn(b'dlss_enabled = false', pixels)
        self.assertIn(b'fsr_enabled = true', pixels)
        self.assertIn(b'fsr_quality = 1', pixels)
        self.assertIn(b'anti_aliasing_solution = 2', pixels)
        self.assertIn(b'taa_enabled = true', pixels)
        self.assertIn(b'jitter_enabled = true', pixels)
        self.assertIn(b'bloom_enabled = true', pixels)
        self.assertIn(b'vertical_fov = 85', pixels)
        self.assertIn(b'screen_resolution = [1280 720]', pixels)
        self.assertEqual(pixels, retro_settings.edit(pixels, retro_settings.profile()))
        for name in (b'ssr_enabled', b'baked_ddgi', b'ao_enabled', b'motion_blur_enabled', b'dof_enabled',
                     b'lens_quality_enabled', b'sharpen_enabled', b'display_noise_enabled', b'graphics_quality'):
            self.assertNotIn(name, pixels)

    def test_preserves_custom_master_and_render_lighting_choices(self):
        master = b'graphics_quality = "high" ssr_quality = "high" gi_quality = "high"'
        render = b'ui_bloom_enabled = true ssr_enabled = true baked_ddgi = true world_space_motion_vectors = true'
        data = b'master_render_settings = { ' + master + b' }\nrender_settings = { ' + render + b' }\n'
        result = retro_settings.preset(data)
        self.assertIn(master, result)
        self.assertIn(render, result)
        self.assertNotIn(b'sharpen_enabled', result)

    def test_only_changes_the_selected_render_value(self):
        original = (
            b'\xef\xbb\xbfmods_settings = { other = { lod_object_multiplier = 5 } }\r\n'
            b'render_settings = {\r\n'
            b'  // lod_object_multiplier = 1\r\n'
            b'  arbitrary = "} //" nested = { lod_object_multiplier = 4 }\r\n'
            b'  "lod_object_multiplier" = 0.5 /* unchanged */\r\n'
            b'  samples = [ 4 4 ]\r\n}\r\n'
        )
        settings = {"render_settings": {"lod_object_multiplier": 0.05}}
        actual = retro_settings.edit(original, settings)
        self.assertEqual(actual, original.replace(b"= 0.5 ", b"= 0.05 "))
        self.assertEqual(retro_settings.edit(actual, settings), actual)

    def test_new_keys_are_added_inside_the_right_group_without_reformatting(self):
        original = b"master_render_settings = { }\r\nrender_settings = {\r\n\tfxaa_enabled = true\r\n}"
        changes = {
            "master_render_settings": {"ssr_quality": "off"},
            "render_settings": {"fxaa_enabled": False, "lod_object_multiplier": 0.1},
        }
        actual = retro_settings.edit(original, changes)
        self.assertIn(b'ssr_quality = "off"\r\n}', actual)
        self.assertIn(b"fxaa_enabled = false\r\n\tlod_object_multiplier = 0.1\r\n}", actual)
        self.assertEqual(retro_settings.edit(actual, changes), actual)

    def test_ambiguous_or_damaged_settings_are_rejected(self):
        for data in (b"", b"render_settings = []", b"render_settings = {", b"render_settings = {} render_settings = {}",
                     b'render_settings = { name = "unfinished }', b"render_settings = { a = 1 a = 2 }",
                     b"render_settings = { a = [ 1 ] }", b"render_settings = { a = }", b"render_settings = { a = = }"):
            with self.subTest(data=data), self.assertRaises(ValueError):
                retro_settings.edit(data, {"render_settings": {"a": 1}})
