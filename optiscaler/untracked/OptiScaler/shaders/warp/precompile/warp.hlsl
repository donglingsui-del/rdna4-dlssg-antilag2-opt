// Native Frame Warp pass: a full-screen triangle that samples the source frame along the rotation
// from the source frame's camera to the target (mouse-advanced) camera. All rotations are expressed
// in camera view space (x right, y up, z forward), so nothing depends on the game's world up axis.
// A tiny zoom keeps every reprojected pixel inside the source frame instead of leaving an edge band.
// Solid HUD stays where the game drew it from the real frame's own pixels; a sample that lands on solid UI
// takes the HUD-less picture seen from the frame's own camera. Soft translucent HUD (low alpha) stays with
// the warped source picture so its background keeps moving smoothly with the scene.

cbuffer WarpParams : register(b0)
{
    uint ScreenWidth;
    uint ScreenHeight;
    float InvScreenWidth;
    float InvScreenHeight;

    float TanHalfFovX;
    float TanHalfFovY;
    float InvTanHalfFovX;
    float InvTanHalfFovY;

    // Rows of the 3x3 rotation taking a target camera view ray to the source frame's view ray.
    float4 MatrixRow0;
    float4 MatrixRow1;
    float4 MatrixRow2;

    // Rows of the 3x3 rotation taking this frame's own view ray to the view of the real frame Scene was
    // taken from (identity on the real frame itself)
    float4 SceneRow0;
    float4 SceneRow1;
    float4 SceneRow2;

    // Magnification that keeps the reprojected UVs inside the source frame (1 = none)
    float Zoom;
    // 1 when UiMask holds the game's UI texture for this frame
    uint HasUi;
    // 1 when Scene holds the game's HUD-less picture for this frame
    uint HasScene;
    // 1 when RealHud holds the real frame's picture with the HUD (generated frames)
    uint HasHud;
    // 1 UI mask view, 2 HUD-less difference, 3 HUD layer, 4 HUD-less scene; 0 normal composite
    uint DebugView;
    float Padding0;
    float Padding1;
};

Texture2D<float4> Source : register(t0);
Texture2D<float4> UiMask : register(t1);
Texture2D<float4> Scene : register(t2);
Texture2D<float4> RealHud : register(t3);
SamplerState LinearClamp : register(s0);

struct VSOutput
{
    float4 Position : SV_Position;
    float2 UV : TEXCOORD0;
};

VSOutput VSMain(uint vertexId : SV_VertexID)
{
    VSOutput output;
    // One triangle covering the viewport: (0,0), (2,0), (0,2) in UV
    float2 uv = float2((vertexId << 1) & 2, vertexId & 2);
    output.UV = uv;
    output.Position = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.0f, 1.0f);
    return output;
}

float MaxUiAlpha(Texture2D<float4> mask, float2 uv, float2 step)
{
    float value = mask.SampleLevel(LinearClamp, uv, 0).a;
    value = max(value, mask.SampleLevel(LinearClamp, uv + float2(step.x, 0.0f), 0).a);
    value = max(value, mask.SampleLevel(LinearClamp, uv - float2(step.x, 0.0f), 0).a);
    value = max(value, mask.SampleLevel(LinearClamp, uv + float2(0.0f, step.y), 0).a);
    value = max(value, mask.SampleLevel(LinearClamp, uv - float2(0.0f, step.y), 0).a);
    return value;
}

