#pragma once

#include "frame_stream.h"

#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>

namespace native_presentation {

inline uint64_t environment_frame_id(const char* name) {
    const auto* raw = std::getenv(name);
    if (!raw) return 0;
    const std::string_view text(raw);
    uint64_t value{};
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end ? value : 0;
}

class SceneStreamExport {
public:
    void record(const native_scene::TypedSceneFrame& frame, std::string_view digest) noexcept {
        if (done_ || path_.empty()) return;
        try {
            if (!writer_) {
                const auto first = environment_frame_id("NX_NATIVE_SCENE_STREAM_FIRST");
                const auto count = environment_frame_id("NX_NATIVE_SCENE_STREAM_COUNT");
                if (!first || !count || count > native_scene::frame_stream::max_frames)
                    throw std::invalid_argument("invalid typed scene export window");
                if (frame.id < first) return;
                if (frame.id != first)
                    throw std::invalid_argument("typed scene stream did not begin at the selected source frame");
                if (std::filesystem::exists(path_) || std::filesystem::exists(partial_))
                    throw std::invalid_argument("typed scene stream target already exists");
                output_.open(partial_, std::ios::binary);
                info_ = {frame.width, frame.height, first, static_cast<uint32_t>(count)};
                writer_ = std::make_unique<native_scene::FrameStreamWriter>(output_, info_, digest);
            }
            writer_->append(frame);
            if (frame.id != info_.first + info_.count - 1) return;
            writer_->finish();
            writer_.reset();
            output_.close();
            if (!output_) throw std::runtime_error("could not close the typed scene stream");
            std::filesystem::rename(partial_, path_);
            done_ = true;
            std::fprintf(stderr, "native scene stream complete %llu %u\n",
                         static_cast<unsigned long long>(info_.first), info_.count);
        } catch (const std::exception& error) {
            done_ = true;
            writer_.reset();
            if (output_.is_open()) output_.close();
            std::fprintf(stderr, "native scene stream failed: %s\n", error.what());
        }
    }

private:
    static std::filesystem::path output_path() {
#ifdef _WIN32
        const auto* setting = _wgetenv(L"NX_NATIVE_SCENE_STREAM");
#else
        const auto* setting = std::getenv("NX_NATIVE_SCENE_STREAM");
#endif
        return setting && *setting ? std::filesystem::path(setting) : std::filesystem::path{};
    }

    const std::filesystem::path path_ = output_path();
    const std::filesystem::path partial_ = std::filesystem::path(path_).concat(".part");
    std::ofstream output_;
    native_scene::FrameStreamInfo info_;
    std::unique_ptr<native_scene::FrameStreamWriter> writer_;
    bool done_{};
};

inline void export_scene_frame(const native_scene::TypedSceneFrame& frame, std::string_view digest) {
    if (digest.empty()) return;
    static const bool requested = [] {
        const auto* path = std::getenv("NX_NATIVE_SCENE_STREAM");
        return path && *path;
    }();
    if (requested) {
        static SceneStreamExport stream;
        stream.record(frame, digest);
    }
}

}  // namespace native_presentation
