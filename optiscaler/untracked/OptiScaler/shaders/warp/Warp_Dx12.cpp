#include "pch.h"
#include "Warp_Dx12.h"

#include <d3dx/d3dx12.h>
#include <dxgi1_6.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

#include "precompile/warp_VS_Shader.h"
#include "precompile/amdnr_reproject_PS_Shader.h"
#include "precompile/amdnr_cache_update_Shader.h"
#include "precompile/amdnr_hud_band_raw_Shader.h"
#include "precompile/amdnr_hud_band_h_Shader.h"
#include "precompile/amdnr_hud_band_v_Shader.h"

using Microsoft::WRL::ComPtr;

namespace
{
// HUD mask thresholds: the alpha of the game's UI layer (0.33 on a translucent panel, 1 on solid HUD) and the
// HUD-less difference fallback used when no UI layer is available
constexpr float kUiAlphaThreshold = 0.03f;
constexpr float kHudDiffThreshold = 0.025f;
constexpr float kDitherWidthPx = 48.0f;
constexpr float kCacheDecay = 0.04f;
// HUD band dilation radius in pixels at 2160p: samples that land near the HUD on the generated frame take the real
// frame's HUD-less picture instead; wider horizontally for HUD bars
constexpr float kHudBandRadiusXPx = 176.0f;
constexpr float kHudBandRadiusYPx = 88.0f;

struct alignas(16) AmdnrParams
{
    uint32_t ScreenWidth;
    uint32_t ScreenHeight;
    float InvScreenWidth;
    float InvScreenHeight;

    uint32_t DepthWidth;
    uint32_t DepthHeight;
    float HudDiffThreshold;
    float Pad0;

    float UiDiffThreshold;
    float DepthCutoff;
    float DitherWidthPx;
    uint32_t CutoffExpandPx;

    uint32_t EdgeMode;
    uint32_t ShowStaticElements;
    uint32_t InvertedDepth;
    uint32_t FakeFrame;

    float TanHalfFovX;
    float TanHalfFovY;
    float InvTanHalfFovX;
    float InvTanHalfFovY;

    float ReprojectionRow0[4];
    float ReprojectionRow1[4];
    float ReprojectionRow2[4];
    float BackTurnRow0[4];
    float BackTurnRow1[4];
    float BackTurnRow2[4];

    float CameraRight[4];
    float CameraUp[4];
    float CameraForward[4];
    float HudMaskFlags[4];

    float PixelAngle;
    float YawSign;
    float PitchSign;
    uint32_t LateLatch;

    int32_t HudBandDims[2];
    int32_t HudBandRadius[2];

    float CameraDelta[4];

    float CameraNear;
    float CameraFar;
    uint32_t CacheSize;
    float InvCacheSize;

    uint32_t CacheEnabled;
    uint32_t CacheReset;
    float CacheDecay;
    float CacheMaxDistance;

    float PrevViewX[4];
    float PrevViewY[4];
    float PrevViewZ[4];
    float PrevViewMove[4];

    float MvToUv[2];
    uint32_t MvWidth;
    uint32_t MvHeight;

    float OrbitPivotDepth;
    float Pad1[3];
};

static_assert(sizeof(AmdnrParams) == 416, "AmdnrParams must match amdnr_common.hlsl");
static_assert(offsetof(AmdnrParams, ReprojectionRow0) == 80, "ReprojectionRow0 offset");
static_assert(offsetof(AmdnrParams, BackTurnRow0) == 128, "BackTurnRow0 offset");
static_assert(offsetof(AmdnrParams, CameraRight) == 176, "CameraRight offset");
static_assert(offsetof(AmdnrParams, CameraDelta) == 272, "CameraDelta offset");
static_assert(offsetof(AmdnrParams, CacheEnabled) == 304, "CacheEnabled offset");
static_assert(offsetof(AmdnrParams, PrevViewX) == 320, "PrevViewX offset");
static_assert(offsetof(AmdnrParams, OrbitPivotDepth) == 400, "OrbitPivotDepth offset");

// Typed color format usable for a shader resource view
DXGI_FORMAT ColorSrvFormat(DXGI_FORMAT format)
{
    switch (format)
    {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
    case DXGI_FORMAT_R16G16B16A16_UNORM:
    case DXGI_FORMAT_R11G11B10_FLOAT:
    case DXGI_FORMAT_R32G32B32A32_FLOAT:
    case DXGI_FORMAT_R32G32B32_FLOAT:
    case DXGI_FORMAT_R16G16_FLOAT:
    case DXGI_FORMAT_R8G8_UNORM:
        return format;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
        return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case DXGI_FORMAT_R32G32B32A32_TYPELESS:
        return DXGI_FORMAT_R32G32B32A32_FLOAT;
    default:
        return DXGI_FORMAT_UNKNOWN;
    }
}

// Color format with an alpha channel, usable as the UI layer shader resource
DXGI_FORMAT ColorAlphaSrvFormat(DXGI_FORMAT format)
{
    switch (format)
    {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
    case DXGI_FORMAT_R16G16B16A16_UNORM:
    case DXGI_FORMAT_R32G32B32A32_FLOAT:
        return format;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
        return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case DXGI_FORMAT_R32G32B32A32_TYPELESS:
        return DXGI_FORMAT_R32G32B32A32_FLOAT;
    default:
        return DXGI_FORMAT_UNKNOWN;
    }
}

DXGI_FORMAT DepthSrvFormat(DXGI_FORMAT format)
{
    switch (format)
    {
    case DXGI_FORMAT_R32_TYPELESS:
    case DXGI_FORMAT_R32_FLOAT:
    case DXGI_FORMAT_D32_FLOAT:
        return DXGI_FORMAT_R32_FLOAT;
    case DXGI_FORMAT_R24G8_TYPELESS:
    case DXGI_FORMAT_D24_UNORM_S8_UINT:
    case DXGI_FORMAT_R24_UNORM_X8_TYPELESS:
        return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    case DXGI_FORMAT_R32G8X24_TYPELESS:
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
    case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS:
        return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    case DXGI_FORMAT_R16_TYPELESS:
    case DXGI_FORMAT_D16_UNORM:
    case DXGI_FORMAT_R16_UNORM:
        return DXGI_FORMAT_R16_UNORM;
    default:
        return DXGI_FORMAT_UNKNOWN;
    }
}

bool IsTexture2D(const D3D12_RESOURCE_DESC& desc)
{
    return desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.SampleDesc.Count == 1 &&
           desc.DepthOrArraySize == 1 && desc.Width != 0 && desc.Height != 0;
}

} // namespace

