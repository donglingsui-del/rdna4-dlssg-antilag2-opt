#include "amdnr_common.hlsl"

// AMDNR Native Frame Warp reprojection, graphics variant writing the back buffer.
// Latched rotation comes from the CPU in the constant buffer (Latched[k] in the compute original).

Texture2D<float3> Hudless : register(t0);
Texture2D<float3> PresentCopy : register(t1);
Texture2D<float3> FakePresent : register(t3);
Texture2D<float4> UiMaskTex : register(t10);
Texture2D<float> HudBand : register(t11);
TextureCube<float3> CacheColor : register(t8);
TextureCube<float2> CacheGeo : register(t9);

SamplerState LinearClampSampler : register(s0);
SamplerState BilinearClampSampler : register(s1);

struct VSOutput
{
    float4 Position : SV_Position;
    float2 UV : TEXCOORD0;
};

float Bayer4x4(uint2 p)
{
    static const float4x4 bayer =
    {
        0.0f / 16.0f, 8.0f / 16.0f, 2.0f / 16.0f, 10.0f / 16.0f,
        12.0f / 16.0f, 4.0f / 16.0f, 14.0f / 16.0f, 6.0f / 16.0f,
        3.0f / 16.0f, 11.0f / 16.0f, 1.0f / 16.0f, 9.0f / 16.0f,
        15.0f / 16.0f, 7.0f / 16.0f, 13.0f / 16.0f, 5.0f / 16.0f
    };

    return bayer[p.y & 3][p.x & 3];
}

float HashNoise(uint2 p)
{
    uint n = p.x * 374761393u + p.y * 668265263u;
    n = (n ^ (n >> 13u)) * 1274126177u;
    n ^= n >> 16u;

    return n * (1.0f / 4294967295.0f);
}

float SampleCache(float3 dir, out float3 color)
{
    color = 0.0f;

    if (CacheEnabled == 0)
        return 0.0f;

    float2 geo = CacheGeo.SampleLevel(BilinearClampSampler, dir, 0.0f);

    if (geo.y < 0.01f)
        return 0.0f;

    color = CacheColor.SampleLevel(BilinearClampSampler, dir, 0.0f) / geo.y;

    return smoothstep(0.0f, 0.3f, geo.y);
}

float3 SourcePoint(float2 uv)
{
    float3 color;

    if (FakeFrame == 1)
        color = FakePresent.SampleLevel(LinearClampSampler, uv, 0.0f);
    else
        color = Hudless.SampleLevel(LinearClampSampler, uv, 0.0f);

    return color;
}

float3 SourceBilinear(float2 uv)
{
    float3 color;

    if (FakeFrame == 1)
        color = FakePresent.SampleLevel(BilinearClampSampler, uv, 0.0f);
    else
        color = Hudless.SampleLevel(BilinearClampSampler, uv, 0.0f);

    return color;
}

float3 RayFromUV(float2 uv)
{
    float2 ndc = uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
    return float3(ndc * float2(TanHalfFovX, TanHalfFovY), 1.0f);
}

bool ProjectRay(float3 ray, out float2 uv)
{
    uv = 0.0f;

    if (ray.z <= 0.00001f)
        return false;

    float2 ndc = (ray.xy / ray.z) * float2(InvTanHalfFovX, InvTanHalfFovY);
    uv = ndc * float2(0.5f, -0.5f) + 0.5f;
    return true;
}

// realOnly: sample the real frame's HUD-less picture even on generated frames (fakePresent carries its own HUD)
float3 SoftEdge(float2 src, bool realOnly)
{
    const float2 px = float2(ScreenWidth, ScreenHeight);
    const float2 halfPx = 0.5f / px;
    const float2 inside = clamp(src, halfPx, 1.0f - halfPx);

    float2 beyond = (src - inside) * px;
    float d = length(beyond);
    float2 inward = -beyond / max(d, 0.001f);
    float2 along = float2(-inward.y, inward.x);
    float spread = min(4.0f + 0.6f * d, 192.0f);

    float3 color = 0.0f;
    float total = 0.0f;

    [unroll]
    for (int i = -3; i <= 3; ++i)
    {
        [unroll]
        for (int j = 0; j < 3; ++j)
        {
            float2 q = inside + (along * (float(i) * spread / 3.0f) + inward * (float(j) * spread * 0.5f + 0.5f)) / px;
            q = clamp(q, halfPx, 1.0f - halfPx);

            float w = 1.0f / (1.0f + 0.25f * float(i * i) + float(j));

            float3 sampled = realOnly ? Hudless.SampleLevel(BilinearClampSampler, q, 0.0f) : SourceBilinear(q);
            color += sampled * w;
            total += w;
        }
    }

    return color / total;
}

