#ifndef AMDNR_COMMON_HLSL
#define AMDNR_COMMON_HLSL

// Layout shared by the AMDNR frame warp passes (depth mask, direction cache, reprojection).
// Must match AmdnrParams in Warp_Dx12.cpp exactly.
cbuffer Params : register(b0)
{
    uint ScreenWidth;
    uint ScreenHeight;
    float InvScreenWidth;
    float InvScreenHeight;

    uint DepthWidth;
    uint DepthHeight;
    // HUD-less difference threshold of the fallback HUD mask (the game's UI texture is used when it is available)
    float HudDiffThreshold;
    float _Pad0;

    // HUD alpha threshold of the game's UI layer; 2.0 turns the HUD lock off (diagnosis mode 6)
    float UiDiffThreshold;
    float DepthCutoff;
    float DitherWidthPx;
    uint CutoffExpandPx;

    uint EdgeMode;
    uint ShowStaticElements;
    uint InvertedDepth;
    uint FakeFrame;

    float TanHalfFovX;
    float TanHalfFovY;
    float InvTanHalfFovX;
    float InvTanHalfFovY;

    // Columns of the target view ray -> source frame view ray rotation (row i is column i).
    float4 ReprojectionRow0;
    float4 ReprojectionRow1;
    float4 ReprojectionRow2;

    // Columns of the generated frame view -> real game frame view rotation (identity on real frames)
    float4 BackTurnRow0;
    float4 BackTurnRow1;
    float4 BackTurnRow2;

    float4 CameraRight;
    float4 CameraUp;
    float4 CameraForward;
    // x: 1 = HUD mask and band from the UI texture, 0 = HUD-less difference fallback; yzw unused
    float4 HudMaskFlags;

    float PixelAngle;
    float YawSign;
    float PitchSign;
    uint LateLatch;

    // Coarse HUD band mask (1/8 resolution): size in texels and its dilation radius in texels
    int2 HudBandDims;
    int2 HudBandRadius;

    float4 CameraDelta;

    float CameraNear;
    float CameraFar;
    uint CacheSize;
    float InvCacheSize;

    uint CacheEnabled;
    uint CacheReset;
    float CacheDecay;
    float CacheMaxDistance;

    float4 PrevViewX;
    float4 PrevViewY;
    float4 PrevViewZ;
    float4 PrevViewMove;

    float2 MvToUv;
    uint MvWidth;
    uint MvHeight;

    float OrbitPivotDepth;
    float3 _Pad1;
};

#endif