Warp_Dx12::Warp_Dx12(ID3D12Device* device) : _device(device)
{
    if (_device == nullptr)
    {
        LOG_ERROR("Warp_Dx12: device is null");
        return;
    }

    _srvIncrement = _device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    _rtvIncrement = _device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    if (!CreateRootSignature() || !CreateSlots() || !CreateCacheResources())
    {
        ReleaseObjects();
        return;
    }

    _slotsReady = true;
}

Warp_Dx12::~Warp_Dx12() { ReleaseObjects(); }

void Warp_Dx12::ReleaseHudBand()
{
    _hudBandRaw.Reset();
    _hudBandH.Reset();
    _hudBand.Reset();
    _hudBandWidth = 0;
    _hudBandHeight = 0;
    _hudBandRawState = D3D12_RESOURCE_STATE_COMMON;
    _hudBandHState = D3D12_RESOURCE_STATE_COMMON;
    _hudBandState = D3D12_RESOURCE_STATE_COMMON;
    _hudBandReady = false;
}

void Warp_Dx12::ReleaseObjects()
{
    for (auto& slot : _slots)
    {
        if (slot.mapped != nullptr && slot.constantBuffer != nullptr)
            slot.constantBuffer->Unmap(0, nullptr);

        slot.mapped = nullptr;
        slot.constantBuffer.Reset();
        slot.heap.Reset();
        slot.rtvHeap.Reset();
    }

    ReleaseHudBand();

    for (int i = 0; i < 2; i++)
    {
        _cacheColor[i].Reset();
        _cacheGeo[i].Reset();
        _cacheColorState[i] = D3D12_RESOURCE_STATE_COMMON;
        _cacheGeoState[i] = D3D12_RESOURCE_STATE_COMMON;
    }

    _cacheReady = false;
    _cacheValid = false;
    _cacheCurrent = 0;
    _lastCacheFrameId = UINT64_MAX;
    _cacheScreenWidth = 0;
    _cacheScreenHeight = 0;

    _pso.Reset();
    _psoCache.Reset();
    _psoHudBandRaw.Reset();
    _psoHudBandH.Reset();
    _psoHudBandV.Reset();
    _psoFormat = DXGI_FORMAT_UNKNOWN;
    _computePipelinesReady = false;
    _rootSignature.Reset();
    _slotsReady = false;
}

bool Warp_Dx12::CreateRootSignature()
{
    D3D12_DESCRIPTOR_RANGE ranges[2] {};
    ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[0].NumDescriptors = SrvCount;
    ranges[0].BaseShaderRegister = 0;
    ranges[0].RegisterSpace = 0;
    ranges[0].OffsetInDescriptorsFromTableStart = 0;

    ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    ranges[1].NumDescriptors = UavCount;
    ranges[1].BaseShaderRegister = 1;
    ranges[1].RegisterSpace = 0;
    ranges[1].OffsetInDescriptorsFromTableStart = 0;

    D3D12_ROOT_PARAMETER params[3] {};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].Descriptor.RegisterSpace = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges = &ranges[0];
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[2].DescriptorTable.NumDescriptorRanges = 1;
    params[2].DescriptorTable.pDescriptorRanges = &ranges[1];
    params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_STATIC_SAMPLER_DESC samplers[2] {};
    for (int i = 0; i < 2; i++)
    {
        samplers[i].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        samplers[i].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[i].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[i].MipLODBias = 0.0f;
        samplers[i].MaxAnisotropy = 0;
        samplers[i].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        samplers[i].BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_BLACK;
        samplers[i].MinLOD = 0.0f;
        samplers[i].MaxLOD = D3D12_FLOAT32_MAX;
        samplers[i].ShaderRegister = static_cast<UINT>(i);
        samplers[i].RegisterSpace = 0;
        samplers[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    }

    D3D12_ROOT_SIGNATURE_DESC desc {};
    desc.NumParameters = 3;
    desc.pParameters = params;
    desc.NumStaticSamplers = 2;
    desc.pStaticSamplers = samplers;
    desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

    ComPtr<ID3DBlob> signature;
    ComPtr<ID3DBlob> error;

    HRESULT result = D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, &error);

    if (FAILED(result))
    {
        LOG_ERROR("Warp_Dx12: root signature serialization failed {:X}: {}", (UINT) result,
                  error != nullptr ? (const char*) error->GetBufferPointer() : "");
        return false;
    }

    result = _device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(),
                                          IID_PPV_ARGS(&_rootSignature));

    if (FAILED(result))
    {
        LOG_ERROR("Warp_Dx12: root signature creation failed {:X}", (UINT) result);
        return false;
    }

    return true;
}

