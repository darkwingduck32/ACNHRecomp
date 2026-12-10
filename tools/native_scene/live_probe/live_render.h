#pragma once

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define NATIVE_SCENE_LIVE_CALL __cdecl
#if defined(NATIVE_SCENE_LIVE_BUILD)
#define NATIVE_SCENE_LIVE_EXPORT __declspec(dllexport)
#endif
#else
#define NATIVE_SCENE_LIVE_CALL
#endif
#ifndef NATIVE_SCENE_LIVE_EXPORT
#define NATIVE_SCENE_LIVE_EXPORT
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NativeSceneLive NativeSceneLive;

typedef struct NativeSceneLiveInstance {
    uint32_t mesh;
    float rgba[4];
    float model[12];  /* Row-major 3x4 affine model transform. */
} NativeSceneLiveInstance;

typedef struct NativeSceneLiveDrum {
    float wave[4];  /* X frequency, X amplitude, Z frequency, Z amplitude. */
    float drum[4];  /* Angle, Z offset, intensity, radius base. */
} NativeSceneLiveDrum;

typedef struct NativeSceneLiveBone {
    float model[12];  /* Row-major composed bone and inverse bind. */
} NativeSceneLiveBone;

typedef struct NativeSceneLivePose {
    const uint32_t* palette_offsets;  /* One per instance. UINT32_MAX selects the rigid path. */
    const NativeSceneLiveBone* bones;
    uint32_t bone_count;
} NativeSceneLivePose;

typedef struct NativeSceneLiveGrass {
    float project_u[4], project_v[4];
    float uv0[4], uv1[4];  /* Scale U/V and bias U/V. */
    float season;
} NativeSceneLiveGrass;

typedef struct NativeSceneLiveGrassEdge {
    uint32_t texture;
    float eye[3];
    float ratio;
} NativeSceneLiveGrassEdge;

typedef struct NativeSceneLiveSprite {
    uint32_t texture;
    float rect[4], uv[4], rgba[4];  /* Normalized rectangles use left, top, right, bottom. */
} NativeSceneLiveSprite;

enum { NATIVE_SCENE_LIVE_NO_FOLIAGE = -2 };

typedef struct NativeSceneLiveFrameInput {
    const NativeSceneLiveDrum* drum;
    const NativeSceneLivePose* pose;
    const NativeSceneLiveGrass* grass;
} NativeSceneLiveFrameInput;

enum {
    NATIVE_SCENE_LIVE_QUEUE_CAPACITY = 4,  /* Pending frames, plus one in progress. */
    NATIVE_SCENE_LIVE_MAX_INSTANCES = 65536
};

typedef enum NativeSceneLiveStatus {
    NATIVE_SCENE_LIVE_OK = 0,                /* Frame accepted and copied. */
    NATIVE_SCENE_LIVE_INVALID_ARGUMENT = 1,  /* Invalid pointers, data, extent, or instance count. */
    NATIVE_SCENE_LIVE_FRAME_ORDER = 2,       /* ID is no greater than the last accepted ID. */
    NATIVE_SCENE_LIVE_QUEUE_FULL = 3,        /* Frame can be retried with the same ID. */
    NATIVE_SCENE_LIVE_STOPPED = 4,           /* Rendering worker failed. See the log if writable. */
    NATIVE_SCENE_LIVE_ERROR = 5              /* Submission failed while copying or queuing data. */
} NativeSceneLiveStatus;

/*
 * Loads an NXS asset snapshot and starts a worker with its extent and assets. Returns
 * NULL if initialization fails. Reserve the output directory for this session.
 * Completed frames are named frame_<20-digit zero-padded ID>.ppm. The worker
 * appends a row to native_scene_live.tsv after each completed image and logs a
 * fatal error as a comment when possible.
 */
NATIVE_SCENE_LIVE_EXPORT NativeSceneLive* NATIVE_SCENE_LIVE_CALL
native_scene_live_open(const wchar_t* asset_snapshot, const wchar_t* output_dir);

/*
 * Opens a session that renders completed frames and writes the same TSV without
 * reading the rendered pixels back or creating image files.
 */
NATIVE_SCENE_LIVE_EXPORT NativeSceneLive* NATIVE_SCENE_LIVE_CALL
native_scene_live_open_stats(const wchar_t* asset_snapshot, const wchar_t* output_dir);

/*
 * Pass a row-major matrix in Vulkan clip conventions and mesh indices from the
 * initial snapshot. A zero count clears the image and may use NULL instances.
 * Inputs can be changed or released after this function returns.
 */
NATIVE_SCENE_LIVE_EXPORT int32_t NATIVE_SCENE_LIVE_CALL
native_scene_live_submit(NativeSceneLive* session, uint64_t frame, uint32_t width, uint32_t height,
                         const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                         uint32_t count);

/*
 * Same frame contract, with authored world deformation copied for this frame.
 * Camera and deformation must correspond to the same animation frame. Passing
 * NULL for deformation uses the ordinary affine path.
 */
NATIVE_SCENE_LIVE_EXPORT int32_t NATIVE_SCENE_LIVE_CALL
native_scene_live_submit_drum(NativeSceneLive* session, uint64_t frame, uint32_t width, uint32_t height,
                              const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                              uint32_t count, const NativeSceneLiveDrum* deformation);

/* Adds an optional owned copy of the current frame's bone palette. */
NATIVE_SCENE_LIVE_EXPORT int32_t NATIVE_SCENE_LIVE_CALL
native_scene_live_submit_pose(NativeSceneLive* session, uint64_t frame, uint32_t width, uint32_t height,
                              const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                              uint32_t count, const NativeSceneLiveDrum* deformation, const NativeSceneLivePose* pose);

/* Copies the selected same-frame deformation, pose and ground material inputs. */
NATIVE_SCENE_LIVE_EXPORT int32_t NATIVE_SCENE_LIVE_CALL
native_scene_live_submit_parameters(NativeSceneLive* session, uint64_t frame, uint32_t width, uint32_t height,
                                    const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                                    uint32_t count, const NativeSceneLiveFrameInput* input);

/*
 * Finish submissions before calling close. It drains the queue, joins the
 * worker, and releases the handle. Close all handles before unloading the DLL.
 */
NATIVE_SCENE_LIVE_EXPORT void NATIVE_SCENE_LIVE_CALL
native_scene_live_close(NativeSceneLive* session);

#ifdef __cplusplus
}
#endif
