# Native presentation handoff

The direct terrain feed supplies the resident Vulkan renderer with game-owned camera and world state. Three curved walking frames matched their independent snapshots, and the timings-only worker renders without copying color through the CPU. A game window can use the same native output once the compositor and renderer agree on Vulkan ownership and completion.

1. Let the native backend render an owned color image on a caller's Vulkan device and graphics queue. Publish the extent, format and transfer-source layout after the renderer's GPU fence completes. Keep the device and queue lifetime with the caller. Verify an external copy on that device against the existing offscreen output.
2. Locate the window runtime's present boundary and its image lifetime. Use an opt-in preview frame supplied on the existing Vulkan device. Keep normal window acquisition, presentation pacing and cleanup. Test that the preview scene remains available when the game recording and replay paths for the same scene are disconnected.
3. Add a validated native completion and display clock interface for the simulation. The volume of timestamps and the stages that written results represent can be measured independently. Keep memory-pool generations and feedback ownership aligned with the frame assigned to each consumer.

The first integration check is a Vulkan image handoff. The existing in-pass depth diagnostic exercises a different boundary and remains a way to validate scene coverage during the transition. [Live terrain handoff](2026-12-10-native-live-terrain.md)

Once presentation has finished using the previous native image, a bounded worker can prepare the frame already published for the next replay slot. It shares the Windows GPU lock and queue synchronization with the presenter. An exact-slot check keeps the synchronous preparation path available when the worker misses its deadline. Compare the publication and readiness timestamps, the frame IDs, and the captured image in both modes.
