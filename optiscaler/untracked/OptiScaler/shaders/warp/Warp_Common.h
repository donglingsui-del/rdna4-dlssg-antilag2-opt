#pragma once

#include <atomic>
#include <cstdint>

// Shared between the frame generation output that prepares a game frame's warp and the swapchain presenter that
// applies it right before each present.
static constexpr uint32_t WarpMaxGeneratedFrames = 6;

struct WarpBatch
{
    uint32_t Valid = 0;     // 1 when the matrices can be used for this batch
    uint32_t Generated = 0; // generated frames per game frame the matrices were built for (DLSSG.MultiFrameCount)
    uint32_t ScreenWidth = 0;
    uint32_t ScreenHeight = 0;
    float TanHalfFovX = 0.0f;
    float TanHalfFovY = 0.0f;
    float InvTanHalfFovX = 0.0f;
    float InvTanHalfFovY = 0.0f;
    uint64_t FrameId = 0; // game frame the batch was built for (logs)

    // Camera rotation of this game frame relative to the previous one (axis * angle in camera view space, the
    // same convention as the matrices). Generated frame k sits at fraction (k + 1) / (Generated + 1) of it.
    float FrameTurn[3] {};

    // Camera basis of the game frame the batch was built for (world space) and its depth range, used by the
    // AMDNR direction cache and depth cutout. CameraFar == 0 means an infinite far plane.
    float CameraRight[3] {};
    float CameraUp[3] {};
    float CameraForward[3] {};
    uint32_t CameraValid = 0;
    uint32_t DepthRangeValid = 0;
    uint32_t InvertedDepth = 0;
    uint32_t InfiniteDepth = 0;
    float CameraNear = 0.0f;
    float CameraFar = 0.0f;

    // Per-present lead: the presenter turns each frame of the batch to the camera the mouse has reached by the
    // time of that frame's own present. The running mouse total at the present time (InputCollection cumulative
    // counts) minus LeadBase gives the counts since the simulation start the batch camera corresponds to; the
    // learned axis ratios turn those counts into a rotation, and the frame's own place in FrameTurn is added.
    // LeadValid == 0: GeneratedMatrix / RealMatrix are used as they are (debug and probe batches).
    uint32_t LeadValid = 0;
    uint32_t LeadLag = 0;
    int32_t LeadBaseX = 0;
    int32_t LeadBaseY = 0;
    float LeadYawRatio = 0.0f;
    float LeadPitchRatio = 0.0f;
    float LeadYawDirY = 0.0f;
    float LeadYawDirZ = 0.0f;
    float LeadLimitRad = 0.0f; // largest allowed turn of one presented frame (MaxDegrees / MaxWarpPixels)
    float LeadBuildDeg = 0.0f; // capped lead at build time in degrees (0 when the mouse was still), probe gating

    // Rows of the 3x3 rotation taking a target camera view ray to the source frame's view ray.
    // Index k - 1 is generated frame k (MultiFrameIndex k), the real frame uses RealMatrix.
    // For LeadValid batches these hold the build time estimate (logs); the presenter recomputes every frame.
    float GeneratedMatrix[WarpMaxGeneratedFrames][9] {};
    float RealMatrix[9] { 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f };
};

// Live presentation mode for diagnosis, cycled by the Right Ctrl hotkey in the presenter (-1 = use FGFrameWarpDebug):
// 0 normal, 1 identity, 2 fixed 3 degree yaw, 3 real frames only, 4 generated frames only, 5 no warp, 6 no HUD lock,
// 7 UI mask view
extern std::atomic<int> WarpModeOverride;