float CacheCoverage(float2 beyond, float2 along)
{
    float coverage = 1.0f;

    [unroll]
    for (int i = -2; i <= 2; ++i)
    {
        float3 ray = RayFromUV(beyond + along * (float(i) * 0.5f * DitherWidthPx));
        float3 dir = normalize(ray.x * CameraRight.xyz + ray.y * CameraUp.xyz + ray.z * CameraForward.xyz);

        float3 color;
        coverage = min(coverage, SampleCache(dir, color));
    }

    return smoothstep(0.5f, 1.0f, coverage);
}

// Real frame HUD-less picture for the world direction of the target ray (generated frames replace the baked HUD
// there). If the real frame does not reach that direction either (a very fast flick), soften its edge and mix with
// the direction cache
float3 RealFill(float2 realUv, bool realOk, float3 worldDir)
{
    if (realOk)
        return Hudless.SampleLevel(LinearClampSampler, realUv, 0.0f);

    float3 cacheColor;
    float cacheWeight = SampleCache(worldDir, cacheColor);
    return lerp(SoftEdge(realUv, true), cacheColor, cacheWeight);
}

// What stands in where the warped source has no sample or sits on HUD (never the unturned current picture): on
// generated frames the next real frame, on real frames the frame's own softened edge, both mixed with the cache
float3 NormalBackground(float2 src, float2 realUv, bool realOk, float3 worldDir)
{
    if (FakeFrame == 1)
        return RealFill(realUv, realOk, worldDir);

    float3 cacheColor;
    float cacheWeight = SampleCache(worldDir, cacheColor);
    return lerp(SoftEdge(src, true), cacheColor, cacheWeight);
}

// Diagnosis edge modes (0 green zones, 1 stretch edge, 4 soft edge) and the normal background for the others
float3 EdgeBackground(float2 src, float2 realUv, bool realOk, float3 worldDir)
{
    if (EdgeMode == 0)
    {
        float3 cacheColor;
        float cacheWeight = SampleCache(worldDir, cacheColor);
        cacheColor = lerp(cacheColor, float3(0.0f, 0.3f, 1.0f), 0.3f);
        return lerp(float3(0.0f, 1.0f, 0.0f), cacheColor, cacheWeight);
    }

    if (EdgeMode == 1)
    {
        float3 cacheColor;
        float cacheWeight = SampleCache(worldDir, cacheColor);
        return lerp(SourcePoint(saturate(src)), cacheColor, cacheWeight);
    }

    if (EdgeMode == 4)
    {
        float3 cacheColor;
        float cacheWeight = SampleCache(worldDir, cacheColor);
        return lerp(SoftEdge(src, false), cacheColor, cacheWeight);
    }

    return NormalBackground(src, realUv, realOk, worldDir);
}

