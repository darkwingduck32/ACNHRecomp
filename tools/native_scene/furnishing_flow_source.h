#pragma once

namespace native_reaction_particles {

inline void observe_furnishing_flow(Address set, const native_scene::furnishing_flow::Effect& effect) {
    const auto frame = nx::g_frame.load(std::memory_order_relaxed);
    const auto emitter = nx::ld<Address>(set + 0x160);
    const auto resource = emitter ? nx::ld<Address>(emitter + 0xa0) : 0;
    Attribute position{}, birth{}, scale{};
    std::array<Attribute, 4> columns{};
    if (!resource || nx::ld<uint32_t>(emitter + 0x28) != 1 ||
        nx::ld<uint32_t>(resource + 0x954) != native_scene::furnishing_flow::program ||
        nx::ld<uint64_t>(resource + 0x910) != effect.model_id ||
        !read_attributes(emitter, 0x1d0, {&position, 1}) || !read_attributes(emitter, 0x1d8, {&birth, 1}) ||
        !read_attributes(emitter, 0x1e8, {&scale, 1}) || !read(columns.data(), emitter + 0x3d0, sizeof(columns))) {
        publish(frame, {}, set);
        return;
    }
    const float age = nx::ld<float>(emitter + 0x44) - birth[3];
    const float alpha = nx::ld<float>(resource + 0x9fc);
    const float gain = nx::ld<float>(resource + 0x9f0);
    const float scroll_u = nx::ld<float>(resource + 0x310), scroll_v = nx::ld<float>(resource + 0x314);
    const auto finite = [](float value) { return std::isfinite(value); };
    if (!(age >= 0.f && age < position[3]) || !(alpha > 0.f && alpha <= 1.f) || !(gain >= 0.f && gain <= 8.f) ||
        !finite(scroll_u) || !finite(scroll_v) || !std::ranges::all_of(position, finite) ||
        !std::ranges::all_of(std::span(scale).first<3>(), [](float value) { return value > 0.f && value < 100.f; })) {
        publish(frame, {}, set);
        return;
    }
    static const auto streams = [] {
        std::array<std::optional<uint32_t>, native_scene::furnishing_flow::effects.size()> result;
        for (size_t i = 0; i < result.size(); ++i)
            result[i] = native_furniture_source::reaction_reference(native_scene::furnishing_flow::effects[i].name, 0);
        return result;
    }();
    const auto mesh = streams[&effect - native_scene::furnishing_flow::effects.data()];
    if (!mesh) return;

    ParticlePlacement flow{.mesh = *mesh, .effect = static_cast<uint32_t>(effects.size()),
        .rgba = {std::remainder(-age * scroll_u, 1.f), std::remainder(age * scroll_v, 1.f), gain, alpha},
        .emitter_source = set};
    for (size_t row = 0; row < 3; ++row) {
        for (size_t column = 0; column < 3; ++column)
            flow.model[4 * row + column] = columns[column][row] * scale[column];
        flow.model[4 * row + 3] = columns[3][row] + columns[0][row] * position[0] +
                                  columns[1][row] * position[1] + columns[2][row] * position[2];
    }
    if (std::ranges::all_of(flow.model, finite)) publish(frame, {&flow, 1}, set);
}

}  // namespace native_reaction_particles
