#include "pch.h"
#include "FrameWarp.h"

#include <algorithm>
#include <cmath>

std::atomic<int> WarpModeOverride { -1 };

namespace
{
constexpr double kPi = 3.14159265358979323846;

struct Mat3
{
    double m[3][3] {};
};

Mat3 Identity()
{
    Mat3 r;
    r.m[0][0] = r.m[1][1] = r.m[2][2] = 1.0;
    return r;
}

Mat3 Multiply(const Mat3& a, const Mat3& b)
{
    Mat3 r;
    for (int i = 0; i < 3; i++)
    {
        for (int j = 0; j < 3; j++)
        {
            double sum = 0.0;
            for (int k = 0; k < 3; k++)
                sum += a.m[i][k] * b.m[k][j];
            r.m[i][j] = sum;
        }
    }
    return r;
}

Mat3 Transpose(const Mat3& a)
{
    Mat3 r;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            r.m[i][j] = a.m[j][i];
    return r;
}

double Determinant(const Mat3& a)
{
    return a.m[0][0] * (a.m[1][1] * a.m[2][2] - a.m[1][2] * a.m[2][1]) -
           a.m[0][1] * (a.m[1][0] * a.m[2][2] - a.m[1][2] * a.m[2][0]) +
           a.m[0][2] * (a.m[1][0] * a.m[2][1] - a.m[1][1] * a.m[2][0]);
}

// Axis * angle of a rotation matrix (column vector convention)
bool LogRotation(const Mat3& r, double out[3])
{
    const double trace = r.m[0][0] + r.m[1][1] + r.m[2][2];
    const double angle = std::acos(std::clamp((trace - 1.0) * 0.5, -1.0, 1.0));

    if (!std::isfinite(angle) || Determinant(r) < 0.5)
        return false;

    if (angle < 1e-6)
    {
        out[0] = 0.5 * (r.m[2][1] - r.m[1][2]);
        out[1] = 0.5 * (r.m[0][2] - r.m[2][0]);
        out[2] = 0.5 * (r.m[1][0] - r.m[0][1]);
        return true;
    }

    // Near 180 degrees the axis is not usable as a camera delta
    if (angle > kPi - 1e-3)
        return false;

    const double k = angle / (2.0 * std::sin(angle));
    out[0] = k * (r.m[2][1] - r.m[1][2]);
    out[1] = k * (r.m[0][2] - r.m[2][0]);
    out[2] = k * (r.m[1][0] - r.m[0][1]);
    return true;
}

Mat3 ExpRotation(const double r[3])
{
    const double angle = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    Mat3 m = Identity();

    if (angle < 1e-9)
    {
        m.m[0][1] = -r[2];
        m.m[0][2] = r[1];
        m.m[1][0] = r[2];
        m.m[1][2] = -r[0];
        m.m[2][0] = -r[1];
        m.m[2][1] = r[0];
        return m;
    }

    const double x = r[0] / angle;
    const double y = r[1] / angle;
    const double z = r[2] / angle;
    const double s = std::sin(angle);
    const double c = std::cos(angle);
    const double t = 1.0 - c;

    m.m[0][0] = c + x * x * t;
    m.m[0][1] = x * y * t - z * s;
    m.m[0][2] = x * z * t + y * s;
    m.m[1][0] = y * x * t + z * s;
    m.m[1][1] = c + y * y * t;
    m.m[1][2] = y * z * t - x * s;
    m.m[2][0] = z * x * t - y * s;
    m.m[2][1] = z * y * t + x * s;
    m.m[2][2] = c + z * z * t;
    return m;
}

bool Orthonormalize(const float right[3], const float up[3], const float forward[3], Mat3& out)
{
    auto finite = [](const float v[3])
    {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
    };

    if (!finite(right) || !finite(up) || !finite(forward))
        return false;

    auto length = [](const float v[3])
    {
        return std::sqrt((double) v[0] * v[0] + (double) v[1] * v[1] + (double) v[2] * v[2]);
    };

    const double lr = length(right);
    const double lu = length(up);
    const double lf = length(forward);

    if (lr < 1e-4 || lu < 1e-4 || lf < 1e-4)
        return false;

    double r[3] = { right[0] / lr, right[1] / lr, right[2] / lr };
    double u[3] = { up[0] / lu, up[1] / lu, up[2] / lu };
    double f[3] = { forward[0] / lf, forward[1] / lf, forward[2] / lf };

    auto dot = [](const double a[3], const double b[3])
    {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    };

    auto subMul = [](double a[3], const double b[3], double s)
    {
        for (int i = 0; i < 3; i++)
            a[i] -= b[i] * s;
    };

    auto normalize = [](double a[3])
    {
        const double l = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        if (l < 1e-6)
            return false;
        for (int i = 0; i < 3; i++)
            a[i] /= l;
        return true;
    };

    // The axes have to describe a camera already (unit and near orthogonal), not some other data
    if (std::fabs(dot(r, f)) > 0.15 || std::fabs(dot(u, f)) > 0.15 || std::fabs(dot(r, u)) > 0.15)
        return false;

    subMul(r, f, dot(r, f));
    if (!normalize(r))
        return false;

    subMul(u, f, dot(u, f));
    subMul(u, r, dot(u, r));
    if (!normalize(u))
        return false;

    for (int i = 0; i < 3; i++)
    {
        out.m[i][0] = r[i];
        out.m[i][1] = u[i];
        out.m[i][2] = f[i];
    }

    return true;
}

void StoreMatrixRows(const Mat3& m, float out[9])
{
    for (int row = 0; row < 3; row++)
        for (int col = 0; col < 3; col++)
            out[row * 3 + col] = static_cast<float>(m.m[row][col]);
}
} // namespace

