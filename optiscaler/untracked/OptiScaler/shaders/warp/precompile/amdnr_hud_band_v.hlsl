#include "amdnr_common.hlsl"

// Coarse HUD band mask, vertical dilation pass (separable max filter).

Texture2D<float> HudBandH : register(t13);

RWTexture2D<float> HudBand : register(u5);

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)HudBandDims.x || id.y >= (uint)HudBandDims.y)
        return;

    const int radius = max(HudBandRadius.y, 0);
    const int x = (int)id.x;
    const int y = (int)id.y;
    const int lo = max(y - radius, 0);
    const int hi = min(y + radius, HudBandDims.y - 1);
    float value = 0.0f;

    for (int j = lo; j <= hi; ++j)
    {
        value = max(value, HudBandH.Load(int3(x, j, 0)));

        if (value > 0.5f)
            break;
    }

    HudBand[id.xy] = value;
}
