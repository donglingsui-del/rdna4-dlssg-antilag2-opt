#include "amdnr_common.hlsl"

// Coarse HUD band mask, raw pass: one texel per 8x8 screen block. Marks blocks whose UI layer alpha (or HUD-less
// difference when no UI layer is available) crosses the mask threshold. Runs on the first warped frame of a batch.

Texture2D<float4> UiMaskTex : register(t10);
Texture2D<float3> Hudless : register(t0);
Texture2D<float3> PresentCopy : register(t1);

RWTexture2D<float> HudBandRaw : register(u3);

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)HudBandDims.x || id.y >= (uint)HudBandDims.y)
        return;

    const bool useUi = HudMaskFlags.x > 0.5f;
    const float threshold = useUi ? UiDiffThreshold : HudDiffThreshold;
    const int2 base = int2(id.xy) * 8;
    float value = 0.0f;

    for (int dy = 0; dy < 8; ++dy)
    {
        for (int dx = 0; dx < 8; ++dx)
        {
            const int2 p = base + int2(dx, dy);

            if (p.x >= (int)ScreenWidth || p.y >= (int)ScreenHeight)
                continue;

            if (useUi)
            {
                value = max(value, UiMaskTex.Load(int3(p, 0)).a);
            }
            else
            {
                const float3 hudless = Hudless.Load(int3(p, 0));
                const float3 present = PresentCopy.Load(int3(p, 0));
                const float3 diff = abs(hudless - present);
                value = max(value, max(diff.x, max(diff.y, diff.z)));
            }
        }
    }

    HudBandRaw[id.xy] = value > threshold ? 1.0f : 0.0f;
}