bool FrameWarpPresentMatrix(const WarpBatch& batch, int frameIndex, int generated, uint32_t cumulativeX,
                            uint32_t cumulativeY, FrameWarpPresent& out)
{
    out = FrameWarpPresent {};

    // generated is the number of generated frames in front of the real one in this present (0 = real frame only)
    const int total = generated >= 0 ? generated : static_cast<int>(batch.Generated);

    if (batch.Valid == 0 || batch.LeadValid == 0 || frameIndex < 0 || frameIndex > total)
        return false;

    const int32_t dx = static_cast<int32_t>(cumulativeX - static_cast<uint32_t>(batch.LeadBaseX));
    const int32_t dy = static_cast<int32_t>(cumulativeY - static_cast<uint32_t>(batch.LeadBaseY));

    out.CountsX = dx;
    out.CountsY = dy;

    const double yaw = static_cast<double>(batch.LeadYawRatio) * static_cast<double>(dx);
    const double pitch = static_cast<double>(batch.LeadPitchRatio) * static_cast<double>(dy);
    double lead[3] = { pitch, yaw * static_cast<double>(batch.LeadYawDirY), yaw * static_cast<double>(batch.LeadYawDirZ) };
    const double leadMagnitude = std::sqrt(lead[0] * lead[0] + lead[1] * lead[1] + lead[2] * lead[2]);

    // Keep the exponent well away from half a turn; the final limit is far smaller anyway
    if (leadMagnitude > kPi * 0.75)
    {
        const double keep = kPi * 0.75 / leadMagnitude;

        for (int i = 0; i < 3; i++)
            lead[i] *= keep;
    }

    const Mat3 leadMatrix = ExpRotation(lead);
    Mat3 m = leadMatrix;

    if (frameIndex < total)
    {
        // The generated frame sits at (frameIndex + 1) / (total + 1) of the turn from the previous game frame to
        // this one, so R_source^T R_N = Exp((1 - t) * FrameTurn): its own camera catches up to this game frame
        // while the lead moves it on to the mouse total at its present time
        const double t = static_cast<double>(frameIndex + 1) / static_cast<double>(total + 1);
        const double back = 1.0 - t;
        const double turn[3] = { back * batch.FrameTurn[0], back * batch.FrameTurn[1], back * batch.FrameTurn[2] };
        m = Multiply(ExpRotation(turn), leadMatrix);
    }

    double rotation[3] {};

    if (!LogRotation(m, rotation))
        return false;

    double magnitude = std::sqrt(rotation[0] * rotation[0] + rotation[1] * rotation[1] + rotation[2] * rotation[2]);
    out.RawDeg = static_cast<float>(magnitude * 180.0 / kPi);

    const double limit = batch.LeadLimitRad > 0.0f ? static_cast<double>(batch.LeadLimitRad) : kPi * 0.75;

    if (magnitude > limit)
    {
        const double scale = limit / magnitude;

        for (int i = 0; i < 3; i++)
            rotation[i] *= scale;

        magnitude = limit;
        out.Clamped = true;
    }

    if (magnitude < 2.5e-4)
        return false;

    StoreMatrixRows(ExpRotation(rotation), out.Matrix);
    out.RotationDeg = static_cast<float>(magnitude * 180.0 / kPi);

    // Back turn: view of a generated frame -> view of the real game frame R_N * Exp(-(1 - t) * FrameTurn),
    // identity on the real frame
    const bool generatedFrame = frameIndex < total;
    Mat3 back = Identity();

    if (generatedFrame)
    {
        const double t = static_cast<double>(frameIndex + 1) / static_cast<double>(total + 1);
        const double backTurn[3] = { -(1.0 - t) * batch.FrameTurn[0], -(1.0 - t) * batch.FrameTurn[1],
                                     -(1.0 - t) * batch.FrameTurn[2] };
        back = ExpRotation(backTurn);
        StoreMatrixRows(back, out.BackMatrix);
    }

    // Camera basis of the frame whose pixels are sampled: the game frame itself, or the generated frame's
    // interpolated camera R_gen = R_N * back
    if (!generatedFrame || batch.CameraValid == 0)
    {
        for (int i = 0; i < 3; i++)
        {
            out.CameraRight[i] = batch.CameraRight[i];
            out.CameraUp[i] = batch.CameraUp[i];
            out.CameraForward[i] = batch.CameraForward[i];
        }
    }
    else
    {
        Mat3 basis;
        for (int row = 0; row < 3; row++)
        {
            basis.m[row][0] = batch.CameraRight[row];
            basis.m[row][1] = batch.CameraUp[row];
            basis.m[row][2] = batch.CameraForward[row];
        }
        const Mat3 gen = Multiply(basis, back);
        for (int row = 0; row < 3; row++)
        {
            out.CameraRight[row] = static_cast<float>(gen.m[row][0]);
            out.CameraUp[row] = static_cast<float>(gen.m[row][1]);
            out.CameraForward[row] = static_cast<float>(gen.m[row][2]);
        }
    }

    return true;
}