float4 PSMain(VSOutput input) : SV_Target
{
    uint2 pixelCoord = uint2(input.Position.xy);

    if (pixelCoord.x >= ScreenWidth || pixelCoord.y >= ScreenHeight)
        return float4(0.0f, 0.0f, 0.0f, 1.0f);

    float2 uv = (float2(pixelCoord) + 0.5f) * float2(InvScreenWidth, InvScreenHeight);

    // HUD mask: the game's own UI layer alpha is clean (0 on the scene, 0.33 on the translucent panel, 1 solid).
    // Without it fall back to the HUD-less difference, which is noisy on fine detail but works while UI is missing
    float uiMask = 0.0f;

    if (HudMaskFlags.x > 0.5f)
    {
        float alpha = UiMaskTex.Load(int3(pixelCoord, 0)).a;
        uiMask = smoothstep(UiDiffThreshold, UiDiffThreshold * 2.0f, alpha);
    }
    else
    {
        float3 hudLess = Hudless.Load(int3(pixelCoord, 0));
        float3 present = PresentCopy.Load(int3(pixelCoord, 0));
        float3 diff = abs(hudLess - present);
        uiMask = smoothstep(HudDiffThreshold, HudDiffThreshold * 2.0f, max(diff.x, max(diff.y, diff.z)));
    }

    const float3 pink = float3(1.0, 0.4, 0.6);

    float3 sourceRay = RayFromUV(uv);
    sourceRay = sourceRay.x * ReprojectionRow0.xyz + sourceRay.y * ReprojectionRow1.xyz + sourceRay.z * ReprojectionRow2.xyz;

    float2 src;
    bool valid = ProjectRay(sourceRay, src);

    // The same target ray in the real frame's view: where the generated frame has no source (or carries its own
    // HUD), the real frame shows that world direction without HUD. Identity on real frames
    float3 realRay = sourceRay.x * BackTurnRow0.xyz + sourceRay.y * BackTurnRow1.xyz + sourceRay.z * BackTurnRow2.xyz;
    float2 realUv;
    bool realOk = ProjectRay(realRay, realUv) && all(realUv >= 0.0f) && all(realUv <= 1.0f);

    float3 worldDir = normalize(sourceRay.x * CameraRight.xyz + sourceRay.y * CameraUp.xyz + sourceRay.z * CameraForward.xyz);

    float3 reprojectedGame = 0.0f;

    if (!valid)
    {
        reprojectedGame = EdgeBackground(src, realUv, realOk, worldDir);
    }
    else if (all(src >= 0.0f) && all(src <= 1.0f))
    {
        // Generated frames carry an interpolated screen space HUD. Where the sample lands on or near a screen
        // position the real frame has HUD on (the per batch band mask, already widened for moving UI elements),
        // take the real frame's HUD-less picture from the same world direction instead of dragging that HUD along
        bool band = false;

        if (FakeFrame == 1)
            band = HudBand.SampleLevel(LinearClampSampler, src, 0.0f) > 0.02f;

        if (band)
            reprojectedGame = RealFill(realUv, realOk, worldDir);
        else
            reprojectedGame = SourcePoint(src);

        if (EdgeMode == 2 || EdgeMode == 3)
        {
            float distLeft = (src.x < uv.x) ? src.x * ScreenWidth : DitherWidthPx;
            float distRight = (src.x > uv.x) ? (1.0f - src.x) * ScreenWidth : DitherWidthPx;
            float distTop = (src.y < uv.y) ? src.y * ScreenHeight : DitherWidthPx;
            float distBottom = (src.y > uv.y) ? (1.0f - src.y) * ScreenHeight : DitherWidthPx;

            float edgeDistancePx = min(min(distLeft, distRight), min(distTop, distBottom));
            float projectedProbability = smoothstep(0.0f, DitherWidthPx, edgeDistancePx);

            if (edgeDistancePx < DitherWidthPx && CacheEnabled != 0)
            {
                const float past = 0.125f * DitherWidthPx;

                float2 beyond = src;
                float2 along;
                if (edgeDistancePx == distLeft)
                {
                    beyond.x = -past * InvScreenWidth;
                    along = float2(0.0f, InvScreenHeight);
                }
                else if (edgeDistancePx == distRight)
                {
                    beyond.x = 1.0f + past * InvScreenWidth;
                    along = float2(0.0f, InvScreenHeight);
                }
                else if (edgeDistancePx == distTop)
                {
                    beyond.y = -past * InvScreenHeight;
                    along = float2(InvScreenWidth, 0.0f);
                }
                else
                {
                    beyond.y = 1.0f + past * InvScreenHeight;
                    along = float2(InvScreenWidth, 0.0f);
                }

                projectedProbability = lerp(projectedProbability, 1.0f, CacheCoverage(beyond, along));
            }

            float pattern = EdgeMode == 2 ? Bayer4x4(pixelCoord) : HashNoise(pixelCoord);

            // Near the source edge fade to the same fill that stands in for the missing source, so the unturned
            // current picture is never kept on screen
            if (pattern >= projectedProbability)
                reprojectedGame = NormalBackground(src, realUv, realOk, worldDir);
        }
    }
    else
    {
        reprojectedGame = EdgeBackground(src, realUv, realOk, worldDir);
    }

    float3 composedImage = reprojectedGame;

    // Only HUD pixels need the real frame's picture with the HUD on top; the rest never loads it
    if (uiMask > 0.0f)
    {
        float3 present = PresentCopy.Load(int3(pixelCoord, 0));
        composedImage = lerp(reprojectedGame, present, uiMask);
    }

    if (FakeFrame == 1 && EdgeMode == 0)
        composedImage = lerp(composedImage, pink, uv.x < 0.02);

    float3 finalColor = lerp(composedImage, pink, uiMask * 0.6f * ShowStaticElements);
    return float4(finalColor, 1.0f);
}
