#include "amdnr_common.hlsl"

Texture2D<float> DepthMaskTemp : register(t5);
RWTexture2D<float> DepthMaskOut : register(u2);

// Depth mask prepass, vertical part (AMDNR)
[numthreads(16, 16, 1)]
void CSMain(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    int2 pixelCoord = int2(dispatchThreadID.xy);

    if (pixelCoord.x >= int(DepthWidth) || pixelCoord.y >= int(DepthHeight))
        return;

    int radius = int(CutoffExpandPx);
    int maxY = int(DepthHeight) - 1;

    float mask = 0.0f;

    for (int y = -radius; y <= radius; ++y)
    {
        int sampleY = clamp(pixelCoord.y + y, 0, maxY);
        mask = max(mask, DepthMaskTemp.Load(int3(pixelCoord.x, sampleY, 0)));
    }

    DepthMaskOut[pixelCoord] = mask;
}
