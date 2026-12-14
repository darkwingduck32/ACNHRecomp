"""Stage an independent stock hair shader-input witness in a private source copy."""
from pathlib import Path

from ..reference_capture.overlay import ROOT, insert


WITNESS = r"""
    static const bool hair_probe = std::getenv("NX_TRACE_HAIR_INPUTS") != nullptr;
    if (hair_probe && indexed && c.i[0] == 2142 && c.i[3] <= 1 && fs && vs &&
        vs->hash == "3671e1ade110dccb" && fs->hash == "8e9a64af7390f043") {
        static unsigned hair_rows = 0;
        static const uint64_t first = [] {
            const auto* env = std::getenv("NX_TRACE_FRAME");
            return env ? std::strtoull(env, nullptr, 10) : 0;
        }();
        const uint64_t frame = g_frame.load(std::memory_order_relaxed);
        const auto* indices = index_size(c.mask) == 2 ? guest_bytes(c.a[0]) : nullptr;
        if (frame >= first && hair_rows < 16 && indices &&
            reinterpret_cast<uintptr_t>(guest_bytes(c.a[0] + 4283)) ==
                reinterpret_cast<uintptr_t>(indices) + 4283) {
            uint64_t hash = 14695981039346656037ull;
            for (unsigned i = 0; i < 4284; ++i) hash = (hash ^ indices[i]) * 1099511628211ull;
            auto uniform = [&](const ShaderInfo* shader, unsigned stage, int bank, uint64_t bytes) {
                for (const DescriptorBinding& binding : shader->refl.bindings) {
                    if (binding.nvn.source != NvnSource::UniformBlock || binding.nvn.bank != bank ||
                        binding.nvn.index < 0 || binding.nvn.index >= 18) continue;
                    const auto& range = (*g_state).uniforms[stage][binding.nvn.index];
                    if (range.address && range.size >= bytes) return guest_bytes(range.address);
                }
                return static_cast<const uint8_t*>(nullptr);
            };
            const auto* user = uniform(vs, 0, 7, 432);
            const auto* material = uniform(fs, 1, 6, 468);
            if (hash == 0x0e97b0d2325cf9ceull && user && material) {
                float selector[4]{}, force = 0, ref = 0, depth = 0;
                std::memcpy(selector, user + 416, sizeof selector);
                std::memcpy(&force, material + 200, sizeof force);
                std::memcpy(&ref, material + 204, sizeof ref);
                std::memcpy(&depth, material + 464, sizeof depth);
                ++hair_rows;
                log("native hair witness: frame %llu user0 %.9g %.9g %.9g %.9g force %.9g ref %.9g depth %.9g cull %u front %u",
                    (unsigned long long)frame, selector[0], selector[1], selector[2], selector[3],
                    force, ref, depth, unsigned((*g_state).polygon.cull), unsigned((*g_state).polygon.front));
            }
        }
    }
"""


def stage(source, destination):
    """Create a replacement draw trace source without changing the runtime tree."""
    source, destination = Path(source), Path(destination).resolve()
    if not destination.is_relative_to(ROOT / 'private') or source.resolve() == destination:
        raise ValueError('hair replay witness must use a separate private destination')
    program = source.read_text(encoding='utf-8')
    if 'NX_TRACE_HAIR_INPUTS' in program:
        raise ValueError('hair replay witness is already staged')
    program = insert(program, '// Always: the first draws with a huge vertex or instance count', WITNESS)
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_text(program, encoding='utf-8')