void FrameWarpAxisEstimate::Reset() { *this = FrameWarpAxisEstimate {}; }

void FrameWarpAxisEstimate::Judge(double counts, double angle)
{
    const double told = _ratio * counts;
    const double off = std::fabs(angle - told);
    // 1.5 counts of slack plus 10 percent of the predicted turn
    const double within = 1.5 * std::fabs(_ratio) + 0.1 * std::fabs(told);

    _saidCounts[_saidNext] = counts;
    _saidAngles[_saidNext] = angle;
    _saidNext = (_saidNext + 1) % HistorySize;
    _saidCount = std::min(HistorySize, _saidCount + 1);

    int verdict = off <= within ? 1 : -1;

    if (verdict < 0 && std::fabs(angle) < 1e-5)
    {
        // The camera stood still, so this frame says nothing about the mouse
        _saidCount = _saidNext = 0;
    }
    else if (verdict < 0 && off <= within + 0.0087)
    {
        // A small miss within camera sway (head bob, recoil) only counts against the estimate when the recent
        // frames together disagree with it
        verdict = 0;

        if (_saidCount >= 8)
        {
            double both = 0.0;
            double square = 0.0;

            for (int i = 0; i < _saidCount; i++)
            {
                const double t = _ratio * _saidCounts[i];
                both += t * _saidAngles[i];
                square += t * t;
            }

            const double fit = square > 0.0 ? both / square : 1.0;
            double left = 0.0;

            for (int i = 0; i < _saidCount; i++)
            {
                const double rest = _saidAngles[i] - fit * _ratio * _saidCounts[i];
                left += rest * rest;
            }

            const double unsure = square > 0.0 ? std::sqrt(left / ((_saidCount - 1) * square)) : 0.0;

            if (std::fabs(fit - 1.0) > std::max(0.15, 3.5 * unsure))
                verdict = -1;
        }
    }

    if (verdict > 0)
        _trust = std::min(TrustMost, _trust + 1);

    if (verdict < 0)
        _trust = std::max(0, _trust - TrustCut);
}

void FrameWarpAxisEstimate::Observe(double counts, double angle)
{
    if (!std::isfinite(angle))
        return;

    if (counts == 0.0)
    {
        // Turned by something else: a cutscene, a pad, a vehicle
        if (std::fabs(angle) > 0.01)
            _trust = std::max(0, _trust - TrustCut);
        return;
    }

    if (_known)
        Judge(counts, angle);

    if (std::fabs(counts) < 6.0 || std::fabs(counts) > 4000.0)
        return;

    _window[_next] = angle / counts;
    _next = (_next + 1) % WindowSize;
    _count = std::min(WindowSize, _count + 1);

    if (_count < 8)
        return;

    double sorted[WindowSize];
    std::copy(_window, _window + _count, sorted);
    std::sort(sorted, sorted + _count);

    const double middle = sorted[_count / 2];
    int agree = 0;

    for (int i = 0; i < _count; i++)
    {
        if (std::fabs(sorted[i] - middle) <= 0.15 * std::fabs(middle))
            agree++;
    }

    // A middle of nothing: the mouse moves something that is not the camera, like a menu pointer
    if (std::fabs(middle) > 2e-5 && agree * 10 >= _count * 6)
    {
        _ratio = std::clamp(middle, -0.1, 0.1);
        _known = true;
    }
}

