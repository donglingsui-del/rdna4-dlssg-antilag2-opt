#pragma once

#include "Warp_Common.h"

#include <d3d12.h>
#include <dxgiformat.h>
#include <wrl/client.h>

// Inputs of one presented frame for the AMDNR frame warp pipeline.
struct WarpFrameInputs
{
    ID3D12Resource* target = nullptr;
    D3D12_RESOURCE_STATES targetState = D3D12_RESOURCE_STATE_PRESENT;

    ID3D12Resource* hudless = nullptr;
    D3D12_RESOURCE_STATES hudlessState = D3D12_RESOURCE_STATE_COMMON;

    ID3D12Resource* presentCopy = nullptr;
    D3D12_RESOURCE_STATES presentCopyState = D3D12_RESOURCE_STATE_COPY_SOURCE;

    ID3D12Resource* fakePresent = nullptr; // generated frame image (FakeFrame = 1)
    D3D12_RESOURCE_STATES fakePresentState = D3D12_RESOURCE_STATE_COMMON;

    ID3D12Resource* depth = nullptr;
    D3D12_RESOURCE_STATES depthState = D3D12_RESOURCE_STATE_COMMON;

    // The game's UI layer (UIColorAndAlpha) whose alpha is the HUD coverage; optional, without it the HUD mask uses
    // the HUD-less difference
    ID3D12Resource* uiMask = nullptr;
    D3D12_RESOURCE_STATES uiMaskState = D3D12_RESOURCE_STATE_COMMON;

    // Rows of the target view ray -> source frame view ray rotation (column vector convention, row major)
    float matrix[9] {};
    // Rows of the generated frame view -> real game frame view rotation (identity on real frames)
    float backMatrix[9] { 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f };
    // Camera basis of the frame whose pixels are sampled (world space)
    float cameraRight[3] {};
    float cameraUp[3] {};
    float cameraForward[3] {};

    // First warped frame of the batch recomputes the HUD band mask
    bool runHudMask = false;
    // Real frame of the batch updates the direction cache
    bool updateCache = false;
    // Warp diagnostic mode: 0 normal, 6 no HUD lock, 7 zone debug, 9 stretch edge, 10 soft edge, 11 static tint
    uint32_t mode = 0;
};

// AMDNR Native Frame Warp render pass: HUD band mask (three compute passes), world direction cache update (compute)
// and the reprojection (full-screen pixel shader into the target back buffer).
class Warp_Dx12
{
  public:
    explicit Warp_Dx12(ID3D12Device* device);
    ~Warp_Dx12();

    Warp_Dx12(const Warp_Dx12&) = delete;
    Warp_Dx12& operator=(const Warp_Dx12&) = delete;

    bool IsValid() const
    {
        return _device != nullptr && _rootSignature != nullptr && _slotsReady && _cacheReady;
    }

    // Why the last Record call failed, null after a successful one
    const char* LastError() const { return _lastError; }

    // Records the warp, leaving every input resource in the state it was passed in and the target in targetState.
    // Does not close or execute the command list. Fails before touching the list when it cannot run.
    bool Record(ID3D12GraphicsCommandList* cmdList, const WarpBatch& batch, const WarpFrameInputs& frame);

  private:
    static constexpr uint32_t RingSize = 16;
    static constexpr uint32_t SrvCount = 14; // t0..t13
    static constexpr uint32_t UavCount = 5;  // u1..u5
    static constexpr uint32_t CacheSize = 256;

    struct Slot
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> constantBuffer;
        void* mapped = nullptr;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap; // shader visible CBV_SRV_UAV: SrvCount + UavCount
        D3D12_CPU_DESCRIPTOR_HANDLE cpuBase {};
        D3D12_GPU_DESCRIPTOR_HANDLE gpuBase {};
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvHeap;
        D3D12_CPU_DESCRIPTOR_HANDLE rtvCpu {};
    };

    bool CreateRootSignature();
    bool CreateSlots();
    bool CreateCacheResources();
    bool EnsurePipelines(DXGI_FORMAT targetFormat);
    bool EnsureHudBand(uint32_t width, uint32_t height);
    void ReleaseHudBand();
    void ReleaseObjects();

    ID3D12Device* _device = nullptr;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> _rootSignature;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> _pso;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> _psoCache;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> _psoHudBandRaw;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> _psoHudBandH;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> _psoHudBandV;
    DXGI_FORMAT _psoFormat = DXGI_FORMAT_UNKNOWN;
    bool _computePipelinesReady = false;
    Slot _slots[RingSize];
    uint32_t _ring = 0;
    uint32_t _srvIncrement = 0;
    uint32_t _rtvIncrement = 0;
    bool _slotsReady = false;

    // Coarse HUD band mask (R8_UNORM, 1/8 resolution): raw coverage and the horizontal / vertical dilation passes
    Microsoft::WRL::ComPtr<ID3D12Resource> _hudBandRaw;
    Microsoft::WRL::ComPtr<ID3D12Resource> _hudBandH;
    Microsoft::WRL::ComPtr<ID3D12Resource> _hudBand;
    uint32_t _hudBandWidth = 0;
    uint32_t _hudBandHeight = 0;
    D3D12_RESOURCE_STATES _hudBandRawState = D3D12_RESOURCE_STATE_COMMON;
    D3D12_RESOURCE_STATES _hudBandHState = D3D12_RESOURCE_STATE_COMMON;
    D3D12_RESOURCE_STATES _hudBandState = D3D12_RESOURCE_STATE_COMMON;
    bool _hudBandReady = false;

    // Direction cache cubemaps, two sets for ping pong
    Microsoft::WRL::ComPtr<ID3D12Resource> _cacheColor[2];
    Microsoft::WRL::ComPtr<ID3D12Resource> _cacheGeo[2];
    D3D12_RESOURCE_STATES _cacheColorState[2] = { D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON };
    D3D12_RESOURCE_STATES _cacheGeoState[2] = { D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON };
    uint32_t _cacheCurrent = 0;
    bool _cacheValid = false;
    bool _cacheReady = false;
    uint64_t _lastCacheFrameId = UINT64_MAX;
    uint32_t _cacheScreenWidth = 0;
    uint32_t _cacheScreenHeight = 0;

    bool _paramInfoLogged = false;
    int _hudMaskSourceLogged = -1; // 0 HUD-less difference, 1 UI layer, 2 HUD lock off
    bool _uiMaskWarnLogged = false;
    bool _cacheInfoLogged = false;
    const char* _lastError = nullptr;
};
