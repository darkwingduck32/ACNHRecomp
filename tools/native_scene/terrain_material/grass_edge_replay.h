#pragma once

// This is included only by the private replay witness replacement.
namespace native_grass_edge_replay {
using native_capture::Row;
using native_capture::U;
using native_capture::read_metadata;

inline void stock(const nx::nvn::Cmd& call, const nx::nvn::CmdList& parent,
                  const nx::nvn::CmdList& child) {
    using namespace nx::nvn;
    using namespace nx::vk;
    const U id = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!sink.range(id) || id != sink.start + 1 || !native_bypass::tagged(call) ||
        !native_bypass::guarded_leaf(child)) return;
    const auto& state = *replay::g_state;
    if (!native_bypass::program_is_main_color(state.program)) return;

    native_bypass::IndexWitness indices;
    if (!native_bypass::index_witness(child.cmds.front(), indices) || indices.offset != 0 ||
        indices.digest != 0x76654a029af52d66ull || state.attribs.empty()) return;

    const auto& position = state.attribs[0];
    if (position.offset != 0 || position.stream >= state.streams.size() || position.stream >= 15 ||
        state.streams[position.stream].stride != 8 || state.streams[position.stream].divisor ||
        vk_vertex_format(position.format) != VK_FORMAT_R16G16B16A16_SFLOAT) return;
    const auto& vertex = state.vertex_buffers[position.stream];
    constexpr std::array<uint16_t, 16> expected{0xc500, 0, 0x4500, 0x3c00, 0x4500, 0, 0x4500, 0x3c00,
                                                0xc500, 0, 0xc500, 0x3c00, 0x4500, 0, 0xc500, 0x3c00};
    std::array<uint16_t, 16> observed{};
    if (vertex.size < sizeof observed || !read_metadata(observed.data(),
            reinterpret_cast<U>(replay::guest_bytes(vertex.address)), sizeof observed) || observed != expected) return;

    Row row{112, 0, id, parent.handle, child.handle, state.program, indices.offset, indices.digest,
            state.uniforms[0][0].address};
    Row samples{112, 1, id, parent.handle, child.handle, state.program, 0, 0, state.uniforms[0][1].address};
    row.words[0] = static_cast<uint32_t>(state.attribs.size());
    row.words[27] = static_cast<uint32_t>(call.a[5]);
    row.words[28] = static_cast<uint32_t>(call.a[8]);
    if (state.attribs.size() > 12) {
        const auto& a = state.attribs[12];
        const auto f = vk_vertex_format(a.format);
        row.words[2] = a.format;
        row.words[3] = f;
        row.words[4] = a.stream;
        row.words[5] = a.offset;
        if (f != VK_FORMAT_UNDEFINED && a.stream < 15) {
            // A known format/stream uses a real pipeline binding even if a later byte read fails.
            row.words[1] = 2;
            const auto& buffer = state.vertex_buffers[a.stream];
            samples.d = buffer.address;
            samples.e = buffer.size;
            const size_t bytes = vk_block_bytes(f);
            if (a.stream < state.streams.size() && bytes > 0 && bytes <= 16) {
                const auto& stream = state.streams[a.stream];
                row.words[6] = stream.stride;
                row.words[7] = stream.divisor;
                bool readable = buffer.address != 0;
                for (size_t i = 0; readable && i < 4; ++i) {
                    const U offset = a.offset + (stream.divisor ? 0 : i * stream.stride);
                    readable = offset <= buffer.size && bytes <= buffer.size - offset &&
                        read_metadata(samples.words.data() + 4 * i,
                                      reinterpret_cast<U>(replay::guest_bytes(buffer.address + offset)), bytes);
                }
                if (readable) {
                    row.words[1] = 1;
                    row.words[26] = static_cast<uint32_t>(bytes);
                }
            }
        }
    }
    const auto read = [&](unsigned stage, unsigned slot, size_t offset, void* dest, size_t bytes) {
        const auto& binding = state.uniforms[stage][slot];
        return binding.address && offset <= binding.size && bytes <= binding.size-offset &&
               read_metadata(dest, reinterpret_cast<U>(replay::guest_bytes(binding.address + offset)), bytes);
    };
    std::array<float, 12> world_camera{};
    if (!read(0, 0, 0xb0, world_camera.data(), sizeof world_camera) ||
        !read(0, 0, 0, row.words.data()+14, 48) ||
        !read(1, 4, 0x140, row.words.data()+11, 4) ||
        !read(1, 3, 0x124, row.words.data()+12, 8) ||
        !read(0, 1, 0, samples.words.data()+16, 48)) return;
    for (size_t i = 0; i < 3; ++i)
        std::memcpy(row.words.data()+8+i, world_camera.data()+4*i+3, sizeof(float));
    // The same Base_0 program is used in more than one outdoor view. Bound the
    // witness by distinct packed eyes and views, retaining the source sequence.
    std::array<uint32_t, 15> camera{};
    std::copy_n(row.words.data()+8, 3, camera.begin());
    std::copy_n(row.words.data()+14, 12, camera.begin()+3);
    static std::mutex lock;
    static std::array<std::array<uint32_t, 15>, 8> cameras{};
    static size_t recorded = 0;
    std::lock_guard guard(lock);
    const auto end = cameras.begin()+recorded;
    if (recorded == cameras.size() || std::find(cameras.begin(), end, camera) != end) return;
    cameras[recorded++] = camera;
    samples.words[28] = row.words[28];
    sink.add(row);
    sink.add(samples);
}
}