void FrameWarpModel::Reset()
{
    for (int lag = 0; lag < InputLagCount; lag++)
    {
        _yawAxis[lag].Reset();
        _pitchAxis[lag].Reset();
        _lagResidual[lag] = 0.0;
    }

    _yawDirY = 1.0;
    _yawDirZ = 0.0;
    _lagEnergy = 0.0;
    _lag = 0;
    _lastFrameId = UINT64_MAX;
    _lastLogFrame = 0;
    _lastDiagFrame = 0;
    _diagPending = true;
    _lastDebug = 0;
    _lastValid = 0;
    _lastReason = nullptr;
}

float FrameWarpModel::Fit() const
{
    if (!(_lagEnergy > 1e-6))
        return 0.0f;

    return static_cast<float>(std::clamp(1.0 - _lagResidual[_lag] / _lagEnergy, -1.0, 1.0));
}

WarpBatch FrameWarpModel::Reject(const WarpBatch& batch, uint64_t frameId, const char* reason, int32_t mouseX,
                                 int32_t mouseY)
{
    const uint64_t since = frameId - _lastLogFrame;

    if (_lastLogFrame == 0 || since >= 900 || (reason != _lastReason && since >= 60))
    {
        const auto& yaw = _yawAxis[_lag];
        const auto& pitch = _pitchAxis[_lag];

        LOG_INFO("Frame Warp: off ({}), frame {}, lag {}, mouse ({}, {}), yaw {:.5f} rad/count ({}), pitch {:.5f} "
                 "rad/count ({}), fit {:.2f}",
                 reason, frameId, _lag, mouseX, mouseY, yaw.Ratio(), yaw.Known() ? "known" : "unknown",
                 pitch.Ratio(), pitch.Known() ? "known" : "unknown", Fit());

        _lastReason = reason;
        _lastValid = 0;
        _lastLogFrame = frameId;
    }

    return batch;
}

