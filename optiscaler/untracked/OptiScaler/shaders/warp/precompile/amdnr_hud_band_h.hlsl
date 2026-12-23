#include "amdnr_common.hlsl"

// Coarse HUD band mask, horizontal dilation pass (separable max filter).

Texture2D<float> HudBandRaw : register(t12);

RWTexture2D<float> HudBandH : register(u4);

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)HudBandDims.x || id.y >= (uint)HudBandDims.y)
        return;

    const int radius = max(HudBandRadius.x, 0);
    const int x = (int)id.x;
    const int y = (int)id.y;
    const int lo = max(x - radius, 0);
    const int hi = min(x + radius, HudBandDims.x - 1);
    float value = 0.0f;

    for (int i = lo; i <= hi; ++i)
    {
        value = max(value, HudBandRaw.Load(int3(i, y, 0)));

        if (value > 0.5f)
            break;
    }

    HudBandH[id.xy] = value;
}
