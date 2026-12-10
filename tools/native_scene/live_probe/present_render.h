#pragma once

#include "live_render.h"

#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NativeScenePresent NativeScenePresent;

typedef struct NativeScenePresentDevice {
    VkPhysicalDevice physical;
    VkDevice device;
    VkQueue queue;
    uint32_t queue_family;
} NativeScenePresentDevice;

typedef struct NativeScenePresentImage {
    VkImage image;
    VkExtent2D extent;
    VkFormat format;
    VkImageLayout layout;
} NativeScenePresentImage;

typedef struct NativeScenePresentLayers {
    const NativeSceneLiveSprite* sprites;
    uint32_t sprite_count;
    const float* foliage_v;  /* One per instance. NATIVE_SCENE_LIVE_NO_FOLIAGE for other materials. */
} NativeScenePresentLayers;

enum {
    NATIVE_SCENE_PRESENT_FRUSTUM_CULL = 1u << 0,
    NATIVE_SCENE_PRESENT_QUEUE_ORDERED = 1u << 1
};

/*
 * Creates resident assets on an existing graphics device and queue. Serialize
 * these calls with other queue users and keep the device alive until close.
 */
NATIVE_SCENE_LIVE_EXPORT NativeScenePresent* NATIVE_SCENE_LIVE_CALL
native_scene_present_open(const wchar_t* asset_snapshot, const NativeScenePresentDevice* device);

NATIVE_SCENE_LIVE_EXPORT NativeScenePresent* NATIVE_SCENE_LIVE_CALL
native_scene_present_open_options(const wchar_t* asset_snapshot, const NativeScenePresentDevice* device, uint32_t flags);

/*
 * Submits one frame and returns an image owned by the renderer. The default waits
 * for completion. Queue-ordered sessions return after enqueueing and require
 * the caller to enqueue any transfer reads on the same queue. Finish all reads
 * before the next frame or close.
 */
NATIVE_SCENE_LIVE_EXPORT int32_t NATIVE_SCENE_LIVE_CALL
native_scene_present_frame(NativeScenePresent* session, uint32_t width, uint32_t height,
                           const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                           uint32_t count, const NativeSceneLiveDrum* deformation, NativeScenePresentImage* image);

NATIVE_SCENE_LIVE_EXPORT int32_t NATIVE_SCENE_LIVE_CALL
native_scene_present_pose(NativeScenePresent* session, uint32_t width, uint32_t height,
                          const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                          uint32_t count, const NativeSceneLiveDrum* deformation, const NativeSceneLivePose* pose,
                          NativeScenePresentImage* image);

NATIVE_SCENE_LIVE_EXPORT int32_t NATIVE_SCENE_LIVE_CALL
native_scene_present_parameters(NativeScenePresent* session, uint32_t width, uint32_t height,
                                const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                                uint32_t count, const NativeSceneLiveFrameInput* input, NativeScenePresentImage* image);

NATIVE_SCENE_LIVE_EXPORT int32_t NATIVE_SCENE_LIVE_CALL
native_scene_present_composite(NativeScenePresent* session, uint32_t width, uint32_t height,
                               const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                               uint32_t count, const NativeSceneLiveFrameInput* input,
                               const NativeSceneLiveSprite* sprites, uint32_t sprite_count,
                               NativeScenePresentImage* image);

NATIVE_SCENE_LIVE_EXPORT int32_t NATIVE_SCENE_LIVE_CALL
native_scene_present_layers(NativeScenePresent* session, uint32_t width, uint32_t height,
                            const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                            uint32_t count, const NativeSceneLiveFrameInput* input,
                            const NativeScenePresentLayers* layers, NativeScenePresentImage* image);

NATIVE_SCENE_LIVE_EXPORT void NATIVE_SCENE_LIVE_CALL
native_scene_present_close(NativeScenePresent* session);

#ifdef __cplusplus
}
#endif