bool Warp_Dx12::CreateSlots()
{
    const D3D12_HEAP_PROPERTIES heapProps = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(512);

    D3D12_DESCRIPTOR_HEAP_DESC heapDesc {};
    heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heapDesc.NumDescriptors = SrvCount + UavCount;
    heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;

    D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc {};
    rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvHeapDesc.NumDescriptors = 1;
    rtvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;

    for (auto& slot : _slots)
    {
        HRESULT result = _device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &bufferDesc,
                                                          D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                          IID_PPV_ARGS(&slot.constantBuffer));

        if (FAILED(result))
        {
            LOG_ERROR("Warp_Dx12: constant buffer creation failed {:X}", (UINT) result);
            return false;
        }

        slot.constantBuffer->SetName(L"Warp_Dx12 constants");

        const CD3DX12_RANGE readRange(0, 0);
        void* mapped = nullptr;

        if (FAILED(slot.constantBuffer->Map(0, &readRange, &mapped)) || mapped == nullptr)
        {
            LOG_ERROR("Warp_Dx12: constant buffer map failed");
            return false;
        }

        slot.mapped = mapped;

        result = _device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&slot.heap));

        if (SUCCEEDED(result))
            result = _device->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&slot.rtvHeap));

        if (FAILED(result))
        {
            LOG_ERROR("Warp_Dx12: descriptor heap creation failed {:X}", (UINT) result);
            return false;
        }

        slot.heap->SetName(L"Warp_Dx12 descriptor heap");
        slot.rtvHeap->SetName(L"Warp_Dx12 RTV heap");
        slot.cpuBase = slot.heap->GetCPUDescriptorHandleForHeapStart();
        slot.gpuBase = slot.heap->GetGPUDescriptorHandleForHeapStart();
        slot.rtvCpu = slot.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    }

    return true;
}

bool Warp_Dx12::CreateCacheResources()
{
    auto create = [&](DXGI_FORMAT format, ComPtr<ID3D12Resource>& out, const wchar_t* name) -> bool
    {
        D3D12_RESOURCE_DESC desc {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Alignment = 0;
        desc.Width = CacheSize;
        desc.Height = CacheSize;
        desc.DepthOrArraySize = 6;
        desc.MipLevels = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.SampleDesc.Quality = 0;
        desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        D3D12_HEAP_PROPERTIES heap {};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;

        const HRESULT result = _device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                                D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                                IID_PPV_ARGS(&out));

        if (FAILED(result) || out == nullptr)
        {
            LOG_ERROR("Warp_Dx12: cache texture creation failed {:X} (format {})", (UINT) result, (UINT) format);
            return false;
        }

        out->SetName(name);
        return true;
    };

    for (int i = 0; i < 2; i++)
    {
        if (!create(DXGI_FORMAT_R16G16B16A16_FLOAT, _cacheColor[i], L"Warp_Dx12 cache color") ||
            !create(DXGI_FORMAT_R16G16_FLOAT, _cacheGeo[i], L"Warp_Dx12 cache geo"))
            return false;
    }

    _cacheReady = true;
    return true;
}

bool Warp_Dx12::EnsureHudBand(uint32_t width, uint32_t height)
{
    if (_hudBandReady && _hudBandWidth == width && _hudBandHeight == height)
        return true;

    ReleaseHudBand();

    auto create = [&](ComPtr<ID3D12Resource>& out, const wchar_t* name) -> bool
    {
        D3D12_RESOURCE_DESC desc {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Alignment = 0;
        desc.Width = width;
        desc.Height = height;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = DXGI_FORMAT_R8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.SampleDesc.Quality = 0;
        desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        D3D12_HEAP_PROPERTIES heap {};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;

        const HRESULT result = _device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                                D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                                IID_PPV_ARGS(&out));

        if (FAILED(result) || out == nullptr)
        {
            LOG_ERROR("Warp_Dx12: HUD band mask creation failed {:X} ({}x{})", (UINT) result, width, height);
            return false;
        }

        out->SetName(name);
        return true;
    };

    if (!create(_hudBandRaw, L"Warp_Dx12 HUD band raw") || !create(_hudBandH, L"Warp_Dx12 HUD band H") ||
        !create(_hudBand, L"Warp_Dx12 HUD band"))
    {
        ReleaseHudBand();
        return false;
    }

    _hudBandWidth = width;
    _hudBandHeight = height;
    _hudBandRawState = D3D12_RESOURCE_STATE_COMMON;
    _hudBandHState = D3D12_RESOURCE_STATE_COMMON;
    _hudBandState = D3D12_RESOURCE_STATE_COMMON;
    _hudBandReady = true;
    LOG_INFO("Frame Warp: HUD band mask {}x{} R8_UNORM ready", width, height);
    return true;
}

