#pragma once

namespace native_reaction_particles {

inline constexpr uint32_t rain_splash_ordinal = 0x2a;
inline constexpr std::string_view rain_splash_name = "Env_RainSplash";
inline constexpr size_t rain_splash_capacity = 96;

struct RainSplash {
    float x, z;
    std::array<float, 2> half_size;
    Vector rotation;
    Attribute pigment;
    float origin_y;
};

inline std::array<RainSplash, rain_splash_capacity> rain_splashes;
inline size_t rain_splash_count{};
inline uint64_t rain_splash_frame = UINT64_MAX;
inline uint32_t rain_splash_mesh{};

inline void observe_rain_splash(Address set, uint64_t frame) {
    const auto emitter = nx::ld<Address>(set + 0x160);
    if (!emitter) return;
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    const auto count = nx::ld<uint32_t>(emitter + 0x28);
    const auto active = nx::ld<uint32_t>(emitter + 0x30);
    if (!resource || !count || count > rain_splash_capacity || active >= 3 ||
        nx::ld<uint32_t>(resource + 0x954) != 0x43 || nx::ld<uint32_t>(resource + 0x958) != 0x1e ||
        nx::ld<uint64_t>(resource + 0xa40) != 0x2fee8951 || nx::ld<uint32_t>(resource + 0x60) != 3 ||
        nx::ld<uint32_t>(resource + 0x64) != 2 || nx::ld<uint32_t>(resource + 0x70) != 4 ||
        nx::ld<float>(resource + 0x90) != 0.f || nx::ld<float>(resource + 0xd0) != 0.f ||
        nx::ld<float>(resource + 0xd8) != 0.f) return;
    const auto mesh = native_furniture_source::reaction_reference(rain_splash_name, 0);
    if (!mesh) return;

    const auto buffer = nx::ld<Address>(emitter + 0x750 + active * sizeof(Address));
    std::array<Attribute, 4> uniform{};
    std::array<Attribute, 3> palette{};
    std::array<Attribute, rain_splash_capacity> position, birth, scale, seed, rotation, row_x, row_z;
    BillboardCurve opacity, growth;
    const auto angular = read_billboard_angular_motion(resource, nx::ld<uint32_t>(resource + 0x50));
    if (!angular || !read(uniform.data(), buffer, sizeof uniform) ||
        !read(palette.data(), resource + 0x3c0, sizeof palette) ||
        !read_billboard_curve(resource + 0x440, opacity, 2) ||
        !read_billboard_curve(resource + 0x600, growth, 4) ||
        !read_attributes(emitter, 0x1d0, std::span(position).first(count)) ||
        !read_attributes(emitter, 0x1d8, std::span(birth).first(count)) ||
        !read_attributes(emitter, 0x1e8, std::span(scale).first(count)) ||
        !read_attributes(emitter, 0x1f0, std::span(seed).first(count)) ||
        !read_attributes(emitter, 0xf0, std::span(rotation).first(count)) ||
        !read_attributes(emitter, 0x108, std::span(row_x).first(count)) ||
        !read_attributes(emitter, 0x118, std::span(row_z).first(count))) return;

    const auto brightness = nx::ld<float>(resource + 0x3b0);
    const auto origin_y = nx::ld<float>(resource + 0xd4);
    if (!(brightness >= 0.f && brightness < 10.f && origin_y >= 0.f && origin_y <= 2.f)) return;
    const auto finite = [](float value) { return std::isfinite(value) && std::abs(value) < 100000.f; };
    std::lock_guard guard(capture_lock);
    if (rain_splash_frame != UINT64_MAX && frame < rain_splash_frame) return;
    rain_splash_frame = frame;
    rain_splash_mesh = *mesh;
    rain_splash_count = 0;
    for (size_t index = 0; index < count; ++index) {
        const float life = std::trunc(position[index][3]);
        const float age = uniform[2][0] - birth[index][3];
        if (!(age >= 0.f && age < life && life <= 60.f && birth[index][0] == 0.f && birth[index][2] == 0.f &&
              position[index][1] == 0.f && std::ranges::all_of(seed[index], [](float v) { return v >= 0.f && v <= 1.f; })))
            continue;
        const auto& color = palette[std::min(size_t(seed[index][0] * palette.size()), palette.size() - 1)];
        const auto size = growth.evaluate(age / life);
        const auto& x = row_x[index];
        const auto& z = row_z[index];
        const auto& point = position[index];
        RainSplash splash{
            .x = std::fma(x[0], point[0], std::fma(x[2], point[2], x[3])),
            .z = std::fma(z[0], point[0], std::fma(z[2], point[2], z[3])),
            .half_size = {.5f * size[0] * scale[index][0] * uniform[3][1],
                          .5f * size[1] * scale[index][1] * uniform[3][2]},
            .rotation = angular->rotation(rotation[index], seed[index], age),
            .pigment = {color[0] * uniform[0][0] * brightness, color[1] * uniform[0][1] * brightness,
                        color[2] * uniform[0][2] * brightness, opacity.evaluate(age / life)[0] * uniform[0][3] * uniform[3][0]},
            .origin_y = origin_y,
        };
        if (finite(splash.x) && finite(splash.z) && splash.pigment[3] > 0.f &&
            std::ranges::all_of(splash.half_size, [](float value) { return value > 0.f && value < 20.f; }) &&
            std::ranges::all_of(splash.rotation, finite) && std::ranges::all_of(splash.pigment, finite))
            rain_splashes[rain_splash_count++] = splash;
    }
}

template <class Instance, class Receiver>
inline void append_rain_splash(uint64_t frame, std::span<const float, 16> camera, std::vector<Instance>& instances,
                               size_t limit, Receiver&& receiver) {
    std::lock_guard guard(capture_lock);
    if (frame != rain_splash_frame || !rain_splash_count || instances.size() >= limit) return;
    const auto right = unit_axis({camera[0], camera[1], camera[2]});
    const auto up = unit_axis({-camera[4], -camera[5], -camera[6]});
    const auto facing = cross(right, up);
    for (const auto& splash : std::span(rain_splashes).first(rain_splash_count)) {
        const auto height = receiver(splash.x, splash.z);
        if (!height) continue;
        const auto axes = rotated_billboard_axes(splash.rotation);
        auto& instance = instances.emplace_back();
        instance.mesh = rain_splash_mesh;
        std::ranges::copy(splash.pigment, instance.rgba);
        const Vector anchor{splash.x, *height, splash.z};
        for (size_t axis = 0; axis < 3; ++axis) {
            const Vector view{right[axis], up[axis], facing[axis]};
            instance.model[4 * axis] = dot(axes[0], view) * splash.half_size[0];
            instance.model[4 * axis + 1] = dot(axes[1], view) * splash.half_size[1];
            instance.model[4 * axis + 3] = anchor[axis] + instance.model[4 * axis + 1] * splash.origin_y;
        }
        if (instances.size() == limit) break;
    }
}

}  // namespace native_reaction_particles