WarpBatch FrameWarpModel::Build(uint64_t frameId, int slot, int prevSlot, const FrameWarpCamera& current,
                                const FrameWarpCamera& previous, bool hasPrevious, float vFovRadians,
                                float aspectRatio, uint32_t screenWidth, uint32_t screenHeight, int32_t mouseSinceSimX,
                                int32_t mouseSinceSimY, const int32_t simDeltaX[InputLagCount],
                                const int32_t simDeltaY[InputLagCount], const uint64_t lagTimestampNs[InputLagCount],
                                const int32_t lagStartCountX[InputLagCount], const int32_t lagStartCountY[InputLagCount],
                                const bool lagStartValid[InputLagCount], uint64_t nowNs, int maxGeneratedFrames,
                                float maxDegrees, int maxWarpPixels, int debugMode)
{
    WarpBatch batch {};

    const int debug = std::clamp(debugMode, 0, 4);
    const bool fovValid = std::isfinite(vFovRadians) && vFovRadians > 0.01f && vFovRadians < 3.0f;
    const float aspect = (std::isfinite(aspectRatio) && aspectRatio > 0.1f && aspectRatio < 10.0f)
                             ? aspectRatio
                             : (screenHeight > 0 ? static_cast<float>(screenWidth) / static_cast<float>(screenHeight)
                                                 : 1.0f);
    const int generated = std::clamp(maxGeneratedFrames, 0, static_cast<int>(WarpMaxGeneratedFrames));

    auto fillBatch = [&](float vFov)
    {
        const float tanHalfFovY = std::tan(vFov * 0.5f);
        const float tanHalfFovX = tanHalfFovY * aspect;

        batch.Valid = 1;
        batch.Generated = static_cast<uint32_t>(generated);
        batch.ScreenWidth = screenWidth;
        batch.ScreenHeight = screenHeight;
        batch.TanHalfFovY = tanHalfFovY;
        batch.TanHalfFovX = tanHalfFovX;
        batch.InvTanHalfFovY = 1.0f / tanHalfFovY;
        batch.InvTanHalfFovX = 1.0f / tanHalfFovX;
        batch.FrameId = frameId;
    };

    // Debug modes 1 and 2 do not depend on the camera or mouse data at all, so the warp pass can be checked
    // even when the game's inputs look wrong
    if (debug == 1 || debug == 2)
    {
        const float vFov = fovValid ? vFovRadians : 1.0f;
        fillBatch(vFov);

        Mat3 m = Identity();
        if (debug == 2)
        {
            const double fixed[3] = { 0.0, 3.0 * kPi / 180.0, 0.0 };
            m = ExpRotation(fixed);
        }

        for (int k = 0; k < generated; k++)
            StoreMatrixRows(m, batch.GeneratedMatrix[k]);

        StoreMatrixRows(m, batch.RealMatrix);

        const uint64_t since = frameId - _lastLogFrame;

        if (_lastLogFrame == 0 || since >= 900 || _lastDebug != debug)
        {
            const float* r = batch.RealMatrix;
            LOG_INFO("Frame Warp: debug {} ({}), frame {}, size {}x{}, fov {:.1f} deg, aspect {:.3f}, M [{:.3f} "
                     "{:.3f} {:.3f}; {:.3f} {:.3f} {:.3f}; {:.3f} {:.3f} {:.3f}]",
                     debug, debug == 1 ? "identity" : "fixed 3 deg yaw", frameId, screenWidth, screenHeight,
                     vFov * 180.0f / static_cast<float>(kPi), aspect, r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7],
                     r[8]);
            _lastDebug = debug;
            _lastLogFrame = frameId;
            _lastValid = 1;
            _lastReason = nullptr;
        }

        return batch;
    }

    // Consecutive game frames only, a skipped frame or a cut has no usable camera delta
    const bool consecutive = hasPrevious && _lastFrameId != UINT64_MAX && frameId == _lastFrameId + 1;
    _lastFrameId = frameId;

    if (!consecutive || screenWidth == 0 || screenHeight == 0 || !fovValid)
        return Reject(batch, frameId, "frame, size or fov invalid", mouseSinceSimX, mouseSinceSimY);

    Mat3 cur;
    Mat3 prev;

    if (!Orthonormalize(current.Right, current.Up, current.Forward, cur) ||
        !Orthonormalize(previous.Right, previous.Up, previous.Forward, prev))
    {
        return Reject(batch, frameId, "camera axes invalid", mouseSinceSimX, mouseSinceSimY);
    }

    // Dprev maps a current view ray to the previous view ray; it is also the camera's local rotation prev -> cur
    const Mat3 dPrev = Multiply(Transpose(prev), cur);
    double rotation[3] {};

    if (!LogRotation(dPrev, rotation))
        return Reject(batch, frameId, "camera rotation invalid", mouseSinceSimX, mouseSinceSimY);

    const double angle = std::sqrt(rotation[0] * rotation[0] + rotation[1] * rotation[1] + rotation[2] * rotation[2]);

    // How far the view may shift at the screen edge: the degrees limit and the optional pixel limit
    double limitRad = std::clamp(maxDegrees, 1.0f, 30.0f) * kPi / 180.0;

    if (maxWarpPixels > 0 && screenHeight > 0)
    {
        const double tanHalfFovY = std::tan(static_cast<double>(vFovRadians) * 0.5);
        const double pixelRad =
            std::atan(static_cast<double>(maxWarpPixels) * tanHalfFovY / (static_cast<double>(screenHeight) * 0.5));
        limitRad = std::min(limitRad, pixelRad);
    }

    const double limitDeg = limitRad * 180.0 / kPi;
    const double camAngleDeg = angle * 180.0 / kPi;
    const double rotDeg[3] = { rotation[0] * 180.0 / kPi, rotation[1] * 180.0 / kPi, rotation[2] * 180.0 / kPi };

    double score[InputLagCount] {};
    int32_t diagPredX = 0;
    int32_t diagPredY = 0;
    double diagPredYawDeg = 0.0;
    double diagPredPitchDeg = 0.0;
    double diagPredRollDeg = 0.0;
    double diagRealAngleDeg = 0.0;
    double diagGenAngleDeg = 0.0;
    double diagLeadMs = -1.0;
    double diagLeadScale = 1.0;

    auto logDiag = [&](const char* state, bool force)
    {
        if (!force && _lastDiagFrame != 0 && frameId - _lastDiagFrame < 120)
            return;

        const auto& yaw = _yawAxis[_lag];
        const auto& pitch = _pitchAxis[_lag];

        LOG_INFO("Frame Warp: diag frame {}, slot {}, prev {}, {}, cam {:.2f} deg, rot ({:.2f}, {:.2f}, {:.2f}) deg, "
                 "fov {:.1f} deg, aspect {:.3f}, {}x{}, mouse since ({}, {}), sim d0 ({}, {}) d1 ({}, {}) d2 ({}, {}), "
                 "lag {}, lead {:.1f} ms x{:.2f}, cap {:.2f} deg, yaw {:.5f}/{} trust {}, pitch {:.5f}/{} trust {}, yaw "
                 "axis (y {:.3f}, z {:.3f}), fit {:.2f}, scores {:.2f}/{:.2f}/{:.2f}, pred ({}, {}) yaw {:.2f} pitch "
                 "{:.2f} roll {:.2f} deg, real {:.2f} deg, gen1 {:.2f} deg",
                 frameId, slot, prevSlot, state, camAngleDeg, rotDeg[0], rotDeg[1], rotDeg[2],
                 vFovRadians * 180.0 / kPi, aspect, screenWidth, screenHeight, mouseSinceSimX, mouseSinceSimY,
                 simDeltaX[0], simDeltaY[0], simDeltaX[1], simDeltaY[1], simDeltaX[2], simDeltaY[2], _lag,
                 diagLeadMs, diagLeadScale, limitDeg, yaw.Ratio(), yaw.Known() ? "known" : "unknown", yaw.Trust(),
                 pitch.Ratio(), pitch.Known() ? "known" : "unknown", pitch.Trust(), _yawDirY, _yawDirZ, Fit(), score[0],
                 score[1], score[2], diagPredX, diagPredY, diagPredYawDeg, diagPredPitchDeg, diagPredRollDeg,
                 diagRealAngleDeg, diagGenAngleDeg);

        _lastDiagFrame = frameId;
        _diagPending = false;
    };

    // A cut or teleport is not something to warp across, but a fast mouse flick can turn the camera far in one
    // frame too: only a turn the mouse does not account for is a cut
    if (angle > 30.0 * kPi / 180.0)
    {
        const double predicted =
            std::fabs(_yawAxis[_lag].Usable() * static_cast<double>(simDeltaX[0])) +
            std::fabs(_pitchAxis[_lag].Usable() * static_cast<double>(simDeltaY[0]));

        if (predicted < 0.5 * angle)
        {
            logDiag("cut", false);
            return Reject(batch, frameId, "camera cut", mouseSinceSimX, mouseSinceSimY);
        }
    }

    // The camera turns around the world up axis, which in camera space is tilted by the camera pitch: a mouse turn
    // has a roll part too (-yaw * sin(pitch) around local forward). Learn that axis direction from the camera's own
    // turns and project the observed turn onto it, so the calibration measures the whole turn around world up.
    const double turnY = rotation[1];
    const double turnZ = rotation[2];
    const double yawTurn = std::sqrt(turnY * turnY + turnZ * turnZ);

    if (yawTurn > 0.0015)
    {
        int32_t dirCounts = simDeltaX[_lag];
        if (dirCounts == 0)
            dirCounts = simDeltaX[0];

        if (dirCounts != 0 && std::abs(dirCounts) >= 6 && std::abs(dirCounts) <= 4000)
        {
            const double dirSign = dirCounts > 0 ? 1.0 : -1.0;
            const double cy = turnY * dirSign / yawTurn;
            const double cz = turnZ * dirSign / yawTurn;

            // A turn right is around world up with a positive local up part; anything else is not a mouse turn
            if (cy > 0.2)
            {
                _yawDirY = _yawDirY * 0.85 + cy * 0.15;
                _yawDirZ = _yawDirZ * 0.85 + cz * 0.15;
                const double dirLength = std::sqrt(_yawDirY * _yawDirY + _yawDirZ * _yawDirZ);

                if (dirLength > 0.1)
                {
                    _yawDirY /= dirLength;
                    _yawDirZ /= dirLength;
                }
                else
                {
                    _yawDirY = 1.0;
                    _yawDirZ = 0.0;
                }
            }
        }
    }

    const double yawObserved = turnY * _yawDirY + turnZ * _yawDirZ;

    // Learn each axis separately how far a mouse count turns the camera, and for every input lag candidate
    for (int lag = 0; lag < InputLagCount; lag++)
    {
        _yawAxis[lag].Observe(static_cast<double>(simDeltaX[lag]), yawObserved);
        _pitchAxis[lag].Observe(static_cast<double>(simDeltaY[lag]), rotation[0]);
    }

    // Which lag explains the camera rotation best? A lag has to be clearly better to take over, neighbouring lags
    // fit about as well during steady movement
    constexpr double LagDecay = 0.98;
    _lagEnergy =
        _lagEnergy * LagDecay + (rotation[1] * rotation[1] + rotation[2] * rotation[2] + rotation[0] * rotation[0]);

    for (int lag = 0; lag < InputLagCount; lag++)
    {
        const double predYaw = _yawAxis[lag].Ratio() * static_cast<double>(simDeltaX[lag]);
        const double predPitch = _pitchAxis[lag].Ratio() * static_cast<double>(simDeltaY[lag]);
        const double restYawY = rotation[1] - predYaw * _yawDirY;
        const double restYawZ = rotation[2] - predYaw * _yawDirZ;
        const double restPitch = rotation[0] - predPitch;

        _lagResidual[lag] =
            _lagResidual[lag] * LagDecay + restYawY * restYawY + restYawZ * restYawZ + restPitch * restPitch;
        score[lag] =
            _lagEnergy > 1e-6 ? std::clamp(1.0 - _lagResidual[lag] / _lagEnergy, -1.0, 1.0) : 0.0;
    }

    const float fitNow = Fit();

    // A camera that stands still while the mouse moves (a menu, a pause, a cutscene) says nothing about the input
    // lag: drop the old residual so it does not poison the next frames
    if (fitNow < 0.2f && camAngleDeg < 1.0)
    {
        for (int lag = 0; lag < InputLagCount; lag++)
            _lagResidual[lag] = 0.0;

        _lagEnergy = 0.0;
    }

    // Only a frame whose camera actually followed the mouse can tell which lag fits
    if (_lagEnergy > 0.005 && camAngleDeg > 0.3 && fitNow >= 0.6f)
    {
        int best = _lag;

        for (int lag = 0; lag < InputLagCount; lag++)
        {
            if (score[lag] > score[best])
                best = lag;
        }

        if (best != _lag && score[best] > score[_lag] + 0.1)
        {
            LOG_INFO("Frame Warp: input lag {} -> {} (fit {:.2f} -> {:.2f})", _lag, best, score[_lag], score[best]);
            _lag = best;
            _diagPending = true;
        }
    }

    // The camera of this frame only has the input the game had simulated up to _lag simulation starts ago
    int64_t predX = mouseSinceSimX;
    int64_t predY = mouseSinceSimY;

    for (int lag = 0; lag < _lag && lag < InputLagCount; lag++)
    {
        predX += simDeltaX[lag];
        predY += simDeltaY[lag];
    }

    diagPredX = static_cast<int32_t>(predX);
    diagPredY = static_cast<int32_t>(predY);

    const auto& yawAxis = _yawAxis[_lag];
    const auto& pitchAxis = _pitchAxis[_lag];
    const bool anyKnown = yawAxis.Known() || pitchAxis.Known();

    // The simulation start the camera of this frame corresponds to: it only holds the input simulated up to _lag
    // starts ago. The presenter measures the mouse from there to each frame's own present time.
    const uint64_t startNs = lagTimestampNs[_lag];
    bool leadTimeValid = lagStartValid[_lag] && startNs != 0 && nowNs > startNs;

    if (leadTimeValid)
    {
        diagLeadMs = static_cast<double>(nowNs - startNs) / 1.0e6;

        if (diagLeadMs > 200.0)
            leadTimeValid = false;
    }

    // Lead seen at build time: only for the log, the probe gate and the matrix estimate. The presenter recomputes
    // the turn for every presented frame from the mouse total at that frame's own present time.
    double yaw = yawAxis.Usable() * static_cast<double>(predX);
    double pitch = pitchAxis.Usable() * static_cast<double>(predY);

    // In camera space pitch turns around the camera's right axis and yaw around the world up axis
    double leadRotation[3] = { pitch, yaw * _yawDirY, yaw * _yawDirZ };
    double magnitude = std::sqrt(leadRotation[0] * leadRotation[0] + leadRotation[1] * leadRotation[1] +
                                 leadRotation[2] * leadRotation[2]);

    if (magnitude > limitRad && magnitude > 0.0)
    {
        const double scale = limitRad / magnitude;

        for (int i = 0; i < 3; i++)
            leadRotation[i] *= scale;

        yaw *= scale;
        pitch *= scale;
        magnitude = limitRad;
    }

    diagPredYawDeg = yaw * 180.0 / kPi;
    diagPredPitchDeg = pitch * 180.0 / kPi;
    diagPredRollDeg = yaw * _yawDirZ * 180.0 / kPi;

    const char* rejectReason = nullptr;

    if (!anyKnown)
        rejectReason = "calibrating";
    else if (!leadTimeValid)
        rejectReason = "camera time invalid";
    // Fit() is 0 when there is no recent camera motion to compare with (standstill). That has to reject as well:
    // while the camera stands still and the mouse moves a menu pointer or another window, the idle warp used to
    // run on mouse counts alone
    else if (Fit() < 0.5f)
        rejectReason = "camera fit low";

    if (rejectReason != nullptr)
    {
        logDiag(rejectReason, _diagPending);
        return Reject(batch, frameId, rejectReason, mouseSinceSimX, mouseSinceSimY);
    }

    // No mouse turn at build time: the batch still stays valid, so the presenter can turn a frame whose own
    // present time already sees the mouse move; until then every frame's turn comes out too small to warp
    const bool active = magnitude >= 2.5e-4;

    fillBatch(vFovRadians);

    batch.FrameTurn[0] = static_cast<float>(rotation[0]);
    batch.FrameTurn[1] = static_cast<float>(rotation[1]);
    batch.FrameTurn[2] = static_cast<float>(rotation[2]);

    batch.LeadValid = 1;
    batch.LeadLag = static_cast<uint32_t>(_lag);
    batch.LeadBaseX = lagStartCountX[_lag];
    batch.LeadBaseY = lagStartCountY[_lag];
    batch.LeadYawRatio = static_cast<float>(yawAxis.Usable());
    batch.LeadPitchRatio = static_cast<float>(pitchAxis.Usable());
    batch.LeadYawDirY = static_cast<float>(_yawDirY);
    batch.LeadYawDirZ = static_cast<float>(_yawDirZ);
    batch.LeadLimitRad = static_cast<float>(limitRad);
    batch.LeadBuildDeg = static_cast<float>(magnitude * 180.0 / kPi);

    {
        const Mat3 rLead = ExpRotation(leadRotation);

        for (int k = 0; k < generated; k++)
            StoreMatrixRows(rLead, batch.GeneratedMatrix[k]);

        StoreMatrixRows(rLead, batch.RealMatrix);
    }

    diagRealAngleDeg = magnitude * 180.0 / kPi;
    diagGenAngleDeg = diagRealAngleDeg;

    logDiag(active ? "on" : "no mouse turn", _diagPending);

    if (!active)
    {
        const char* reason = "no mouse turn";
        const uint64_t since = frameId - _lastLogFrame;

        if (_lastLogFrame == 0 || since >= 900 || (reason != _lastReason && since >= 60))
        {
            LOG_INFO("Frame Warp: off ({}), frame {}, lag {}, mouse ({}, {}), yaw {:.5f} rad/count ({}), pitch {:.5f} "
                     "rad/count ({}), fit {:.2f}",
                     reason, frameId, _lag, mouseSinceSimX, mouseSinceSimY, yawAxis.Ratio(),
                     yawAxis.Known() ? "known" : "unknown", pitchAxis.Ratio(),
                     pitchAxis.Known() ? "known" : "unknown", Fit());

            _lastReason = reason;
            _lastValid = 0;
            _lastLogFrame = frameId;
        }

        return batch;
    }

    const uint64_t since = frameId - _lastLogFrame;

    if ((_lastValid == 0 && since >= 60) || since >= 900 || _lastLogFrame == 0)
    {
        const float* m = batch.RealMatrix;
        LOG_INFO("Frame Warp: on, generated {}, frame {}, lag {}, lead {:.1f} ms x{:.2f}, cap {:.2f} deg, mouse ({}, "
                 "{}), pred ({}, {}), yaw {:.5f} rad/count (trust {}), pitch {:.5f} rad/count (trust {}), yaw axis (y "
                 "{:.3f}, z {:.3f}), fit {:.2f}, pred yaw {:.2f} pitch {:.2f} roll {:.2f} deg, real {:.2f} deg, gen1 "
                 "{:.2f} deg, fov {:.1f} deg, aspect {:.3f}, tan ({:.3f}, {:.3f}), size {}x{}, M "
                 "[{:.4f} {:.4f} {:.4f}; {:.4f} {:.4f} {:.4f}; {:.4f} {:.4f} {:.4f}]",
                 batch.Generated, frameId, _lag, diagLeadMs, diagLeadScale, limitDeg, mouseSinceSimX, mouseSinceSimY,
                 diagPredX, diagPredY, yawAxis.Ratio(), yawAxis.Trust(), pitchAxis.Ratio(), pitchAxis.Trust(), _yawDirY,
                 _yawDirZ, Fit(), diagPredYawDeg, diagPredPitchDeg, diagPredRollDeg, diagRealAngleDeg,
                 diagGenAngleDeg, vFovRadians * 180.0 / kPi, aspect, batch.TanHalfFovX, batch.TanHalfFovY,
                 screenWidth, screenHeight, m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8]);

        _lastReason = nullptr;
        _lastValid = 1;
        _lastLogFrame = frameId;
    }

    return batch;
}