bool Warp_Dx12::EnsurePipelines(DXGI_FORMAT targetFormat)
{
    if (_rootSignature == nullptr)
        return false;

    if (!_computePipelinesReady)
    {
        auto createCompute = [&](const unsigned char* code, size_t size, ComPtr<ID3D12PipelineState>& out) -> bool
        {
            D3D12_COMPUTE_PIPELINE_STATE_DESC desc {};
            desc.pRootSignature = _rootSignature.Get();
            desc.CS.pShaderBytecode = code;
            desc.CS.BytecodeLength = size;

            const HRESULT result = _device->CreateComputePipelineState(&desc, IID_PPV_ARGS(&out));

            if (FAILED(result))
            {
                LOG_ERROR("Warp_Dx12: compute pipeline creation failed {:X}", (UINT) result);
                return false;
            }

            return true;
        };

        if (!createCompute(amdnr_cache_update_cso, sizeof(amdnr_cache_update_cso), _psoCache) ||
            !createCompute(amdnr_hud_band_raw_cso, sizeof(amdnr_hud_band_raw_cso), _psoHudBandRaw) ||
            !createCompute(amdnr_hud_band_h_cso, sizeof(amdnr_hud_band_h_cso), _psoHudBandH) ||
            !createCompute(amdnr_hud_band_v_cso, sizeof(amdnr_hud_band_v_cso), _psoHudBandV))
            return false;

        _computePipelinesReady = true;
    }

    if (_pso != nullptr && _psoFormat == targetFormat)
        return true;

    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc {};
    desc.pRootSignature = _rootSignature.Get();
    desc.VS.pShaderBytecode = warp_VS_cso;
    desc.VS.BytecodeLength = sizeof(warp_VS_cso);
    desc.PS.pShaderBytecode = amdnr_reproject_PS_cso;
    desc.PS.BytecodeLength = sizeof(amdnr_reproject_PS_cso);
    desc.BlendState = CD3DX12_BLEND_DESC(CD3DX12_DEFAULT());
    desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    desc.SampleMask = UINT_MAX;
    desc.RasterizerState = CD3DX12_RASTERIZER_DESC(CD3DX12_DEFAULT());
    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    desc.DepthStencilState = CD3DX12_DEPTH_STENCIL_DESC(CD3DX12_DEFAULT());
    desc.DepthStencilState.DepthEnable = FALSE;
    desc.DepthStencilState.StencilEnable = FALSE;
    desc.InputLayout = { nullptr, 0 };
    desc.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.NumRenderTargets = 1;
    desc.RTVFormats[0] = targetFormat;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.NodeMask = 0;
    desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;

    ComPtr<ID3D12PipelineState> pso;
    const HRESULT result = _device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pso));

    if (FAILED(result))
    {
        LOG_ERROR("Warp_Dx12: pipeline creation failed {:X} for format {}", (UINT) result, (UINT) targetFormat);
        return false;
    }

    _pso = pso;
    _psoFormat = targetFormat;
    return true;
}

