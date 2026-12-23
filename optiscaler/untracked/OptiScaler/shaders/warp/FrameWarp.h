#pragma once

#include "Warp_Common.h"

// Estimates how far one mouse count turns one camera axis (radians per count) as the median of the recent
// frames and only trusts the estimate while it keeps predicting the camera. A frame where the camera turns by
// itself (counts == 0) or where the estimate misses lowers the trust.
class FrameWarpAxisEstimate
{
  public:
    static constexpr int WindowSize = 15;
    static constexpr int HistorySize = 32;
    static constexpr int TrustOn = 12;
    static constexpr int TrustMost = 24;
    static constexpr int TrustCut = 6;

    void Reset();

    // counts: mouse counts read between two simulation starts, angle: camera rotation around this axis (radians)
    void Observe(double counts, double angle);

    bool Known() const { return _known; }
    bool Trusted() const { return _known && _trust >= TrustOn; }
    int Trust() const { return _trust; }
    double Ratio() const { return _known ? _ratio : 0.0; }
    // The window agreeing on a ratio is enough to use it; trust only says how well it has kept up
    double Usable() const { return _known ? _ratio : 0.0; }

  private:
    void Judge(double counts, double angle);

    double _window[WindowSize] {};
    int _count = 0;
    int _next = 0;
    bool _known = false;
    double _ratio = 0.0;
    int _trust = 0;

    double _saidCounts[HistorySize] {};
    double _saidAngles[HistorySize] {};
    int _saidCount = 0;
    int _saidNext = 0;
};

struct FrameWarpCamera
{
    float Right[3] {};
    float Up[3] {};
    float Forward[3] {};
};

// CPU side of the native Frame Warp: builds the per-frame rotation matrices from the game's camera axes and the
// mouse movement since the frame's simulation start. Every rotation is expressed in camera view space
// (x right, y up, z forward); the world up axis is learned in that space from how the camera turns, so the
// result does not depend on the game's world handedness.
class FrameWarpModel
{
  public:
    static constexpr int InputLagCount = 3;

    // Mouse deltas are raw counts: sinceSim since the frame's simulation start and simDelta[lag] between the
    // simulation starts of frameId - lag - 1 and frameId - lag. lagTimestampNs[lag], lagStartCountX/Y[lag] and
    // lagStartValid[lag] describe the simulation start that begins that interval: its timestamp and the running
    // mouse total at that moment (both nanoseconds, valid flag false when the start was not recorded). The model
    // keeps calibration and validation per game frame and hands the presenter a LeadValid batch carrying the
    // baseline counts and axis ratios, so every presented frame can be turned to the mouse total of its own
    // present time. maxWarpPixels (0 = no limit) holds the turn to a view shift of that many pixels at the screen
    // edge. Returns a batch with Valid == 0 when the frame should be shown unmodified. debugMode: 0 normal,
    // 1 identity matrices, 2 fixed 3 degree yaw matrices, 3/4 normal matrices (the swapchain limits them to real
    // or generated frames).
    WarpBatch Build(uint64_t frameId, int slot, int prevSlot, const FrameWarpCamera& current,
                    const FrameWarpCamera& previous, bool hasPrevious, float vFovRadians, float aspectRatio,
                    uint32_t screenWidth, uint32_t screenHeight, int32_t mouseSinceSimX, int32_t mouseSinceSimY,
                    const int32_t simDeltaX[InputLagCount], const int32_t simDeltaY[InputLagCount],
                    const uint64_t lagTimestampNs[InputLagCount], const int32_t lagStartCountX[InputLagCount],
                    const int32_t lagStartCountY[InputLagCount], const bool lagStartValid[InputLagCount],
                    uint64_t nowNs, int maxGeneratedFrames, float maxDegrees, int maxWarpPixels, int debugMode);

    void Reset();
    // Share of the current lag's camera rotation the mouse explains, 0 while there is not enough movement
    float Fit() const;

  private:
    WarpBatch Reject(const WarpBatch& batch, uint64_t frameId, const char* reason, int32_t mouseX, int32_t mouseY);

    FrameWarpAxisEstimate _yawAxis[InputLagCount];
    FrameWarpAxisEstimate _pitchAxis[InputLagCount];
    // Direction of the world up axis in camera local space (local up, local forward); the world up axis is where
    // mouse turns around, so it is tilted by the camera pitch instead of following the camera's local up
    double _yawDirY = 1.0;
    double _yawDirZ = 0.0;
    double _lagResidual[InputLagCount] {};
    double _lagEnergy = 0.0;
    int _lag = 0;

    uint64_t _lastFrameId = UINT64_MAX;
    uint64_t _lastLogFrame = 0;
    uint64_t _lastDiagFrame = 0;
    bool _diagPending = true;
    int _lastDebug = 0;
    uint32_t _lastValid = 0;
    const char* _lastReason = nullptr;
};

// What one presented frame's warp was, for the presenter's log
struct FrameWarpPresent
{
    float Matrix[9] {};       // rotation taking the target camera's view ray to the frame's source view ray
    float BackMatrix[9] { 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f }; // generated frame view -> real frame view
    float RotationDeg = 0.0f; // applied turn after the limit
    float RawDeg = 0.0f;      // turn before the limit
    int32_t CountsX = 0;      // mouse counts since the batch camera's simulation start, at the present time
    int32_t CountsY = 0;
    bool Clamped = false;
    // Camera basis of the frame the warp samples (the real frame's camera, or the generated frame's interpolated
    // camera for generated frames), world space
    float CameraRight[3] {};
    float CameraUp[3] {};
    float CameraForward[3] {};
};

// Matrix for one presented frame of a LeadValid batch: cumulativeX/Y is the running mouse total at the frame's
// present time (same counter as WarpBatch::LeadBase). The target camera is the game frame's camera advanced by
// the mouse counts since its simulation start; a generated frame adds its own place in the game frame's turn
// back so that its picture keeps the camera interpolation while the lead moves it forward. Returns false when
// the frame should be shown unmodified (no turn at all).
bool FrameWarpPresentMatrix(const WarpBatch& batch, int frameIndex, int generated, uint32_t cumulativeX,
                            uint32_t cumulativeY, FrameWarpPresent& out);