float4 PSMain(VSOutput input) : SV_Target
{
    float2 uv = input.UV;
    float2 ndc = uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);

    int2 maxPixel = int2(int(ScreenWidth) - 1, int(ScreenHeight) - 1);
    int2 pixel = clamp(int2(input.Position.xy), int2(0, 0), maxPixel);
    float4 original = Source.Load(int3(pixel, 0));

    // Camera ray through this pixel in the target camera's view space
    float3 ray = float3(ndc.x * TanHalfFovX, ndc.y * TanHalfFovY, 1.0f);

    // The same world direction in the source frame's view space
    float3 src = float3(dot(MatrixRow0.xyz, ray), dot(MatrixRow1.xyz, ray), dot(MatrixRow2.xyz, ray));

    if (src.z <= 0.00001f)
        return original;

    float2 srcNdc = (src.xy / src.z) * float2(InvTanHalfFovX, InvTanHalfFovY) / Zoom;
    float2 srcUV = srcNdc * float2(0.5f, -0.5f) + 0.5f;

    bool inRange = all(srcUV >= 0.0f) && all(srcUV <= 1.0f);
    // Only reached for degenerate or extreme matrices: mirror the scene across the edge
    float2 sampleUV = inRange ? srcUV : abs(frac(srcUV * 0.5f + 0.5f) * 2.0f - 1.0f);

    if (HasUi != 0)
    {
        float2 uiStep = float2(InvScreenWidth, InvScreenHeight);
        // Samples of the source that land on HUD would drag the HUD to the warped position: find them
        float uiSample = MaxUiAlpha(UiMask, sampleUV, uiStep);
        float a = saturate(UiMask.Load(int3(pixel, 0)).a);
        float4 native = HasHud != 0 ? RealHud.Load(int3(pixel, 0)) : original;

        if (DebugView != 0)
        {
            if (DebugView == 1)
            {
                // Red: UI alpha the pixel owns, green: the source sample lands on UI (the band the warp has to replace),
                // blue: 1 when that band has a HUD-less scene to take
                float uiOwn = MaxUiAlpha(UiMask, uv, uiStep);
                float band = uiSample > 0.02f ? 1.0f : 0.0f;
                float3 view = float3(saturate(uiOwn), band, band * (HasScene != 0 ? 1.0f : 0.0f));
                return float4(saturate(original.rgb * 0.12f + view), 1.0f);
            }

            if (HasScene != 0)
            {
                float4 sceneHere = Scene.Load(int3(pixel, 0));

                if (DebugView == 2)
                {
                    // Real picture against HUD-less picture, x8: outside the HUD this has to be black
                    return float4(saturate(abs(native.rgb - sceneHere.rgb) * 8.0f), 1.0f);
                }

                if (DebugView == 3)
                {
                    // Reconstructed HUD layer: real picture minus the HUD-less picture under its alpha
                    return float4(saturate(native.rgb - sceneHere.rgb * (1.0f - a)), 1.0f);
                }

                if (DebugView == 4)
                    return float4(sceneHere.rgb, 1.0f);
            }

            return original;
        }

        if (HasScene != 0)
        {
            // Solid HUD (text, icons) stays with the real frame's own pixels for every frame of the batch; soft
            // translucent HUD (glow, low alpha panels) stays in the warped picture. Where the source sample lands on
            // solid UI, take the HUD-less picture seen from this frame's own camera.
            float solid = smoothstep(0.70f, 0.90f, a);
            float3 base;

            if (uiSample > 0.70f)
            {
                float3 rayScene = float3(dot(SceneRow0.xyz, src), dot(SceneRow1.xyz, src), dot(SceneRow2.xyz, src));
                float z = rayScene.z > 0.00001f ? rayScene.z : 1.0f;
                float2 sceneNdc = (rayScene.xy / z) * float2(InvTanHalfFovX, InvTanHalfFovY) / Zoom;
                float2 sceneUV = sceneNdc * float2(0.5f, -0.5f) + 0.5f;
                base = rayScene.z > 0.00001f ? Scene.SampleLevel(LinearClamp, sceneUV, 0).rgb
                                             : Scene.Load(int3(pixel, 0)).rgb;
            }
            else
            {
                base = Source.SampleLevel(LinearClamp, sampleUV, 0).rgb;
            }

            return float4(lerp(base, native.rgb, solid), original.a);
        }

        // No HUD-less picture: UI stays exactly where the game drew it, samples landing on UI keep the frame's own
        // pixels
        float uiOwn = MaxUiAlpha(UiMask, uv, uiStep);
        float mask = smoothstep(0.02f, 0.08f, uiOwn);
        float3 scene = Source.SampleLevel(LinearClamp, sampleUV, 0).rgb;

        if (uiSample > 0.02f)
            scene = original.rgb;

        return float4(lerp(scene, original.rgb, mask), original.a);
    }

    return Source.SampleLevel(LinearClamp, sampleUV, 0);
}