bool Warp_Dx12::Record(ID3D12GraphicsCommandList* cmdList, const WarpBatch& batch, const WarpFrameInputs& frame)
{
    _lastError = nullptr;

    if (!IsValid() || cmdList == nullptr || batch.Valid == 0 || frame.target == nullptr || frame.hudless == nullptr ||
        frame.presentCopy == nullptr || frame.depth == nullptr)
    {
        _lastError = "invalid state or arguments";
        return false;
    }

    const D3D12_RESOURCE_DESC targetDesc = frame.target->GetDesc();
    const D3D12_RESOURCE_DESC hudDesc = frame.hudless->GetDesc();
    const D3D12_RESOURCE_DESC presentDesc = frame.presentCopy->GetDesc();
    const D3D12_RESOURCE_DESC depthDesc = frame.depth->GetDesc();

    if (!IsTexture2D(targetDesc) || !IsTexture2D(hudDesc) || !IsTexture2D(presentDesc) || !IsTexture2D(depthDesc))
    {
        _lastError = "input texture is not a 2D image";
        return false;
    }

    if (hudDesc.Width != targetDesc.Width || hudDesc.Height != targetDesc.Height ||
        presentDesc.Width != targetDesc.Width || presentDesc.Height != targetDesc.Height)
    {
        _lastError = "HUD-less or present copy size does not match the target";
        return false;
    }

    const DXGI_FORMAT targetFormat = ColorSrvFormat(targetDesc.Format);
    const DXGI_FORMAT hudFormat = ColorSrvFormat(hudDesc.Format);
    const DXGI_FORMAT presentFormat = ColorSrvFormat(presentDesc.Format);
    const DXGI_FORMAT depthFormat = DepthSrvFormat(depthDesc.Format);
    DXGI_FORMAT fakeFormat = DXGI_FORMAT_UNKNOWN;

    if (targetFormat == DXGI_FORMAT_UNKNOWN || hudFormat == DXGI_FORMAT_UNKNOWN ||
        presentFormat == DXGI_FORMAT_UNKNOWN || depthFormat == DXGI_FORMAT_UNKNOWN)
    {
        _lastError = "unsupported input format";
        return false;
    }

    if (frame.fakePresent != nullptr)
    {
        const D3D12_RESOURCE_DESC fakeDesc = frame.fakePresent->GetDesc();

        if (!IsTexture2D(fakeDesc) || fakeDesc.Width != targetDesc.Width || fakeDesc.Height != targetDesc.Height)
        {
            _lastError = "generated frame size does not match the target";
            return false;
        }

        fakeFormat = ColorSrvFormat(fakeDesc.Format);

        if (fakeFormat == DXGI_FORMAT_UNKNOWN)
        {
            _lastError = "unsupported generated frame format";
            return false;
        }
    }

    // HUD mask source: the game's UI layer when it is a matching 2D color image with an alpha channel; otherwise
    // the shader falls back to the HUD-less difference
    DXGI_FORMAT uiFormat = DXGI_FORMAT_UNKNOWN;
    bool uiUsable = false;

    if (frame.uiMask != nullptr)
    {
        const D3D12_RESOURCE_DESC uiDesc = frame.uiMask->GetDesc();
        uiFormat = ColorAlphaSrvFormat(uiDesc.Format);
        uiUsable = IsTexture2D(uiDesc) && uiDesc.Width == targetDesc.Width && uiDesc.Height == targetDesc.Height &&
                   uiFormat != DXGI_FORMAT_UNKNOWN;

        if (!uiUsable && !_uiMaskWarnLogged)
        {
            _uiMaskWarnLogged = true;
            LOG_WARN("Frame Warp: UI layer {}x{} format {} unusable, HUD mask from HUD-less difference",
                     uiDesc.Width, uiDesc.Height, (UINT) uiDesc.Format);
        }
    }

    const uint32_t screenWidth = static_cast<uint32_t>(targetDesc.Width);
    const uint32_t screenHeight = static_cast<uint32_t>(targetDesc.Height);
    const uint32_t depthWidth = static_cast<uint32_t>(depthDesc.Width);
    const uint32_t depthHeight = static_cast<uint32_t>(depthDesc.Height);
    const uint32_t bandWidth = (screenWidth + 7) / 8;
    const uint32_t bandHeight = (screenHeight + 7) / 8;

    if (!EnsureHudBand(bandWidth, bandHeight))
    {
        _lastError = "HUD band mask creation failed";
        return false;
    }

    if (!EnsurePipelines(targetFormat))
    {
        _lastError = "pipeline creation failed";
        return false;
    }

    const bool cacheUsable = _cacheReady && batch.CameraValid != 0;
    const bool doHudBand = frame.runHudMask;
    const bool doCacheUpdate = frame.updateCache && cacheUsable;
    const uint32_t writeIdx = doCacheUpdate ? (1u - _cacheCurrent) : _cacheCurrent;
    const uint32_t curIdx = doCacheUpdate ? writeIdx : _cacheCurrent;
    const uint32_t prevIdx = doCacheUpdate ? _cacheCurrent : (1u - _cacheCurrent);

    AmdnrParams p {};

    p.ScreenWidth = screenWidth;
    p.ScreenHeight = screenHeight;
    p.InvScreenWidth = 1.0f / static_cast<float>(screenWidth);
    p.InvScreenHeight = 1.0f / static_cast<float>(screenHeight);
    p.DepthWidth = depthWidth;
    p.DepthHeight = depthHeight;

    const bool noHudLock = frame.mode == 6;
    uint32_t edgeMode = 2u;
    uint32_t showStatic = 0u;

    if (frame.mode == 7)
        edgeMode = 0u;
    else if (frame.mode == 9)
        edgeMode = 1u;
    else if (frame.mode == 10)
        edgeMode = 4u;
    else if (frame.mode == 11)
        showStatic = 1u;

    p.HudDiffThreshold = noHudLock ? 2.0f : kHudDiffThreshold;
    p.UiDiffThreshold = noHudLock ? 2.0f : kUiAlphaThreshold;
    p.DitherWidthPx = kDitherWidthPx;
    p.EdgeMode = edgeMode;
    p.ShowStaticElements = showStatic;
    p.InvertedDepth = batch.InvertedDepth != 0 ? 1u : 0u;
    p.FakeFrame = frame.fakePresent != nullptr ? 1u : 0u;

    p.HudBandDims[0] = static_cast<int32_t>(bandWidth);
    p.HudBandDims[1] = static_cast<int32_t>(bandHeight);

    const float bandScale = static_cast<float>(screenHeight) / 2160.0f;
    p.HudBandRadius[0] = std::max(2, static_cast<int32_t>(std::lround(kHudBandRadiusXPx * bandScale / 8.0f)));
    p.HudBandRadius[1] = std::max(2, static_cast<int32_t>(std::lround(kHudBandRadiusYPx * bandScale / 8.0f)));
    p.HudMaskFlags[0] = uiUsable ? 1.0f : 0.0f;

    p.TanHalfFovX = batch.TanHalfFovX;
    p.TanHalfFovY = batch.TanHalfFovY;
    p.InvTanHalfFovX = batch.InvTanHalfFovX;
    p.InvTanHalfFovY = batch.InvTanHalfFovY;

    // AMDNR takes the columns of the target -> source rotation in its three rows
    p.ReprojectionRow0[0] = frame.matrix[0];
    p.ReprojectionRow0[1] = frame.matrix[3];
    p.ReprojectionRow0[2] = frame.matrix[6];
    p.ReprojectionRow1[0] = frame.matrix[1];
    p.ReprojectionRow1[1] = frame.matrix[4];
    p.ReprojectionRow1[2] = frame.matrix[7];
    p.ReprojectionRow2[0] = frame.matrix[2];
    p.ReprojectionRow2[1] = frame.matrix[5];
    p.ReprojectionRow2[2] = frame.matrix[8];

    p.BackTurnRow0[0] = frame.backMatrix[0];
    p.BackTurnRow0[1] = frame.backMatrix[3];
    p.BackTurnRow0[2] = frame.backMatrix[6];
    p.BackTurnRow1[0] = frame.backMatrix[1];
    p.BackTurnRow1[1] = frame.backMatrix[4];
    p.BackTurnRow1[2] = frame.backMatrix[7];
    p.BackTurnRow2[0] = frame.backMatrix[2];
    p.BackTurnRow2[1] = frame.backMatrix[5];
    p.BackTurnRow2[2] = frame.backMatrix[8];

    for (int i = 0; i < 3; i++)
    {
        p.CameraRight[i] = frame.cameraRight[i];
        p.CameraUp[i] = frame.cameraUp[i];
        p.CameraForward[i] = frame.cameraForward[i];
    }

    p.CameraNear = batch.CameraNear;
    p.CameraFar = batch.CameraFar;
    p.CacheSize = CacheSize;
    p.InvCacheSize = 1.0f / static_cast<float>(CacheSize);

    const bool cacheValidForSample = cacheUsable && (frame.updateCache || _cacheValid);
    p.CacheEnabled = cacheValidForSample ? 1u : 0u;

    const bool cacheReset = !_cacheValid || _lastCacheFrameId == UINT64_MAX ||
                            batch.FrameId != _lastCacheFrameId + 1 || _cacheScreenWidth != screenWidth ||
                            _cacheScreenHeight != screenHeight;
    p.CacheReset = (doCacheUpdate && cacheReset) ? 1u : 0u;
    p.CacheDecay = kCacheDecay;

    float maxDistance = 1.0e7f;

    if (batch.DepthRangeValid != 0 && batch.CameraFar > 0.0f && std::isfinite(batch.CameraFar))
        maxDistance = std::max(batch.CameraFar * 1.05f, 100.0f);

    p.CacheMaxDistance = maxDistance;

    if (!_paramInfoLogged && batch.CameraValid != 0)
    {
        _paramInfoLogged = true;
        LOG_INFO("Frame Warp: AMDNR params depth {}x{} format {} srv {}, near {:.4f} far {:.4f} inverted {} infinite "
                 "{}, dither {} px, edge mode {}, cache {} ({} texels, decay {:.3f})",
                 depthWidth, depthHeight, (UINT) depthDesc.Format, (UINT) depthFormat, batch.CameraNear, batch.CameraFar,
                 batch.InvertedDepth, batch.InfiniteDepth, p.DitherWidthPx, edgeMode, cacheUsable ? "on" : "off",
                 CacheSize, kCacheDecay);
    }

    const int hudMaskSource = noHudLock ? 2 : (uiUsable ? 1 : 0);

    if (_hudMaskSourceLogged != hudMaskSource)
    {
        _hudMaskSourceLogged = hudMaskSource;

        if (noHudLock)
            LOG_INFO("Frame Warp: HUD lock off (diagnosis mode 6)");
        else if (uiUsable)
            LOG_INFO("Frame Warp: HUD mask from UI layer alpha (threshold {:.3f}, diff fallback {:.3f}), band {}x{} "
                     "radius {}x{} coarse texels",
                     kUiAlphaThreshold, kHudDiffThreshold, bandWidth, bandHeight, p.HudBandRadius[0],
                     p.HudBandRadius[1]);
        else
            LOG_INFO("Frame Warp: HUD mask from HUD-less difference (threshold {:.3f}), band {}x{} radius {}x{} coarse "
                     "texels",
                     kHudDiffThreshold, bandWidth, bandHeight, p.HudBandRadius[0], p.HudBandRadius[1]);
    }

    Slot& slot = _slots[_ring++ % RingSize];

    if (slot.constantBuffer == nullptr || slot.mapped == nullptr || slot.heap == nullptr || slot.rtvHeap == nullptr)
    {
        _lastError = "slot resources are missing";
        return false;
    }

    std::memcpy(slot.mapped, &p, sizeof(p));

    const UINT srvIncrement = _srvIncrement;

    auto srvHandle = [&](uint32_t index)
    {
        D3D12_CPU_DESCRIPTOR_HANDLE handle = slot.cpuBase;
        handle.ptr += static_cast<SIZE_T>(index) * srvIncrement;
        return handle;
    };

    auto create2dSrv = [&](ID3D12Resource* resource, DXGI_FORMAT format, uint32_t index)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv {};
        srv.Format = format;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        _device->CreateShaderResourceView(resource, &srv, srvHandle(index));
    };

    auto createCubeSrv = [&](ID3D12Resource* resource, DXGI_FORMAT format, uint32_t index)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv {};
        srv.Format = format;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.TextureCube.MostDetailedMip = 0;
        srv.TextureCube.MipLevels = 1;
        _device->CreateShaderResourceView(resource, &srv, srvHandle(index));
    };

    auto create2dUav = [&](ID3D12Resource* resource, DXGI_FORMAT format, uint32_t uavIndex)
    {
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav {};
        uav.Format = format;
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        uav.Texture2D.MipSlice = 0;
        uav.Texture2D.PlaneSlice = 0;
        _device->CreateUnorderedAccessView(resource, nullptr, &uav, srvHandle(SrvCount + uavIndex));
    };

    auto createArrayUav = [&](ID3D12Resource* resource, DXGI_FORMAT format, uint32_t uavIndex)
    {
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav {};
        uav.Format = format;
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
        uav.Texture2DArray.MipSlice = 0;
        uav.Texture2DArray.FirstArraySlice = 0;
        uav.Texture2DArray.ArraySize = 6;
        uav.Texture2DArray.PlaneSlice = 0;
        _device->CreateUnorderedAccessView(resource, nullptr, &uav, srvHandle(SrvCount + uavIndex));
    };

    // t0..t13 (t4, t5 are unused placeholders)
    create2dSrv(frame.hudless, hudFormat, 0);
    create2dSrv(frame.presentCopy, presentFormat, 1);
    create2dSrv(frame.depth, depthFormat, 2);
    create2dSrv(frame.fakePresent != nullptr ? frame.fakePresent : frame.hudless,
                frame.fakePresent != nullptr ? fakeFormat : hudFormat, 3);
    create2dSrv(frame.hudless, hudFormat, 4);
    create2dSrv(frame.hudless, hudFormat, 5);
    createCubeSrv(_cacheColor[prevIdx].Get(), DXGI_FORMAT_R16G16B16A16_FLOAT, 6);
    createCubeSrv(_cacheGeo[prevIdx].Get(), DXGI_FORMAT_R16G16_FLOAT, 7);
    createCubeSrv(_cacheColor[curIdx].Get(), DXGI_FORMAT_R16G16B16A16_FLOAT, 8);
    createCubeSrv(_cacheGeo[curIdx].Get(), DXGI_FORMAT_R16G16_FLOAT, 9);
    create2dSrv(uiUsable ? frame.uiMask : frame.hudless, uiUsable ? uiFormat : hudFormat, 10);
    create2dSrv(_hudBand.Get(), DXGI_FORMAT_R8_UNORM, 11);
    create2dSrv(_hudBandRaw.Get(), DXGI_FORMAT_R8_UNORM, 12);
    create2dSrv(_hudBandH.Get(), DXGI_FORMAT_R8_UNORM, 13);

    // u1..u5: direction cache color and geo (written by the cache update), HUD band raw, horizontal and vertical
    createArrayUav(_cacheColor[writeIdx].Get(), DXGI_FORMAT_R16G16B16A16_FLOAT, 0); // u1
    createArrayUav(_cacheGeo[writeIdx].Get(), DXGI_FORMAT_R16G16_FLOAT, 1);         // u2
    create2dUav(_hudBandRaw.Get(), DXGI_FORMAT_R8_UNORM, 2);                        // u3
    create2dUav(_hudBandH.Get(), DXGI_FORMAT_R8_UNORM, 3);                          // u4
    create2dUav(_hudBand.Get(), DXGI_FORMAT_R8_UNORM, 4);                           // u5

    D3D12_RENDER_TARGET_VIEW_DESC rtv {};
    rtv.Format = targetFormat;
    rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    _device->CreateRenderTargetView(frame.target, &rtv, slot.rtvCpu);

    D3D12_GPU_DESCRIPTOR_HANDLE srvGpu = slot.gpuBase;
    D3D12_GPU_DESCRIPTOR_HANDLE uavGpu = slot.gpuBase;
    uavGpu.ptr += static_cast<UINT64>(SrvCount) * srvIncrement;

    D3D12_RESOURCE_BARRIER barriers[16];
    UINT barrierCount = 0;

    auto transition = [&](ID3D12Resource* resource, D3D12_RESOURCE_STATES& current,
                          D3D12_RESOURCE_STATES targetState)
    {
        if (resource == nullptr || current == targetState)
            return;

        if (barrierCount == static_cast<UINT>(sizeof(barriers) / sizeof(barriers[0])))
        {
            cmdList->ResourceBarrier(barrierCount, barriers);
            barrierCount = 0;
        }

        D3D12_RESOURCE_BARRIER& barrier = barriers[barrierCount++];
        barrier = {};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = resource;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = current;
        barrier.Transition.StateAfter = targetState;
        current = targetState;
    };

    auto flushBarriers = [&]()
    {
        if (barrierCount > 0)
        {
            cmdList->ResourceBarrier(barrierCount, barriers);
            barrierCount = 0;
        }
    };

    D3D12_RESOURCE_STATES depthCur = frame.depthState;
    D3D12_RESOURCE_STATES hudCur = frame.hudlessState;
    D3D12_RESOURCE_STATES presentCur = frame.presentCopyState;
    D3D12_RESOURCE_STATES fakeCur = frame.fakePresentState;
    D3D12_RESOURCE_STATES uiCur = frame.uiMaskState;
    D3D12_RESOURCE_STATES targetCur = frame.targetState;
    D3D12_RESOURCE_STATES bandRawCur = _hudBandRawState;
    D3D12_RESOURCE_STATES bandHCur = _hudBandHState;
    D3D12_RESOURCE_STATES bandCur = _hudBandState;
    D3D12_RESOURCE_STATES cacheColorCur[2] = { _cacheColorState[0], _cacheColorState[1] };
    D3D12_RESOURCE_STATES cacheGeoCur[2] = { _cacheGeoState[0], _cacheGeoState[1] };

    ID3D12DescriptorHeap* heaps[] = { slot.heap.Get() };

    if (doHudBand)
    {
        if (uiUsable)
            transition(frame.uiMask, uiCur, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        else
        {
            transition(frame.hudless, hudCur, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            transition(frame.presentCopy, presentCur, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }

        transition(_hudBandRaw.Get(), bandRawCur, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        transition(_hudBandH.Get(), bandHCur, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        transition(_hudBand.Get(), bandCur, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        flushBarriers();

        cmdList->SetDescriptorHeaps(1, heaps);
        cmdList->SetComputeRootSignature(_rootSignature.Get());
        cmdList->SetComputeRootConstantBufferView(0, slot.constantBuffer->GetGPUVirtualAddress());
        cmdList->SetComputeRootDescriptorTable(1, srvGpu);
        cmdList->SetComputeRootDescriptorTable(2, uavGpu);

        const UINT bandGroupsX = (bandWidth + 7) / 8;
        const UINT bandGroupsY = (bandHeight + 7) / 8;

        cmdList->SetPipelineState(_psoHudBandRaw.Get());
        cmdList->Dispatch(bandGroupsX, bandGroupsY, 1);

        transition(_hudBandRaw.Get(), bandRawCur, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        flushBarriers();

        cmdList->SetPipelineState(_psoHudBandH.Get());
        cmdList->Dispatch(bandGroupsX, bandGroupsY, 1);

        transition(_hudBandH.Get(), bandHCur, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        flushBarriers();

        cmdList->SetPipelineState(_psoHudBandV.Get());
        cmdList->Dispatch(bandGroupsX, bandGroupsY, 1);
    }

    if (doCacheUpdate)
    {
        transition(frame.depth, depthCur, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        transition(frame.hudless, hudCur, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        transition(_cacheColor[prevIdx].Get(), cacheColorCur[prevIdx], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        transition(_cacheGeo[prevIdx].Get(), cacheGeoCur[prevIdx], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        transition(_cacheColor[writeIdx].Get(), cacheColorCur[writeIdx], D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        transition(_cacheGeo[writeIdx].Get(), cacheGeoCur[writeIdx], D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        flushBarriers();

        cmdList->SetDescriptorHeaps(1, heaps);
        cmdList->SetComputeRootSignature(_rootSignature.Get());
        cmdList->SetComputeRootConstantBufferView(0, slot.constantBuffer->GetGPUVirtualAddress());
        cmdList->SetComputeRootDescriptorTable(1, srvGpu);
        cmdList->SetComputeRootDescriptorTable(2, uavGpu);
        cmdList->SetPipelineState(_psoCache.Get());

        const UINT groups = (CacheSize + 7) / 8;
        cmdList->Dispatch(groups, groups, 6); // six cube faces
    }

    transition(frame.hudless, hudCur, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    transition(frame.presentCopy, presentCur, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    if (uiUsable)
        transition(frame.uiMask, uiCur, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    if (frame.fakePresent != nullptr)
        transition(frame.fakePresent, fakeCur, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    transition(_hudBand.Get(), bandCur, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    if (doCacheUpdate)
    {
        transition(_cacheColor[writeIdx].Get(), cacheColorCur[writeIdx], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(_cacheGeo[writeIdx].Get(), cacheGeoCur[writeIdx], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(_cacheColor[prevIdx].Get(), cacheColorCur[prevIdx], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(_cacheGeo[prevIdx].Get(), cacheGeoCur[prevIdx], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    else
    {
        transition(_cacheColor[curIdx].Get(), cacheColorCur[curIdx], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(_cacheGeo[curIdx].Get(), cacheGeoCur[curIdx], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }

    transition(frame.target, targetCur, D3D12_RESOURCE_STATE_RENDER_TARGET);
    flushBarriers();

    cmdList->SetDescriptorHeaps(1, heaps);
    cmdList->SetGraphicsRootSignature(_rootSignature.Get());
    cmdList->SetPipelineState(_pso.Get());
    cmdList->SetGraphicsRootConstantBufferView(0, slot.constantBuffer->GetGPUVirtualAddress());
    cmdList->SetGraphicsRootDescriptorTable(1, srvGpu);
    cmdList->SetGraphicsRootDescriptorTable(2, uavGpu);

    D3D12_VIEWPORT viewport {};
    viewport.TopLeftX = 0.0f;
    viewport.TopLeftY = 0.0f;
    viewport.Width = static_cast<float>(screenWidth);
    viewport.Height = static_cast<float>(screenHeight);
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;

    D3D12_RECT scissor {};
    scissor.left = 0;
    scissor.top = 0;
    scissor.right = static_cast<LONG>(screenWidth);
    scissor.bottom = static_cast<LONG>(screenHeight);

    cmdList->RSSetViewports(1, &viewport);
    cmdList->RSSetScissorRects(1, &scissor);
    cmdList->OMSetRenderTargets(1, &slot.rtvCpu, FALSE, nullptr);
    cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmdList->DrawInstanced(3, 1, 0, 0);

    transition(frame.depth, depthCur, frame.depthState);
    transition(frame.hudless, hudCur, frame.hudlessState);
    transition(frame.presentCopy, presentCur, frame.presentCopyState);

    if (uiUsable)
        transition(frame.uiMask, uiCur, frame.uiMaskState);

    if (frame.fakePresent != nullptr)
        transition(frame.fakePresent, fakeCur, frame.fakePresentState);

    transition(frame.target, targetCur, frame.targetState);
    flushBarriers();

    _hudBandRawState = bandRawCur;
    _hudBandHState = bandHCur;
    _hudBandState = bandCur;
    _cacheColorState[0] = cacheColorCur[0];
    _cacheColorState[1] = cacheColorCur[1];
    _cacheGeoState[0] = cacheGeoCur[0];
    _cacheGeoState[1] = cacheGeoCur[1];

    if (doCacheUpdate)
    {
        _cacheCurrent = writeIdx;
        _cacheValid = true;
        _lastCacheFrameId = batch.FrameId;
        _cacheScreenWidth = screenWidth;
        _cacheScreenHeight = screenHeight;

        if (!_cacheInfoLogged)
        {
            _cacheInfoLogged = true;
            LOG_INFO("Frame Warp: AMDNR direction cache updated ({}x{}x6, reset {}, frame {})", CacheSize, CacheSize,
                     p.CacheReset != 0 ? "yes" : "no", batch.FrameId);
        }
    }

    return true;
}
