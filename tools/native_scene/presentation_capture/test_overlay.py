import unittest

from tools.native_scene.presentation_capture.overlay import instrument_present


class PresentOverlayTests(unittest.TestCase):
    def test_adds_isolated_native_source_to_the_existing_present(self):
        source = (
            'void gpu_submit(const std::vector<std::shared_ptr<CmdList>>& lists, ...) {\n'
            '    g_deferred = std::move(deferred);\n'
            '    std::lock_guard lk(g_gpu);\n'
            '}\n'
            'void present_image(const int32_t* crop, Record&& record) {\n'
            '    bool drawn = src && present_pass_record(g_cb, *src, crop, index);\n'
            '    parts.mark(4);\n'
            '}\n'
            'void gpu_present(uint64_t texture, const int32_t* crop, int interval) {\n'
            '    GpuImage* src = image_of(texture);\n'
            '    if (crop && src) uw_crop(*src, crop, src_crop), crop = src_crop;\n'
            '    present_image(crop, [&](VkCommandBuffer, bool&) { return src; });\n'
            '                real = false;\n'
            '                return src;\n'
            '            });\n'
            '}\n'
        )
        result = instrument_present(source)
        self.assertIn('!native_source && src && present_pass_record', result)
        self.assertIn('native_presentation::frames.take', result)
        self.assertIn('native scene prepared before replay frame', result)
        self.assertIn('}, native_source);', result)
        self.assertIn('r >= 0', result)
        self.assertIn('if (crop && src) uw_crop', result)

    def test_rejects_an_unknown_runtime_shape(self):
        with self.assertRaises(ValueError):
            instrument_present('not-a-matching-source')


if __name__ == '__main__':
    unittest.main()
