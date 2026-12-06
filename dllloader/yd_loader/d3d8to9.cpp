// d3d8to9 - Direct3D 8 to Direct3D 9 translation layer
// Copyright (C) 2015 Patrick Mours. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause
// See licenses/d3d8to9.BSD-2-Clause.txt for the full license text.
#include "d3d8to9.hpp"
#include <algorithm>
#include <cfloat>
#include <cstring>
#include <unordered_map>

struct VertexShaderInfo
{
    IDirect3DVertexShader9* Shader = nullptr;
    IDirect3DVertexDeclaration9* Declaration = nullptr;
    std::vector<DWORD> DeclarationTokens;
    std::vector<DWORD> FunctionTokens;
};

namespace
{
    constexpr D3DFORMAT kAdapterFormats[] = {
        D3DFMT_A8R8G8B8,
        D3DFMT_X8R8G8B8,
        D3DFMT_R5G6B5,
        D3DFMT_X1R5G5B5,
        D3DFMT_A1R5G5B5,
        D3DFMT_A2R10G10B10
    };

    UINT CalcTextureSize(UINT Width, UINT Height, UINT Depth, D3DFORMAT Format)
    {
        switch (static_cast<DWORD>(Format))
        {
        default:
        case D3DFMT_UNKNOWN:
            return 0;
        case D3DFMT_R3G3B2:
        case D3DFMT_A8:
        case D3DFMT_P8:
        case D3DFMT_L8:
        case D3DFMT_A4L4:
            return Width * Height * Depth;
        case D3DFMT_R5G6B5:
        case D3DFMT_X1R5G5B5:
        case D3DFMT_A1R5G5B5:
        case D3DFMT_A4R4G4B4:
        case D3DFMT_A8R3G3B2:
        case D3DFMT_X4R4G4B4:
        case D3DFMT_A8P8:
        case D3DFMT_A8L8:
        case D3DFMT_V8U8:
        case D3DFMT_L6V5U5:
        case D3DFMT_D16_LOCKABLE:
        case D3DFMT_D15S1:
        case D3DFMT_D16:
        case D3DFMT_UYVY:
        case D3DFMT_YUY2:
            return Width * 2 * Height * Depth;
        case D3DFMT_R8G8B8:
            return Width * 3 * Height * Depth;
        case D3DFMT_A8R8G8B8:
        case D3DFMT_X8R8G8B8:
        case D3DFMT_A2B10G10R10:
        case D3DFMT_A2R10G10B10:
        case D3DFMT_A8B8G8R8:
        case D3DFMT_X8B8G8R8:
        case D3DFMT_G16R16:
        case D3DFMT_X8L8V8U8:
        case D3DFMT_Q8W8V8U8:
        case D3DFMT_V16U16:
        case D3DFMT_W11V11U10:
        case D3DFMT_A2W10V10U10:
        case D3DFMT_D32:
        case D3DFMT_D24S8:
        case D3DFMT_D24X8:
        case D3DFMT_D24X4S4:
            return Width * 4 * Height * Depth;
        case D3DFMT_DXT1:
            return ((Width + 3) >> 2) * ((Height + 3) >> 2) * 8 * Depth;
        case D3DFMT_DXT2:
        case D3DFMT_DXT3:
        case D3DFMT_DXT4:
        case D3DFMT_DXT5:
            return ((Width + 3) >> 2) * ((Height + 3) >> 2) * 16 * Depth;
        }
    }

    void ConvertCaps(D3DCAPS9& input, D3DCAPS8& output)
    {
        std::memcpy(&output, &input, sizeof(D3DCAPS8));
        output.Caps2 |= D3DCAPS2_CANRENDERWINDOWED;
        output.VertexShaderVersion = D3DVS_VERSION_8(1, 1);
        output.PixelShaderVersion = D3DPS_VERSION_8(1, 4);
        output.MaxVertexShaderConst = std::min(input.MaxVertexShaderConst, 256lu);
        output.MaxPixelShaderValue = std::min(input.PixelShader1xMaxValue, FLT_MAX);
    }

    void ConvertVolumeDesc(D3DVOLUME_DESC& input, D3DVOLUME_DESC8& output)
    {
        output.Format = input.Format;
        output.Type = input.Type;
        output.Usage = input.Usage;
        output.Pool = input.Pool;
        output.Size = CalcTextureSize(input.Width, input.Height, input.Depth, input.Format);
        output.Width = input.Width;
        output.Height = input.Height;
        output.Depth = input.Depth;
    }

    void ConvertSurfaceDesc(D3DSURFACE_DESC& input, D3DSURFACE_DESC8& output)
    {
        output.Format = input.Format;
        output.Type = input.Type;
        output.Usage = input.Usage;
        output.Pool = input.Pool;
        output.Size = CalcTextureSize(input.Width, input.Height, 1, input.Format);
        output.MultiSampleType = input.MultiSampleType;
        output.Width = input.Width;
        output.Height = input.Height;
    }

    void ConvertPresentParameters(D3DPRESENT_PARAMETERS8& input, D3DPRESENT_PARAMETERS& output)
    {
        output.BackBufferWidth = input.BackBufferWidth;
        output.BackBufferHeight = input.BackBufferHeight;
        output.BackBufferFormat = input.BackBufferFormat;
        output.BackBufferCount = input.BackBufferCount;
        output.MultiSampleType = input.MultiSampleType;
        output.MultiSampleQuality = 0;
        output.SwapEffect = input.SwapEffect;
        output.hDeviceWindow = input.hDeviceWindow;
        output.Windowed = input.Windowed;
        output.EnableAutoDepthStencil = input.EnableAutoDepthStencil;
        output.AutoDepthStencilFormat = input.AutoDepthStencilFormat;
        output.Flags = input.Flags;
        output.FullScreen_RefreshRateInHz = input.FullScreen_RefreshRateInHz;
        output.PresentationInterval = input.FullScreen_PresentationInterval;

        if (input.SwapEffect == D3DSWAPEFFECT_COPY_VSYNC)
        {
            output.SwapEffect = D3DSWAPEFFECT_COPY;
            if (output.Windowed && output.PresentationInterval == D3DPRESENT_INTERVAL_DEFAULT)
            {
                output.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
            }
        }

        if (input.Windowed)
        {
            output.FullScreen_RefreshRateInHz = 0;
            if (output.PresentationInterval == D3DPRESENT_INTERVAL_DEFAULT)
            {
                output.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
            }
        }

        if (input.MultiSampleType != D3DMULTISAMPLE_NONE)
        {
            output.SwapEffect = D3DSWAPEFFECT_DISCARD;
            output.Flags &= ~D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
        }
    }

    void ConvertAdapterIdentifier(D3DADAPTER_IDENTIFIER9& input, D3DADAPTER_IDENTIFIER8& output)
    {
        std::memcpy(output.Driver, input.Driver, MAX_DEVICE_IDENTIFIER_STRING);
        std::memcpy(output.Description, input.Description, MAX_DEVICE_IDENTIFIER_STRING);
        output.DriverVersion = input.DriverVersion;
        output.VendorId = input.VendorId;
        output.DeviceId = input.DeviceId;
        output.SubSysId = input.SubSysId;
        output.Revision = input.Revision;
        output.DeviceIdentifier = input.DeviceIdentifier;
        output.WHQLLevel = input.WHQLLevel;
    }

    template <typename WrapperType>
    class PrivateDataHolder final : public IUnknown
    {
    public:
        explicit PrivateDataHolder(WrapperType* wrapper) noexcept : Wrapper(wrapper) {}
        WrapperType* Wrapper;
        LONG RefCount = 0;

        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override
        {
            if (ppvObj == nullptr) return E_POINTER;
            if (riid == __uuidof(IUnknown))
            {
                AddRef();
                *ppvObj = this;
                return S_OK;
            }
            *ppvObj = nullptr;
            return E_NOINTERFACE;
        }

        ULONG STDMETHODCALLTYPE AddRef() override
        {
            return static_cast<ULONG>(InterlockedIncrement(&RefCount));
        }

        ULONG STDMETHODCALLTYPE Release() override
        {
            const LONG ref = InterlockedDecrement(&RefCount);
            if (ref == 0)
            {
                delete Wrapper;
                delete this;
            }
            return static_cast<ULONG>(ref);
        }
    };

    constexpr GUID kInternalWrapperGuid = { 0x7e4d9a31, 0x5b82, 0x4c19, { 0x9a, 0x64, 0xd2, 0x18, 0xfe, 0x37, 0x41, 0x09 } };
    SRWLOCK g_wrapperRegistryLock = SRWLOCK_INIT;
    std::unordered_map<IDirect3DSwapChain9*, Direct3DSwapChain8*> g_swapChainWrappers;

    Direct3DSwapChain8* GetOrCreateSwapChainWrapper(Direct3DDevice8* device, IDirect3DSwapChain9* proxy)
    {
        if (proxy == nullptr)
        {
            return nullptr;
        }
        AcquireSRWLockExclusive(&g_wrapperRegistryLock);
        auto it = g_swapChainWrappers.find(proxy);
        if (it != g_swapChainWrappers.end() && it->second != nullptr && it->second->TryAddRef())
        {
            Direct3DSwapChain8* existing = it->second;
            ReleaseSRWLockExclusive(&g_wrapperRegistryLock);
            proxy->Release();
            return existing;
        }
        auto* wrapper = new Direct3DSwapChain8(device, proxy);
        g_swapChainWrappers[proxy] = wrapper;
        ReleaseSRWLockExclusive(&g_wrapperRegistryLock);
        return wrapper;
    }

    void UnregisterSwapChainWrapper(IDirect3DSwapChain9* proxy, Direct3DSwapChain8* wrapper)
    {
        if (proxy == nullptr) return;
        AcquireSRWLockExclusive(&g_wrapperRegistryLock);
        auto it = g_swapChainWrappers.find(proxy);
        if (it != g_swapChainWrappers.end() && it->second == wrapper)
        {
            g_swapChainWrappers.erase(it);
        }
        ReleaseSRWLockExclusive(&g_wrapperRegistryLock);
    }

    template <typename ProxyType>
    ULONG AddRefChildWrapper(ProxyType* proxy, LONG& unattachedRefCount)
    {
        if (unattachedRefCount != 0)
        {
            InterlockedIncrement(&unattachedRefCount);
        }
        return proxy->AddRef();
    }

    template <typename WrapperType, typename ProxyType>
    ULONG ReleaseChildWrapper(WrapperType* wrapper, ProxyType* proxy, LONG& unattachedRefCount)
    {
        // Sample ownership mode BEFORE proxy->Release(): for attached wrappers, proxy->Release()
        // may destroy the D3DSPD_IUNKNOWN PrivateDataHolder and delete 'wrapper' synchronously.
        const bool unattached = (unattachedRefCount != 0);
        const ULONG ref = proxy->Release();
        if (unattached && InterlockedDecrement(&unattachedRefCount) == 0)
        {
            delete wrapper;
        }
        return ref;
    }

    // Thread-safe wrapper lookup/registration using D3DSPD_IUNKNOWN so child resources are
    // freed when D3D9 destroys their proxy without concurrent SetPrivateData overwrite UAF.
    // If SetPrivateData fails, the wrapper manages its own independent refcount without any
    // global raw-proxy map (preventing stale-pointer Type Confusion and multi-threaded ABA/UAF).
    template <typename WrapperType, typename ProxyType>
    WrapperType* GetOrCreateWrapper(Direct3DDevice8* device, ProxyType* proxy)
    {
        if (proxy == nullptr)
        {
            return nullptr;
        }
        // Fast path: shared lock lookup avoids exclusive contention for already-wrapped proxies (PP-11).
        {
            AcquireSRWLockShared(&g_wrapperRegistryLock);
            IUnknown* unk = nullptr;
            DWORD size = sizeof(unk);
            if (SUCCEEDED(proxy->GetPrivateData(kInternalWrapperGuid, &unk, &size)) && unk != nullptr)
            {
                WrapperType* wrapper = static_cast<PrivateDataHolder<WrapperType>*>(unk)->Wrapper;
                unk->Release();
                if (wrapper != nullptr)
                {
                    ReleaseSRWLockShared(&g_wrapperRegistryLock);
                    return wrapper;
                }
            }
            ReleaseSRWLockShared(&g_wrapperRegistryLock);
        }

        AcquireSRWLockExclusive(&g_wrapperRegistryLock);
        IUnknown* unk = nullptr;
        DWORD size = sizeof(unk);
        if (SUCCEEDED(proxy->GetPrivateData(kInternalWrapperGuid, &unk, &size)) && unk != nullptr)
        {
            WrapperType* wrapper = static_cast<PrivateDataHolder<WrapperType>*>(unk)->Wrapper;
            unk->Release();
            if (wrapper != nullptr)
            {
                ReleaseSRWLockExclusive(&g_wrapperRegistryLock);
                return wrapper;
            }
        }
        auto* wrapper = new WrapperType(device, proxy);
        auto* holder = new PrivateDataHolder<WrapperType>(wrapper);
        if (FAILED(proxy->SetPrivateData(kInternalWrapperGuid, holder, sizeof(IUnknown*), D3DSPD_IUNKNOWN)))
        {
            holder->Wrapper = nullptr;
            delete holder;
            wrapper->MarkUnattached();
        }
        ReleaseSRWLockExclusive(&g_wrapperRegistryLock);
        return wrapper;
    }

    // R-08: Fast path for brand-new D3D9 proxies returned by CreateTexture/CreateVertexBuffer/etc.
    // The proxy has not been published to any other thread yet, so skip g_wrapperRegistryLock and
    // two guaranteed-to-fail GetPrivateData calls while keeping PrivateDataHolder semantics identical.
    template <typename WrapperType, typename ProxyType>
    WrapperType* CreateNewWrapper(Direct3DDevice8* device, ProxyType* proxy, bool supportsDiscard)
    {
        if (proxy == nullptr)
        {
            return nullptr;
        }
        auto* wrapper = new WrapperType(device, proxy, supportsDiscard);
        auto* holder = new PrivateDataHolder<WrapperType>(wrapper);
        if (FAILED(proxy->SetPrivateData(kInternalWrapperGuid, holder, sizeof(IUnknown*), D3DSPD_IUNKNOWN)))
        {
            holder->Wrapper = nullptr;
            delete holder;
            wrapper->MarkUnattached();
        }
        return wrapper;
    }

    // Fast vtable-based texture wrapper extraction avoiding per-SetTexture QI/AddRef/Release (PP-11).
    std::atomic<const void*> g_texture8Vtable{ nullptr };
    std::atomic<const void*> g_cubeTexture8Vtable{ nullptr };
    std::atomic<const void*> g_volumeTexture8Vtable{ nullptr };

    IDirect3DBaseTexture9* ExtractBaseTexture9Fast(IUnknown* unk)
    {
        if (unk == nullptr)
        {
            return nullptr;
        }
        const void* const vtbl = *reinterpret_cast<const void* const*>(unk);
        if (vtbl == g_texture8Vtable.load(std::memory_order_acquire))
        {
            return static_cast<Direct3DTexture8*>(unk)->GetProxyInterface();
        }
        if (vtbl == g_cubeTexture8Vtable.load(std::memory_order_acquire))
        {
            return static_cast<Direct3DCubeTexture8*>(unk)->GetProxyInterface();
        }
        if (vtbl == g_volumeTexture8Vtable.load(std::memory_order_acquire))
        {
            return static_cast<Direct3DVolumeTexture8*>(unk)->GetProxyInterface();
        }

        void* ptr = nullptr;
        if (SUCCEEDED(unk->QueryInterface(__uuidof(Direct3DTexture8), &ptr)))
        {
            auto* t = static_cast<Direct3DTexture8*>(ptr);
            IDirect3DBaseTexture9* res = t->GetProxyInterface();
            t->Release();
            return res;
        }
        if (SUCCEEDED(unk->QueryInterface(__uuidof(Direct3DCubeTexture8), &ptr)))
        {
            auto* t = static_cast<Direct3DCubeTexture8*>(ptr);
            IDirect3DBaseTexture9* res = t->GetProxyInterface();
            t->Release();
            return res;
        }
        if (SUCCEEDED(unk->QueryInterface(__uuidof(Direct3DVolumeTexture8), &ptr)))
        {
            auto* t = static_cast<Direct3DVolumeTexture8*>(ptr);
            IDirect3DBaseTexture9* res = t->GetProxyInterface();
            t->Release();
            return res;
        }
        return nullptr;
    }
}

extern "C" Direct3D8* WINAPI Direct3DCreate8(UINT /*SDKVersion*/)
{
    HMODULE hD3D9 = GetModuleHandleW(L"d3d9.dll");
    if (!hD3D9)
    {
        hD3D9 = LoadLibraryW(L"d3d9.dll");
    }
    if (!hD3D9)
    {
        return nullptr;
    }

    using Direct3DCreate9_t = IDirect3D9* (WINAPI*)(UINT);
    auto pDirect3DCreate9 = reinterpret_cast<Direct3DCreate9_t>(GetProcAddress(hD3D9, "Direct3DCreate9"));
    if (!pDirect3DCreate9)
    {
        return nullptr;
    }

    IDirect3D9* const d3d = pDirect3DCreate9(D3D_SDK_VERSION);
    if (d3d == nullptr)
    {
        return nullptr;
    }

    return new Direct3D8(d3d);
}

// ============================================================================
// Direct3D8
// ============================================================================

Direct3D8::Direct3D8(IDirect3D9* ProxyInterface) : ProxyInterface(ProxyInterface)
{
    D3DDISPLAYMODE pMode{};
    CurrentAdapterCount = ProxyInterface->GetAdapterCount();
    if (CurrentAdapterCount > 64)
    {
        CurrentAdapterCount = 64;
    }

    for (UINT Adapter = 0; Adapter < CurrentAdapterCount; ++Adapter)
    {
        for (D3DFORMAT Format : kAdapterFormats)
        {
            const UINT Count = ProxyInterface->GetAdapterModeCount(Adapter, Format);
            for (UINT Mode = 0; Mode < Count; ++Mode)
            {
                if (SUCCEEDED(ProxyInterface->EnumAdapterModes(Adapter, Format, Mode, &pMode)))
                {
                    CurrentAdapterModes[Adapter].push_back(pMode);
                    CurrentAdapterModeCount[Adapter]++;
                }
            }
        }
    }
}

Direct3D8::~Direct3D8()
{
    if (ProxyInterface != nullptr)
    {
        ProxyInterface->Release();
    }
}

HRESULT STDMETHODCALLTYPE Direct3D8::QueryInterface(REFIID riid, void** ppvObj)
{
    if (ppvObj == nullptr)
    {
        return E_POINTER;
    }
    if (riid == __uuidof(this) || riid == __uuidof(IUnknown))
    {
        AddRef();
        *ppvObj = this;
        return S_OK;
    }
    *ppvObj = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE Direct3D8::AddRef()
{
    return static_cast<ULONG>(InterlockedIncrement(&RefCount));
}

ULONG STDMETHODCALLTYPE Direct3D8::Release()
{
    const LONG ref = InterlockedDecrement(&RefCount);
    if (ref == 0)
    {
        delete this;
    }
    return static_cast<ULONG>(ref);
}

HRESULT STDMETHODCALLTYPE Direct3D8::RegisterSoftwareDevice(void* pInitializeFunction)
{
    return ProxyInterface->RegisterSoftwareDevice(pInitializeFunction);
}

UINT STDMETHODCALLTYPE Direct3D8::GetAdapterCount()
{
    return CurrentAdapterCount;
}

HRESULT STDMETHODCALLTYPE Direct3D8::GetAdapterIdentifier(UINT Adapter, DWORD Flags, D3DADAPTER_IDENTIFIER8* pIdentifier)
{
    if (pIdentifier == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    D3DADAPTER_IDENTIFIER9 AdapterIdentifier;
    if ((Flags & 2 /* D3DENUM_NO_WHQL_LEVEL */) == 0)
    {
        Flags |= D3DENUM_WHQL_LEVEL;
    }
    else
    {
        Flags &= ~2u;
    }
    const HRESULT hr = ProxyInterface->GetAdapterIdentifier(Adapter, Flags, &AdapterIdentifier);
    if (FAILED(hr))
    {
        return hr;
    }
    ConvertAdapterIdentifier(AdapterIdentifier, *pIdentifier);
    return D3D_OK;
}

UINT STDMETHODCALLTYPE Direct3D8::GetAdapterModeCount(UINT Adapter)
{
    if (Adapter >= CurrentAdapterCount)
    {
        return 0;
    }
    return CurrentAdapterModeCount[Adapter];
}

HRESULT STDMETHODCALLTYPE Direct3D8::EnumAdapterModes(UINT Adapter, UINT Mode, D3DDISPLAYMODE* pMode)
{
    if (pMode == nullptr || Adapter >= CurrentAdapterCount || Mode >= CurrentAdapterModeCount[Adapter])
    {
        return D3DERR_INVALIDCALL;
    }
    *pMode = CurrentAdapterModes[Adapter].at(Mode);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3D8::GetAdapterDisplayMode(UINT Adapter, D3DDISPLAYMODE* pMode)
{
    return ProxyInterface->GetAdapterDisplayMode(Adapter, pMode);
}

HRESULT STDMETHODCALLTYPE Direct3D8::CheckDeviceType(UINT Adapter, D3DDEVTYPE CheckType, D3DFORMAT DisplayFormat, D3DFORMAT BackBufferFormat, BOOL Windowed)
{
    return ProxyInterface->CheckDeviceType(Adapter, CheckType, DisplayFormat, BackBufferFormat, Windowed);
}

HRESULT STDMETHODCALLTYPE Direct3D8::CheckDeviceFormat(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat, DWORD Usage, D3DRESOURCETYPE RType, D3DFORMAT CheckFormat)
{
    if (CheckFormat == D3DFMT_UYVY || CheckFormat == D3DFMT_YUY2 || CheckFormat == MAKEFOURCC('Y', 'V', '1', '2') || CheckFormat == MAKEFOURCC('N', 'V', '1', '2'))
    {
        return D3DERR_NOTAVAILABLE;
    }
    return ProxyInterface->CheckDeviceFormat(Adapter, DeviceType, AdapterFormat, Usage, RType, CheckFormat);
}

HRESULT STDMETHODCALLTYPE Direct3D8::CheckDeviceMultiSampleType(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT SurfaceFormat, BOOL Windowed, D3DMULTISAMPLE_TYPE MultiSampleType)
{
    return ProxyInterface->CheckDeviceMultiSampleType(Adapter, DeviceType, SurfaceFormat, Windowed, MultiSampleType, nullptr);
}

HRESULT STDMETHODCALLTYPE Direct3D8::CheckDepthStencilMatch(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat, D3DFORMAT RenderTargetFormat, D3DFORMAT DepthStencilFormat)
{
    return ProxyInterface->CheckDepthStencilMatch(Adapter, DeviceType, AdapterFormat, RenderTargetFormat, DepthStencilFormat);
}

HRESULT STDMETHODCALLTYPE Direct3D8::GetDeviceCaps(UINT Adapter, D3DDEVTYPE DeviceType, D3DCAPS8* pCaps)
{
    if (pCaps == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    D3DCAPS9 DeviceCaps;
    const HRESULT hr = ProxyInterface->GetDeviceCaps(Adapter, DeviceType, &DeviceCaps);
    if (FAILED(hr))
    {
        return hr;
    }
    ConvertCaps(DeviceCaps, *pCaps);
    return D3D_OK;
}

HMONITOR STDMETHODCALLTYPE Direct3D8::GetAdapterMonitor(UINT Adapter)
{
    return ProxyInterface->GetAdapterMonitor(Adapter);
}

HRESULT STDMETHODCALLTYPE Direct3D8::CreateDevice(UINT Adapter, D3DDEVTYPE DeviceType, HWND hFocusWindow, DWORD BehaviorFlags, D3DPRESENT_PARAMETERS8* pPresentationParameters, Direct3DDevice8** ppReturnedDeviceInterface)
{
    if (pPresentationParameters == nullptr || ppReturnedDeviceInterface == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppReturnedDeviceInterface = nullptr;

    D3DPRESENT_PARAMETERS PresentParams;
    ConvertPresentParameters(*pPresentationParameters, PresentParams);

    IDirect3DDevice9* DeviceInterface = nullptr;
    const HRESULT hr = ProxyInterface->CreateDevice(Adapter, DeviceType, hFocusWindow, BehaviorFlags, &PresentParams, &DeviceInterface);
    if (FAILED(hr))
    {
        return hr;
    }

    pPresentationParameters->BackBufferWidth = PresentParams.BackBufferWidth;
    pPresentationParameters->BackBufferHeight = PresentParams.BackBufferHeight;
    pPresentationParameters->BackBufferFormat = PresentParams.BackBufferFormat;
    pPresentationParameters->BackBufferCount = PresentParams.BackBufferCount;

    *ppReturnedDeviceInterface = new Direct3DDevice8(this, DeviceInterface, (PresentParams.Flags & D3DPRESENTFLAG_DISCARD_DEPTHSTENCIL) != 0);

    if (pPresentationParameters->Flags & 0x100 /* D3DPRESENTFLAG_WIDESCREEN */)
    {
        // Reserved flag handling
    }

    return D3D_OK;
}

// ============================================================================
// Direct3DDevice8
// ============================================================================

Direct3DDevice8::Direct3DDevice8(Direct3D8* d3d, IDirect3DDevice9* ProxyInterface, BOOL EnableZBufferDiscarding)
    : D3D(d3d), ProxyInterface(ProxyInterface), ZBufferDiscarding(EnableZBufferDiscarding)
{
    if (D3D != nullptr)
    {
        D3D->AddRef();
    }
}

void Direct3DDevice8::AddInternalRef()
{
    InterlockedIncrement(&LiveRefCount);
}

void Direct3DDevice8::ReleaseInternalRef()
{
    if (InterlockedDecrement(&LiveRefCount) == 0)
    {
        delete this;
    }
}

void Direct3DDevice8::AcquireFromChild(IDirect3DDevice9* dev9)
{
    bool releaseExtraProxyRef = false;
    AcquireSRWLockExclusive(&LifecycleLock);
    const LONG ref = ++RefCount;
    if (ref == 1)
    {
        AddInternalRef();
    }
    else
    {
        releaseExtraProxyRef = true;
    }
    ReleaseSRWLockExclusive(&LifecycleLock);
    if (releaseExtraProxyRef && dev9 != nullptr)
    {
        dev9->Release();
    }
}

void Direct3DDevice8::ReleaseStateBlocks()
{
    std::unordered_map<DWORD, IDirect3DStateBlock9*> stateBlocks;
    AcquireSRWLockExclusive(&LifecycleLock);
    stateBlocks.swap(AllocatedStateBlocks);
    ReleaseSRWLockExclusive(&LifecycleLock);

    for (auto& kv : stateBlocks)
    {
        if (kv.second != nullptr)
        {
            kv.second->Release();
        }
    }
}

void Direct3DDevice8::ReleaseOwnedResources()
{
    std::unordered_map<DWORD, VertexShaderInfo*> vertexShaders;
    std::unordered_map<DWORD, IDirect3DPixelShader9*> pixelShaders;
    std::unordered_map<DWORD, IDirect3DStateBlock9*> stateBlocks;

    AcquireSRWLockExclusive(&LifecycleLock);
    vertexShaders.swap(AllocatedVertexShaders);
    pixelShaders.swap(AllocatedPixelShaders);
    stateBlocks.swap(AllocatedStateBlocks);
    CurrentVertexShaderHandle.store(0, std::memory_order_release);
    CurrentPixelShaderHandle.store(0, std::memory_order_release);
    ReleaseSRWLockExclusive(&LifecycleLock);

    for (auto& kv : vertexShaders)
    {
        VertexShaderInfo* info = kv.second;
        if (info != nullptr)
        {
            if (info->Shader) info->Shader->Release();
            if (info->Declaration) info->Declaration->Release();
            delete info;
        }
    }
    for (auto& kv : pixelShaders)
    {
        if (kv.second != nullptr)
        {
            kv.second->Release();
        }
    }
    for (auto& kv : stateBlocks)
    {
        if (kv.second != nullptr)
        {
            kv.second->Release();
        }
    }
}

Direct3DDevice8::~Direct3DDevice8()
{
    ReleaseOwnedResources();
    if (D3D != nullptr)
    {
        D3D->Release();
    }
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::QueryInterface(REFIID riid, void** ppvObj)
{
    if (ppvObj == nullptr)
    {
        return E_POINTER;
    }
    if (riid == __uuidof(this) || riid == __uuidof(IUnknown))
    {
        AddRef();
        *ppvObj = this;
        return S_OK;
    }
    *ppvObj = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE Direct3DDevice8::AddRef()
{
    AcquireSRWLockExclusive(&LifecycleLock);
    const LONG ref = ++RefCount;
    if (ref == 1)
    {
        AddInternalRef();
        ProxyInterface->AddRef();
    }
    ReleaseSRWLockExclusive(&LifecycleLock);
    return static_cast<ULONG>(ref);
}

ULONG STDMETHODCALLTYPE Direct3DDevice8::Release()
{
    bool releaseOwned = false;
    LONG ref = 0;
    std::unordered_map<DWORD, VertexShaderInfo*> vertexShaders;
    std::unordered_map<DWORD, IDirect3DPixelShader9*> pixelShaders;
    std::unordered_map<DWORD, IDirect3DStateBlock9*> stateBlocks;

    AcquireSRWLockExclusive(&LifecycleLock);
    if (RefCount > 0)
    {
        ref = --RefCount;
        if (ref == 0)
        {
            // Snapshot and clear owned shader/stateblock maps INSIDE LifecycleLock so a concurrent
            // AcquireFromChild() reviving RefCount 0->1 cannot have its newly created resources wiped.
            vertexShaders.swap(AllocatedVertexShaders);
            pixelShaders.swap(AllocatedPixelShaders);
            stateBlocks.swap(AllocatedStateBlocks);
            CurrentVertexShaderHandle.store(0, std::memory_order_release);
            CurrentPixelShaderHandle.store(0, std::memory_order_release);
            releaseOwned = true;
        }
    }
    ReleaseSRWLockExclusive(&LifecycleLock);

    if (releaseOwned)
    {
        for (auto& kv : vertexShaders)
        {
            VertexShaderInfo* info = kv.second;
            if (info != nullptr)
            {
                if (info->Shader) info->Shader->Release();
                if (info->Declaration) info->Declaration->Release();
                delete info;
            }
        }
        for (auto& kv : pixelShaders)
        {
            if (kv.second != nullptr)
            {
                kv.second->Release();
            }
        }
        for (auto& kv : stateBlocks)
        {
            if (kv.second != nullptr)
            {
                kv.second->Release();
            }
        }
        // Release the single ProxyInterface reference owned by the 1->0 RefCount transition,
        // then release the paired LiveRefCount slot.
        ProxyInterface->Release();
        ReleaseInternalRef();
    }
    return static_cast<ULONG>(ref);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::TestCooperativeLevel()
{
    return ProxyInterface->TestCooperativeLevel();
}

UINT STDMETHODCALLTYPE Direct3DDevice8::GetAvailableTextureMem()
{
    return ProxyInterface->GetAvailableTextureMem();
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::ResourceManagerDiscardBytes(DWORD Bytes)
{
    return ProxyInterface->EvictManagedResources();
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetDirect3D(Direct3D8** ppD3D8)
{
    if (ppD3D8 == nullptr || D3D == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    D3D->AddRef();
    *ppD3D8 = D3D;
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetDeviceCaps(D3DCAPS8* pCaps)
{
    if (pCaps == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    D3DCAPS9 DeviceCaps;
    const HRESULT hr = ProxyInterface->GetDeviceCaps(&DeviceCaps);
    if (FAILED(hr))
    {
        return hr;
    }
    ConvertCaps(DeviceCaps, *pCaps);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetDisplayMode(D3DDISPLAYMODE* pMode)
{
    return ProxyInterface->GetDisplayMode(0, pMode);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS* pParameters)
{
    return ProxyInterface->GetCreationParameters(pParameters);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetCursorProperties(UINT XHotSpot, UINT YHotSpot, Direct3DSurface8* pCursorBitmap)
{
    if (pCursorBitmap == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    return ProxyInterface->SetCursorProperties(XHotSpot, YHotSpot, pCursorBitmap->GetProxyInterface());
}

void STDMETHODCALLTYPE Direct3DDevice8::SetCursorPosition(UINT XScreenSpace, UINT YScreenSpace, DWORD Flags)
{
    ProxyInterface->SetCursorPosition(XScreenSpace, YScreenSpace, Flags);
}

BOOL STDMETHODCALLTYPE Direct3DDevice8::ShowCursor(BOOL bShow)
{
    return ProxyInterface->ShowCursor(bShow);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS8* pPresentationParameters, Direct3DSwapChain8** ppSwapChain)
{
    if (pPresentationParameters == nullptr || ppSwapChain == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppSwapChain = nullptr;

    D3DPRESENT_PARAMETERS PresentParams;
    ConvertPresentParameters(*pPresentationParameters, PresentParams);

    IDirect3DSwapChain9* SwapChainInterface = nullptr;
    const HRESULT hr = ProxyInterface->CreateAdditionalSwapChain(&PresentParams, &SwapChainInterface);
    if (FAILED(hr))
    {
        return hr;
    }

    pPresentationParameters->BackBufferWidth = PresentParams.BackBufferWidth;
    pPresentationParameters->BackBufferHeight = PresentParams.BackBufferHeight;
    pPresentationParameters->BackBufferFormat = PresentParams.BackBufferFormat;
    pPresentationParameters->BackBufferCount = PresentParams.BackBufferCount;

    *ppSwapChain = GetOrCreateSwapChainWrapper(this, SwapChainInterface);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::Reset(D3DPRESENT_PARAMETERS8* pPresentationParameters)
{
    if (pPresentationParameters == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    D3DPRESENT_PARAMETERS PresentParams;
    ConvertPresentParameters(*pPresentationParameters, PresentParams);

    // State blocks are D3DPOOL_DEFAULT objects that must be released prior to IDirect3DDevice9::Reset.
    ReleaseStateBlocks();

    const HRESULT hr = ProxyInterface->Reset(&PresentParams);
    if (FAILED(hr))
    {
        return hr;
    }

    AcquireSRWLockExclusive(&LifecycleLock);
    CurrentBaseVertexIndex = 0;
    CurrentVertexShaderHandle.store(0, std::memory_order_release);
    CurrentPixelShaderHandle.store(0, std::memory_order_release);
    ReleaseSRWLockExclusive(&LifecycleLock);

    pPresentationParameters->BackBufferWidth = PresentParams.BackBufferWidth;
    pPresentationParameters->BackBufferHeight = PresentParams.BackBufferHeight;
    pPresentationParameters->BackBufferFormat = PresentParams.BackBufferFormat;
    pPresentationParameters->BackBufferCount = PresentParams.BackBufferCount;
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::Present(const RECT* pSourceRect, const RECT* pDestRect, HWND hDestWindowOverride, const RGNDATA* pDirtyRegion)
{
    return ProxyInterface->Present(pSourceRect, pDestRect, hDestWindowOverride, pDirtyRegion);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetBackBuffer(UINT BackBuffer, D3DBACKBUFFER_TYPE Type, Direct3DSurface8** ppBackBuffer)
{
    if (ppBackBuffer == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppBackBuffer = nullptr;
    IDirect3DSurface9* SurfaceInterface = nullptr;
    const HRESULT hr = ProxyInterface->GetBackBuffer(0, BackBuffer, Type, &SurfaceInterface);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppBackBuffer = GetOrCreateWrapper<Direct3DSurface8>(this, SurfaceInterface);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetRasterStatus(D3DRASTER_STATUS* pRasterStatus)
{
    return ProxyInterface->GetRasterStatus(0, pRasterStatus);
}

void STDMETHODCALLTYPE Direct3DDevice8::SetGammaRamp(DWORD Flags, const D3DGAMMARAMP* pRamp)
{
    ProxyInterface->SetGammaRamp(0, Flags, pRamp);
}

void STDMETHODCALLTYPE Direct3DDevice8::GetGammaRamp(D3DGAMMARAMP* pRamp)
{
    ProxyInterface->GetGammaRamp(0, pRamp);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateTexture(UINT Width, UINT Height, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, Direct3DTexture8** ppTexture)
{
    if (ppTexture == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppTexture = nullptr;

    if (Pool == D3DPOOL_MANAGED)
    {
        Usage &= ~D3DUSAGE_DYNAMIC;
    }

    IDirect3DTexture9* TextureInterface = nullptr;
    const HRESULT hr = ProxyInterface->CreateTexture(Width, Height, Levels, Usage, Format, Pool, &TextureInterface, nullptr);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppTexture = CreateNewWrapper<Direct3DTexture8>(this, TextureInterface, (Usage & D3DUSAGE_DYNAMIC) != 0);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateVolumeTexture(UINT Width, UINT Height, UINT Depth, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, Direct3DVolumeTexture8** ppVolumeTexture)
{
    if (ppVolumeTexture == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppVolumeTexture = nullptr;

    if (Pool == D3DPOOL_MANAGED)
    {
        Usage &= ~D3DUSAGE_DYNAMIC;
    }

    IDirect3DVolumeTexture9* TextureInterface = nullptr;
    const HRESULT hr = ProxyInterface->CreateVolumeTexture(Width, Height, Depth, Levels, Usage, Format, Pool, &TextureInterface, nullptr);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppVolumeTexture = CreateNewWrapper<Direct3DVolumeTexture8>(this, TextureInterface, (Usage & D3DUSAGE_DYNAMIC) != 0);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateCubeTexture(UINT EdgeLength, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, Direct3DCubeTexture8** ppCubeTexture)
{
    if (ppCubeTexture == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppCubeTexture = nullptr;

    if (Pool == D3DPOOL_MANAGED)
    {
        Usage &= ~D3DUSAGE_DYNAMIC;
    }

    IDirect3DCubeTexture9* TextureInterface = nullptr;
    const HRESULT hr = ProxyInterface->CreateCubeTexture(EdgeLength, Levels, Usage, Format, Pool, &TextureInterface, nullptr);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppCubeTexture = CreateNewWrapper<Direct3DCubeTexture8>(this, TextureInterface, (Usage & D3DUSAGE_DYNAMIC) != 0);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateVertexBuffer(UINT Length, DWORD Usage, DWORD FVF, D3DPOOL Pool, Direct3DVertexBuffer8** ppVertexBuffer)
{
    if (ppVertexBuffer == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppVertexBuffer = nullptr;

    if (Pool == D3DPOOL_MANAGED)
    {
        Usage &= ~D3DUSAGE_DYNAMIC;
    }

    IDirect3DVertexBuffer9* BufferInterface = nullptr;
    const HRESULT hr = ProxyInterface->CreateVertexBuffer(Length, Usage, FVF, Pool, &BufferInterface, nullptr);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppVertexBuffer = CreateNewWrapper<Direct3DVertexBuffer8>(this, BufferInterface, (Usage & D3DUSAGE_DYNAMIC) != 0);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateIndexBuffer(UINT Length, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, Direct3DIndexBuffer8** ppIndexBuffer)
{
    if (ppIndexBuffer == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppIndexBuffer = nullptr;

    if (Pool == D3DPOOL_MANAGED)
    {
        Usage &= ~D3DUSAGE_DYNAMIC;
    }

    IDirect3DIndexBuffer9* BufferInterface = nullptr;
    const HRESULT hr = ProxyInterface->CreateIndexBuffer(Length, Usage, Format, Pool, &BufferInterface, nullptr);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppIndexBuffer = CreateNewWrapper<Direct3DIndexBuffer8>(this, BufferInterface, (Usage & D3DUSAGE_DYNAMIC) != 0);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateRenderTarget(UINT Width, UINT Height, D3DFORMAT Format, D3DMULTISAMPLE_TYPE MultiSample, BOOL Lockable, Direct3DSurface8** ppSurface)
{
    if (ppSurface == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppSurface = nullptr;

    IDirect3DSurface9* SurfaceInterface = nullptr;
    const HRESULT hr = ProxyInterface->CreateRenderTarget(Width, Height, Format, MultiSample, 0, Lockable, &SurfaceInterface, nullptr);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppSurface = CreateNewWrapper<Direct3DSurface8>(this, SurfaceInterface, false);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateDepthStencilSurface(UINT Width, UINT Height, D3DFORMAT Format, D3DMULTISAMPLE_TYPE MultiSample, Direct3DSurface8** ppSurface)
{
    if (ppSurface == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppSurface = nullptr;

    IDirect3DSurface9* SurfaceInterface = nullptr;
    const HRESULT hr = ProxyInterface->CreateDepthStencilSurface(Width, Height, Format, MultiSample, 0, ZBufferDiscarding, &SurfaceInterface, nullptr);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppSurface = CreateNewWrapper<Direct3DSurface8>(this, SurfaceInterface, false);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateImageSurface(UINT Width, UINT Height, D3DFORMAT Format, Direct3DSurface8** ppSurface)
{
    if (ppSurface == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppSurface = nullptr;

    IDirect3DSurface9* SurfaceInterface = nullptr;
    const HRESULT hr = ProxyInterface->CreateOffscreenPlainSurface(Width, Height, Format, D3DPOOL_SYSTEMMEM, &SurfaceInterface, nullptr);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppSurface = CreateNewWrapper<Direct3DSurface8>(this, SurfaceInterface, false);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CopyRects(Direct3DSurface8* pSourceSurface, const RECT* pSourceRectsArray, UINT cRects, Direct3DSurface8* pDestinationSurface, const POINT* pDestPointsArray)
{
    if (pSourceSurface == nullptr || pDestinationSurface == nullptr || pSourceSurface == pDestinationSurface)
    {
        return D3DERR_INVALIDCALL;
    }

    D3DSURFACE_DESC SourceDesc{}, DestDesc{};
    if (FAILED(pSourceSurface->GetProxyInterface()->GetDesc(&SourceDesc)) ||
        FAILED(pDestinationSurface->GetProxyInterface()->GetDesc(&DestDesc)))
    {
        return D3DERR_INVALIDCALL;
    }

    if (SourceDesc.Format != DestDesc.Format)
    {
        return D3DERR_INVALIDCALL;
    }

    if (pSourceRectsArray != nullptr && cRects == 0)
    {
        return D3D_OK;
    }

    HRESULT hr = D3D_OK;
    const UINT rectCount = (pSourceRectsArray == nullptr) ? 1u : cRects;

    for (UINT i = 0; i < rectCount; ++i)
    {
        RECT SourceRect, DestRect;
        if (pSourceRectsArray != nullptr)
        {
            SourceRect = pSourceRectsArray[i];
        }
        else
        {
            SourceRect.left = 0;
            SourceRect.right = SourceDesc.Width;
            SourceRect.top = 0;
            SourceRect.bottom = SourceDesc.Height;
        }

        if (pDestPointsArray != nullptr)
        {
            if (SourceRect.left < 0 || SourceRect.top < 0 ||
                SourceRect.right <= SourceRect.left || SourceRect.bottom <= SourceRect.top ||
                static_cast<UINT>(SourceRect.right) > SourceDesc.Width ||
                static_cast<UINT>(SourceRect.bottom) > SourceDesc.Height ||
                pDestPointsArray[i].x < 0 || pDestPointsArray[i].y < 0)
            {
                return D3DERR_INVALIDCALL;
            }
            const LONG rectW = SourceRect.right - SourceRect.left;
            const LONG rectH = SourceRect.bottom - SourceRect.top;
            if (static_cast<uint64_t>(pDestPointsArray[i].x) + static_cast<uint64_t>(rectW) > DestDesc.Width ||
                static_cast<uint64_t>(pDestPointsArray[i].y) + static_cast<uint64_t>(rectH) > DestDesc.Height)
            {
                return D3DERR_INVALIDCALL;
            }
            DestRect.left = pDestPointsArray[i].x;
            DestRect.right = DestRect.left + rectW;
            DestRect.top = pDestPointsArray[i].y;
            DestRect.bottom = DestRect.top + rectH;
        }
        else
        {
            if (SourceRect.left < 0 || SourceRect.top < 0 ||
                SourceRect.right <= SourceRect.left || SourceRect.bottom <= SourceRect.top ||
                static_cast<UINT>(SourceRect.right) > SourceDesc.Width ||
                static_cast<UINT>(SourceRect.bottom) > SourceDesc.Height ||
                static_cast<UINT>(SourceRect.right) > DestDesc.Width ||
                static_cast<UINT>(SourceRect.bottom) > DestDesc.Height)
            {
                return D3DERR_INVALIDCALL;
            }
            DestRect = SourceRect;
        }

        bool handledByGpu = false;
        if (SourceDesc.Pool == D3DPOOL_DEFAULT && DestDesc.Pool == D3DPOOL_DEFAULT)
        {
            hr = ProxyInterface->StretchRect(pSourceSurface->GetProxyInterface(), &SourceRect, pDestinationSurface->GetProxyInterface(), &DestRect, D3DTEXF_NONE);
            handledByGpu = true;
        }
        else if (SourceDesc.Pool == D3DPOOL_SYSTEMMEM && DestDesc.Pool == D3DPOOL_DEFAULT)
        {
            const POINT Pt = { DestRect.left, DestRect.top };
            hr = ProxyInterface->UpdateSurface(pSourceSurface->GetProxyInterface(), &SourceRect, pDestinationSurface->GetProxyInterface(), &Pt);
            handledByGpu = true;
        }
        else if (SourceDesc.Pool == D3DPOOL_DEFAULT && DestDesc.Pool == D3DPOOL_SYSTEMMEM &&
                 (SourceDesc.Usage & D3DUSAGE_RENDERTARGET) != 0 &&
                 SourceDesc.MultiSampleType == D3DMULTISAMPLE_NONE &&
                 SourceRect.left == 0 && SourceRect.top == 0 &&
                 DestRect.left == 0 && DestRect.top == 0 &&
                 static_cast<UINT>(SourceRect.right) == SourceDesc.Width &&
                 static_cast<UINT>(SourceRect.bottom) == SourceDesc.Height &&
                 SourceDesc.Width == DestDesc.Width && SourceDesc.Height == DestDesc.Height)
        {
            hr = ProxyInterface->GetRenderTargetData(pSourceSurface->GetProxyInterface(), pDestinationSurface->GetProxyInterface());
            if (SUCCEEDED(hr))
            {
                handledByGpu = true;
            }
        }

        if (!handledByGpu)
        {
            D3DLOCKED_RECT srcLock{}, dstLock{};
            hr = pSourceSurface->LockRect(&srcLock, &SourceRect, D3DLOCK_READONLY);
            if (SUCCEEDED(hr))
            {
                hr = pDestinationSurface->LockRect(&dstLock, &DestRect, 0);
                if (SUCCEEDED(hr))
                {
                    const UINT rectW = static_cast<UINT>(SourceRect.right - SourceRect.left);
                    const UINT rectH = static_cast<UINT>(SourceRect.bottom - SourceRect.top);
                    const bool isDxt = (SourceDesc.Format == D3DFMT_DXT1 || SourceDesc.Format == D3DFMT_DXT2 ||
                                        SourceDesc.Format == D3DFMT_DXT3 || SourceDesc.Format == D3DFMT_DXT4 ||
                                        SourceDesc.Format == D3DFMT_DXT5);
                    const UINT rows = isDxt ? ((rectH + 3u) / 4u) : rectH;
                    const UINT rowBytes = isDxt
                        ? (((rectW + 3u) / 4u) * (SourceDesc.Format == D3DFMT_DXT1 ? 8u : 16u))
                        : CalcTextureSize(rectW, 1, 1, SourceDesc.Format);
                    const UINT minPitch = static_cast<UINT>((std::min)(
                        srcLock.Pitch > 0 ? srcLock.Pitch : 0,
                        dstLock.Pitch > 0 ? dstLock.Pitch : 0));
                    const UINT copyBytes = (rowBytes > 0) ? (std::min)(rowBytes, minPitch) : 0u;
                    const auto* srcBytes = static_cast<const uint8_t*>(srcLock.pBits);
                    auto* dstBytes = static_cast<uint8_t*>(dstLock.pBits);
                    if (srcBytes && dstBytes && copyBytes > 0)
                    {
                        for (UINT r = 0; r < rows; ++r)
                        {
                            std::memcpy(dstBytes + static_cast<size_t>(r) * dstLock.Pitch,
                                        srcBytes + static_cast<size_t>(r) * srcLock.Pitch,
                                        copyBytes);
                        }
                    }
                    pDestinationSurface->UnlockRect();
                }
                pSourceSurface->UnlockRect();
            }
        }

        if (FAILED(hr))
        {
            break;
        }
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::UpdateTexture(IUnknown* pSourceTexture, IUnknown* pDestinationTexture)
{
    if (pSourceTexture == nullptr || pDestinationTexture == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }

    IDirect3DBaseTexture9* SourceBaseTexture = ExtractBaseTexture9Fast(pSourceTexture);
    IDirect3DBaseTexture9* DestBaseTexture = ExtractBaseTexture9Fast(pDestinationTexture);
    if (!SourceBaseTexture || !DestBaseTexture)
    {
        return D3DERR_INVALIDCALL;
    }

    return ProxyInterface->UpdateTexture(SourceBaseTexture, DestBaseTexture);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetFrontBuffer(Direct3DSurface8* pDestSurface)
{
    if (pDestSurface == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    return ProxyInterface->GetFrontBufferData(0, pDestSurface->GetProxyInterface());
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetRenderTarget(Direct3DSurface8* pRenderTarget, Direct3DSurface8* pNewZStencil)
{
    HRESULT hr;
    if (pRenderTarget != nullptr)
    {
        hr = ProxyInterface->SetRenderTarget(0, pRenderTarget->GetProxyInterface());
        if (FAILED(hr))
        {
            return hr;
        }
    }
    if (pNewZStencil != nullptr)
    {
        hr = ProxyInterface->SetDepthStencilSurface(pNewZStencil->GetProxyInterface());
        if (FAILED(hr))
        {
            return hr;
        }
    }
    else
    {
        ProxyInterface->SetDepthStencilSurface(nullptr);
    }
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetRenderTarget(Direct3DSurface8** ppRenderTarget)
{
    if (ppRenderTarget == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppRenderTarget = nullptr;
    IDirect3DSurface9* SurfaceInterface = nullptr;
    const HRESULT hr = ProxyInterface->GetRenderTarget(0, &SurfaceInterface);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppRenderTarget = GetOrCreateWrapper<Direct3DSurface8>(this, SurfaceInterface);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetDepthStencilSurface(Direct3DSurface8** ppZStencilSurface)
{
    if (ppZStencilSurface == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppZStencilSurface = nullptr;
    IDirect3DSurface9* SurfaceInterface = nullptr;
    const HRESULT hr = ProxyInterface->GetDepthStencilSurface(&SurfaceInterface);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppZStencilSurface = GetOrCreateWrapper<Direct3DSurface8>(this, SurfaceInterface);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::BeginScene()
{
    return ProxyInterface->BeginScene();
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::EndScene()
{
    return ProxyInterface->EndScene();
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::Clear(DWORD Count, const D3DRECT* pRects, DWORD Flags, D3DCOLOR Color, float Z, DWORD Stencil)
{
    return ProxyInterface->Clear(Count, pRects, Flags, Color, Z, Stencil);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetTransform(D3DTRANSFORMSTATETYPE State, const D3DMATRIX* pMatrix)
{
    return ProxyInterface->SetTransform(State, pMatrix);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetTransform(D3DTRANSFORMSTATETYPE State, D3DMATRIX* pMatrix)
{
    return ProxyInterface->GetTransform(State, pMatrix);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::MultiplyTransform(D3DTRANSFORMSTATETYPE State, const D3DMATRIX* pMatrix)
{
    return ProxyInterface->MultiplyTransform(State, pMatrix);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetViewport(const D3DVIEWPORT9* pViewport)
{
    return ProxyInterface->SetViewport(pViewport);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetViewport(D3DVIEWPORT9* pViewport)
{
    return ProxyInterface->GetViewport(pViewport);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetMaterial(const D3DMATERIAL9* pMaterial)
{
    return ProxyInterface->SetMaterial(pMaterial);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetMaterial(D3DMATERIAL9* pMaterial)
{
    return ProxyInterface->GetMaterial(pMaterial);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetLight(DWORD Index, const D3DLIGHT9* pLight)
{
    return ProxyInterface->SetLight(Index, pLight);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetLight(DWORD Index, D3DLIGHT9* pLight)
{
    return ProxyInterface->GetLight(Index, pLight);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::LightEnable(DWORD Index, BOOL Enable)
{
    return ProxyInterface->LightEnable(Index, Enable);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetLightEnable(DWORD Index, BOOL* pEnable)
{
    return ProxyInterface->GetLightEnable(Index, pEnable);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetClipPlane(DWORD Index, const float* pPlane)
{
    return ProxyInterface->SetClipPlane(Index, pPlane);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetClipPlane(DWORD Index, float* pPlane)
{
    return ProxyInterface->GetClipPlane(Index, pPlane);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetRenderState(D3DRENDERSTATETYPE State, DWORD Value)
{
    switch (static_cast<DWORD>(State))
    {
    case 10: // D3DRS_LINEPATTERN (removed in D3D9)
    case 30: // D3DRS_ZVISIBLE (not supported in D3D8/D3D9)
        return D3D_OK;
    case 40: // D3DRS_EDGEANTIALIAS -> D3DRS_ANTIALIASEDLINEENABLE
        return ProxyInterface->SetRenderState(D3DRS_ANTIALIASEDLINEENABLE, Value);
    case 47: // D3DRS_ZBIAS (LONG 0..16 -> D3DRS_DEPTHBIAS float)
    {
        LONG clamped = static_cast<LONG>(Value);
        if (clamped < 0) clamped = 0;
        else if (clamped > 16) clamped = 16;
        const float biased = static_cast<float>(clamped) * -0.000005f;
        DWORD raw = 0;
        std::memcpy(&raw, &biased, sizeof(raw));
        return ProxyInterface->SetRenderState(D3DRS_DEPTHBIAS, raw);
    }
    case 153: // D3DRS_SOFTWAREVERTEXPROCESSING
        return ProxyInterface->SetSoftwareVertexProcessing(Value != FALSE);
    case 164: // D3DRS_PATCHSEGMENTS
    {
        float nPatch = 0.0f;
        std::memcpy(&nPatch, &Value, sizeof(nPatch));
        return ProxyInterface->SetNPatchMode(nPatch);
    }
    default:
        return ProxyInterface->SetRenderState(State, Value);
    }
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetRenderState(D3DRENDERSTATETYPE State, DWORD* pValue)
{
    if (pValue == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    switch (static_cast<DWORD>(State))
    {
    case 10: // D3DRS_LINEPATTERN
    case 30: // D3DRS_ZVISIBLE
        *pValue = 0;
        return D3D_OK;
    case 40: // D3DRS_EDGEANTIALIAS -> D3DRS_ANTIALIASEDLINEENABLE
        return ProxyInterface->GetRenderState(D3DRS_ANTIALIASEDLINEENABLE, pValue);
    case 47: // D3DRS_ZBIAS
    {
        DWORD uval = 0;
        const HRESULT hr = ProxyInterface->GetRenderState(D3DRS_DEPTHBIAS, &uval);
        if (FAILED(hr))
        {
            return hr;
        }
        float fval = 0.0f;
        std::memcpy(&fval, &uval, sizeof(fval));
        LONG zbias = static_cast<LONG>((fval / -0.000005f) + 0.5f);
        if (zbias < 0) zbias = 0;
        else if (zbias > 16) zbias = 16;
        *pValue = static_cast<DWORD>(zbias);
        return hr;
    }
    case 153: // D3DRS_SOFTWAREVERTEXPROCESSING
        *pValue = ProxyInterface->GetSoftwareVertexProcessing();
        return D3D_OK;
    case 164: // D3DRS_PATCHSEGMENTS
    {
        const float nPatch = ProxyInterface->GetNPatchMode();
        DWORD raw = 0;
        std::memcpy(&raw, &nPatch, sizeof(raw));
        *pValue = raw;
        return D3D_OK;
    }
    default:
        return ProxyInterface->GetRenderState(State, pValue);
    }
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::BeginStateBlock()
{
    return ProxyInterface->BeginStateBlock();
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::EndStateBlock(DWORD* pToken)
{
    if (pToken == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *pToken = 0;
    IDirect3DStateBlock9* block = nullptr;
    const HRESULT hr = ProxyInterface->EndStateBlock(&block);
    if (FAILED(hr) || block == nullptr)
    {
        return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
    }
    AcquireSRWLockExclusive(&LifecycleLock);
    DWORD id = NextStateBlockId++;
    if (id == 0) id = NextStateBlockId++;
    while (AllocatedStateBlocks.find(id) != AllocatedStateBlocks.end())
    {
        id = NextStateBlockId++;
        if (id == 0) id = NextStateBlockId++;
    }
    AllocatedStateBlocks[id] = block;
    ReleaseSRWLockExclusive(&LifecycleLock);
    *pToken = id;
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::ApplyStateBlock(DWORD Token)
{
    if (Token == 0)
    {
        return D3DERR_INVALIDCALL;
    }
    IDirect3DStateBlock9* block = nullptr;
    AcquireSRWLockShared(&LifecycleLock);
    auto it = AllocatedStateBlocks.find(Token);
    if (it != AllocatedStateBlocks.end() && it->second != nullptr)
    {
        block = it->second;
        block->AddRef();
    }
    ReleaseSRWLockShared(&LifecycleLock);
    if (block == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    const HRESULT hr = block->Apply();
    block->Release();
    return hr;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CaptureStateBlock(DWORD Token)
{
    if (Token == 0)
    {
        return D3DERR_INVALIDCALL;
    }
    IDirect3DStateBlock9* block = nullptr;
    AcquireSRWLockShared(&LifecycleLock);
    auto it = AllocatedStateBlocks.find(Token);
    if (it != AllocatedStateBlocks.end() && it->second != nullptr)
    {
        block = it->second;
        block->AddRef();
    }
    ReleaseSRWLockShared(&LifecycleLock);
    if (block == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    const HRESULT hr = block->Capture();
    block->Release();
    return hr;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::DeleteStateBlock(DWORD Token)
{
    if (Token == 0)
    {
        return D3DERR_INVALIDCALL;
    }
    IDirect3DStateBlock9* block = nullptr;
    bool found = false;
    AcquireSRWLockExclusive(&LifecycleLock);
    auto it = AllocatedStateBlocks.find(Token);
    if (it != AllocatedStateBlocks.end())
    {
        found = true;
        block = it->second;
        AllocatedStateBlocks.erase(it);
    }
    ReleaseSRWLockExclusive(&LifecycleLock);
    if (!found)
    {
        return D3DERR_INVALIDCALL;
    }
    if (block != nullptr)
    {
        block->Release();
    }
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateStateBlock(D3DSTATEBLOCKTYPE Type, DWORD* pToken)
{
    if (pToken == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *pToken = 0;
    IDirect3DStateBlock9* block = nullptr;
    const HRESULT hr = ProxyInterface->CreateStateBlock(Type, &block);
    if (FAILED(hr) || block == nullptr)
    {
        return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
    }
    AcquireSRWLockExclusive(&LifecycleLock);
    DWORD id = NextStateBlockId++;
    if (id == 0) id = NextStateBlockId++;
    while (AllocatedStateBlocks.find(id) != AllocatedStateBlocks.end())
    {
        id = NextStateBlockId++;
        if (id == 0) id = NextStateBlockId++;
    }
    AllocatedStateBlocks[id] = block;
    ReleaseSRWLockExclusive(&LifecycleLock);
    *pToken = id;
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetClipStatus(const D3DCLIPSTATUS9* pClipStatus)
{
    return ProxyInterface->SetClipStatus(pClipStatus);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetClipStatus(D3DCLIPSTATUS9* pClipStatus)
{
    return ProxyInterface->GetClipStatus(pClipStatus);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetTexture(DWORD Stage, IUnknown** ppTexture)
{
    if (ppTexture == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppTexture = nullptr;

    IDirect3DBaseTexture9* BaseTextureInterface = nullptr;
    const HRESULT hr = ProxyInterface->GetTexture(Stage, &BaseTextureInterface);
    if (FAILED(hr))
    {
        return hr;
    }
    if (BaseTextureInterface != nullptr)
    {
        switch (BaseTextureInterface->GetType())
        {
        case D3DRTYPE_TEXTURE:
            *ppTexture = GetOrCreateWrapper<Direct3DTexture8>(this, static_cast<IDirect3DTexture9*>(BaseTextureInterface));
            break;
        case D3DRTYPE_CUBETEXTURE:
            *ppTexture = GetOrCreateWrapper<Direct3DCubeTexture8>(this, static_cast<IDirect3DCubeTexture9*>(BaseTextureInterface));
            break;
        case D3DRTYPE_VOLUMETEXTURE:
            *ppTexture = GetOrCreateWrapper<Direct3DVolumeTexture8>(this, static_cast<IDirect3DVolumeTexture9*>(BaseTextureInterface));
            break;
        default:
            BaseTextureInterface->Release();
            return D3DERR_INVALIDCALL;
        }
    }
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetTexture(DWORD Stage, IUnknown* pTexture)
{
    if (pTexture == nullptr)
    {
        return ProxyInterface->SetTexture(Stage, nullptr);
    }

    IDirect3DBaseTexture9* baseTex = ExtractBaseTexture9Fast(pTexture);
    if (baseTex != nullptr)
    {
        return ProxyInterface->SetTexture(Stage, baseTex);
    }
    return D3DERR_INVALIDCALL;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetTextureStageState(DWORD Stage, D3DTEXTURESTAGESTATETYPE Type, DWORD* pValue)
{
    switch (static_cast<DWORD>(Type))
    {
    case 13: return ProxyInterface->GetSamplerState(Stage, D3DSAMP_ADDRESSU, pValue);
    case 14: return ProxyInterface->GetSamplerState(Stage, D3DSAMP_ADDRESSV, pValue);
    case 15: return ProxyInterface->GetSamplerState(Stage, D3DSAMP_BORDERCOLOR, pValue);
    case 16: return ProxyInterface->GetSamplerState(Stage, D3DSAMP_MAGFILTER, pValue);
    case 17: return ProxyInterface->GetSamplerState(Stage, D3DSAMP_MINFILTER, pValue);
    case 18: return ProxyInterface->GetSamplerState(Stage, D3DSAMP_MIPFILTER, pValue);
    case 19: return ProxyInterface->GetSamplerState(Stage, D3DSAMP_MIPMAPLODBIAS, pValue);
    case 20: return ProxyInterface->GetSamplerState(Stage, D3DSAMP_MAXMIPLEVEL, pValue);
    case 21: return ProxyInterface->GetSamplerState(Stage, D3DSAMP_MAXANISOTROPY, pValue);
    case 25: return ProxyInterface->GetSamplerState(Stage, D3DSAMP_ADDRESSW, pValue);
    default: return ProxyInterface->GetTextureStageState(Stage, Type, pValue);
    }
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetTextureStageState(DWORD Stage, D3DTEXTURESTAGESTATETYPE Type, DWORD Value)
{
    switch (static_cast<DWORD>(Type))
    {
    case 13: return ProxyInterface->SetSamplerState(Stage, D3DSAMP_ADDRESSU, Value);
    case 14: return ProxyInterface->SetSamplerState(Stage, D3DSAMP_ADDRESSV, Value);
    case 15: return ProxyInterface->SetSamplerState(Stage, D3DSAMP_BORDERCOLOR, Value);
    case 16: return ProxyInterface->SetSamplerState(Stage, D3DSAMP_MAGFILTER, Value);
    case 17: return ProxyInterface->SetSamplerState(Stage, D3DSAMP_MINFILTER, Value);
    case 18: return ProxyInterface->SetSamplerState(Stage, D3DSAMP_MIPFILTER, Value);
    case 19: return ProxyInterface->SetSamplerState(Stage, D3DSAMP_MIPMAPLODBIAS, Value);
    case 20: return ProxyInterface->SetSamplerState(Stage, D3DSAMP_MAXMIPLEVEL, Value);
    case 21: return ProxyInterface->SetSamplerState(Stage, D3DSAMP_MAXANISOTROPY, Value);
    case 25: return ProxyInterface->SetSamplerState(Stage, D3DSAMP_ADDRESSW, Value);
    default: return ProxyInterface->SetTextureStageState(Stage, Type, Value);
    }
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::ValidateDevice(DWORD* pNumPasses)
{
    return ProxyInterface->ValidateDevice(pNumPasses);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetInfo(DWORD DevInfoID, void* pDevInfoStruct, DWORD DevInfoStructSize)
{
    return S_FALSE;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetPaletteEntries(UINT PaletteNumber, const PALETTEENTRY* pEntries)
{
    return ProxyInterface->SetPaletteEntries(PaletteNumber, pEntries);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetPaletteEntries(UINT PaletteNumber, PALETTEENTRY* pEntries)
{
    return ProxyInterface->GetPaletteEntries(PaletteNumber, pEntries);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetCurrentTexturePalette(UINT PaletteNumber)
{
    return ProxyInterface->SetCurrentTexturePalette(PaletteNumber);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetCurrentTexturePalette(UINT* pPaletteNumber)
{
    return ProxyInterface->GetCurrentTexturePalette(pPaletteNumber);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::DrawPrimitive(D3DPRIMITIVETYPE PrimitiveType, UINT StartVertex, UINT PrimitiveCount)
{
    return ProxyInterface->DrawPrimitive(PrimitiveType, StartVertex, PrimitiveCount);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::DrawIndexedPrimitive(D3DPRIMITIVETYPE PrimitiveType, UINT MinIndex, UINT NumVertices, UINT StartIndex, UINT PriCount)
{
    return ProxyInterface->DrawIndexedPrimitive(PrimitiveType, CurrentBaseVertexIndex, MinIndex, NumVertices, StartIndex, PriCount);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::DrawPrimitiveUP(D3DPRIMITIVETYPE PrimitiveType, UINT PrimitiveCount, const void* pVertexStreamZeroData, UINT VertexStreamZeroStride)
{
    return ProxyInterface->DrawPrimitiveUP(PrimitiveType, PrimitiveCount, pVertexStreamZeroData, VertexStreamZeroStride);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE PrimitiveType, UINT MinVertexIndex, UINT NumVertexIndices, UINT PrimitiveCount, const void* pIndexData, D3DFORMAT IndexDataFormat, const void* pVertexStreamZeroData, UINT VertexStreamZeroStride)
{
    return ProxyInterface->DrawIndexedPrimitiveUP(PrimitiveType, MinVertexIndex, NumVertexIndices, PrimitiveCount, pIndexData, IndexDataFormat, pVertexStreamZeroData, VertexStreamZeroStride);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::ProcessVertices(UINT SrcStartIndex, UINT DestIndex, UINT VertexCount, Direct3DVertexBuffer8* pDestBuffer, DWORD Flags)
{
    if (pDestBuffer == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    return ProxyInterface->ProcessVertices(SrcStartIndex, DestIndex, VertexCount, pDestBuffer->GetProxyInterface(), nullptr, Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateVertexShader(const DWORD* pDeclaration, const DWORD* pFunction, DWORD* pHandle, DWORD Usage)
{
    if (pDeclaration == nullptr || pHandle == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *pHandle = 0;

    std::vector<D3DVERTEXELEMENT9> elements;
    std::vector<DWORD> declTokens;
    WORD currentStream = 0;
    WORD currentOffset = 0;

    static const WORD kTypeSizes[] = { 4, 8, 12, 16, 4, 4, 4, 8 };
    static const BYTE kRegUsages[][2] = {
        { D3DDECLUSAGE_POSITION, 0 },
        { D3DDECLUSAGE_BLENDWEIGHT, 0 },
        { D3DDECLUSAGE_BLENDINDICES, 0 },
        { D3DDECLUSAGE_NORMAL, 0 },
        { D3DDECLUSAGE_PSIZE, 0 },
        { D3DDECLUSAGE_COLOR, 0 },
        { D3DDECLUSAGE_COLOR, 1 },
        { D3DDECLUSAGE_TEXCOORD, 0 },
        { D3DDECLUSAGE_TEXCOORD, 1 },
        { D3DDECLUSAGE_TEXCOORD, 2 },
        { D3DDECLUSAGE_TEXCOORD, 3 },
        { D3DDECLUSAGE_TEXCOORD, 4 },
        { D3DDECLUSAGE_TEXCOORD, 5 },
        { D3DDECLUSAGE_TEXCOORD, 6 },
        { D3DDECLUSAGE_TEXCOORD, 7 },
        { D3DDECLUSAGE_POSITION, 1 },
        { D3DDECLUSAGE_NORMAL, 1 }
    };

    const DWORD* pToken = pDeclaration;
    constexpr size_t kMaxDeclTokens = 4096u;
    size_t consumedTokens = 0;
    while (*pToken != 0xFFFFFFFF)
    {
        if (++consumedTokens > kMaxDeclTokens)
        {
            return D3DERR_INVALIDCALL;
        }
        const DWORD token = *pToken++;
        declTokens.push_back(token);
        const DWORD tokenType = (token & 0xE0000000) >> 29;
        switch (tokenType)
        {
        case 1: // STREAM
            currentStream = static_cast<WORD>(token & 0xF);
            currentOffset = 0;
            break;
        case 2: // STREAMDATA
            if (token & 0x10000000)
            {
                currentOffset += 4 * static_cast<WORD>((token >> 16) & 0xF);
            }
            else
            {
                const BYTE type = static_cast<BYTE>((token >> 16) & 0xF);
                const DWORD reg = token & 0x1F;
                if (type < 8 && reg < 17)
                {
                    D3DVERTEXELEMENT9 elem;
                    elem.Stream = currentStream;
                    elem.Offset = currentOffset;
                    elem.Type = type;
                    elem.Method = D3DDECLMETHOD_DEFAULT;
                    elem.Usage = kRegUsages[reg][0];
                    elem.UsageIndex = kRegUsages[reg][1];
                    elements.push_back(elem);
                    currentOffset += kTypeSizes[type];
                }
            }
            break;
        case 4: // CONSTMEM
        {
            const DWORD count = 4 * ((token >> 25) & 0xF);
            if (consumedTokens + count > kMaxDeclTokens) return D3DERR_INVALIDCALL;
            for (DWORD i = 0; i < count; ++i)
            {
                declTokens.push_back(*pToken++);
                ++consumedTokens;
            }
            break;
        }
        case 5: // EXT
        {
            const DWORD count = (token >> 24) & 0x1F;
            if (consumedTokens + count > kMaxDeclTokens) return D3DERR_INVALIDCALL;
            for (DWORD i = 0; i < count; ++i)
            {
                declTokens.push_back(*pToken++);
                ++consumedTokens;
            }
            break;
        }
        default:
            break;
        }
    }
    declTokens.push_back(0xFFFFFFFF);
    elements.push_back(D3DDECL_END());

    IDirect3DVertexDeclaration9* decl = nullptr;
    HRESULT hr = ProxyInterface->CreateVertexDeclaration(elements.data(), &decl);
    if (FAILED(hr))
    {
        return hr;
    }

    IDirect3DVertexShader9* shader = nullptr;
    std::vector<DWORD> funcTokens;
    if (pFunction != nullptr)
    {
        hr = ProxyInterface->CreateVertexShader(pFunction, &shader);
        if (FAILED(hr))
        {
            decl->Release();
            return hr;
        }

        UINT byteSize = 0;
        if (shader != nullptr && SUCCEEDED(shader->GetFunction(nullptr, &byteSize)) && byteSize >= sizeof(DWORD))
        {
            funcTokens.resize((byteSize + sizeof(DWORD) - 1u) / sizeof(DWORD));
            if (FAILED(shader->GetFunction(funcTokens.data(), &byteSize)))
            {
                funcTokens.clear();
            }
        }

        if (funcTokens.empty())
        {
            const DWORD* pFunc = pFunction;
            funcTokens.push_back(*pFunc++);
            constexpr size_t kMaxShaderTokens = 65536u;
            while (funcTokens.size() < kMaxShaderTokens)
            {
                const DWORD tok = *pFunc++;
                funcTokens.push_back(tok);
                if (tok == 0x0000FFFFu)
                {
                    break;
                }
                const DWORD opcode = tok & 0xFFFFu;
                if (opcode == 0xFFFEu)
                {
                    const DWORD commentLen = (tok >> 16) & 0x7FFFu;
                    for (DWORD i = 0; i < commentLen && funcTokens.size() < kMaxShaderTokens; ++i)
                    {
                        funcTokens.push_back(*pFunc++);
                    }
                }
                else if (opcode == 0x0051u)
                {
                    for (DWORD i = 0; i < 5u && funcTokens.size() < kMaxShaderTokens; ++i)
                    {
                        funcTokens.push_back(*pFunc++);
                    }
                }
            }
        }
    }

    auto* info = new VertexShaderInfo();
    info->Declaration = decl;
    info->Shader = shader;
    info->DeclarationTokens = std::move(declTokens);
    info->FunctionTokens = std::move(funcTokens);

    AcquireSRWLockExclusive(&LifecycleLock);
    DWORD handle = 0;
    do
    {
        DWORD id = NextVertexShaderId++;
        if (NextVertexShaderId == 0 || NextVertexShaderId >= 0x80000000u)
        {
            NextVertexShaderId = 1;
        }
        handle = 0x80000000u | id;
    } while (AllocatedVertexShaders.find(handle) != AllocatedVertexShaders.end());

    AllocatedVertexShaders[handle] = info;
    ReleaseSRWLockExclusive(&LifecycleLock);
    *pHandle = handle;
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetVertexShader(DWORD Handle)
{
    if ((Handle & 0x80000000u) == 0)
    {
        const HRESULT hr = ProxyInterface->SetFVF(Handle);
        if (FAILED(hr))
        {
            return hr;
        }
        if (CurrentVertexShaderHandle.load(std::memory_order_acquire) != 0)
        {
            ProxyInterface->SetVertexShader(nullptr);
            CurrentVertexShaderHandle.store(0, std::memory_order_release);
        }
        return D3D_OK;
    }

    IDirect3DVertexDeclaration9* decl = nullptr;
    IDirect3DVertexShader9* shader = nullptr;
    bool found = false;
    AcquireSRWLockShared(&LifecycleLock);
    auto it = AllocatedVertexShaders.find(Handle);
    if (it != AllocatedVertexShaders.end() && it->second != nullptr)
    {
        found = true;
        decl = it->second->Declaration;
        shader = it->second->Shader;
        if (decl != nullptr) decl->AddRef();
        if (shader != nullptr) shader->AddRef();
    }
    ReleaseSRWLockShared(&LifecycleLock);
    if (!found)
    {
        return D3DERR_INVALIDCALL;
    }
    HRESULT hr = ProxyInterface->SetVertexDeclaration(decl);
    if (SUCCEEDED(hr))
    {
        hr = ProxyInterface->SetVertexShader(shader);
    }
    if (shader != nullptr) shader->Release();
    if (decl != nullptr) decl->Release();
    if (FAILED(hr))
    {
        return hr;
    }
    CurrentVertexShaderHandle.store(Handle, std::memory_order_release);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetVertexShader(DWORD* pHandle)
{
    if (pHandle == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    const DWORD currentHandle = CurrentVertexShaderHandle.load(std::memory_order_acquire);
    if (currentHandle != 0)
    {
        *pHandle = currentHandle;
        return D3D_OK;
    }
    return ProxyInterface->GetFVF(pHandle);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::DeleteVertexShader(DWORD Handle)
{
    if ((Handle & 0x80000000u) == 0)
    {
        return D3DERR_INVALIDCALL;
    }
    VertexShaderInfo* info = nullptr;
    bool resetCurrent = false;
    AcquireSRWLockExclusive(&LifecycleLock);
    auto it = AllocatedVertexShaders.find(Handle);
    if (it != AllocatedVertexShaders.end() && it->second != nullptr)
    {
        info = it->second;
        AllocatedVertexShaders.erase(it);
        DWORD expected = Handle;
        if (CurrentVertexShaderHandle.compare_exchange_strong(expected, 0, std::memory_order_acq_rel))
        {
            resetCurrent = true;
        }
    }
    ReleaseSRWLockExclusive(&LifecycleLock);
    if (info == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    if (resetCurrent)
    {
        ProxyInterface->SetFVF(0);
        ProxyInterface->SetVertexShader(nullptr);
    }
    if (info->Shader) info->Shader->Release();
    if (info->Declaration) info->Declaration->Release();
    delete info;
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetVertexShaderConstant(DWORD Register, const void* pConstantData, DWORD ConstantCount)
{
    return ProxyInterface->SetVertexShaderConstantF(Register, static_cast<const float*>(pConstantData), ConstantCount);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetVertexShaderConstant(DWORD Register, void* pConstantData, DWORD ConstantCount)
{
    return ProxyInterface->GetVertexShaderConstantF(Register, static_cast<float*>(pConstantData), ConstantCount);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetVertexShaderDeclaration(DWORD Handle, void* pData, DWORD* pSizeOfData)
{
    if ((Handle & 0x80000000u) == 0 || pSizeOfData == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    AcquireSRWLockShared(&LifecycleLock);
    auto it = AllocatedVertexShaders.find(Handle);
    if (it == AllocatedVertexShaders.end() || it->second == nullptr)
    {
        ReleaseSRWLockShared(&LifecycleLock);
        return D3DERR_INVALIDCALL;
    }
    VertexShaderInfo* info = it->second;
    const DWORD byteSize = static_cast<DWORD>(info->DeclarationTokens.size() * sizeof(DWORD));
    if (pData == nullptr)
    {
        *pSizeOfData = byteSize;
        ReleaseSRWLockShared(&LifecycleLock);
        return D3D_OK;
    }
    if (*pSizeOfData < byteSize)
    {
        *pSizeOfData = byteSize;
        ReleaseSRWLockShared(&LifecycleLock);
        return D3DERR_MOREDATA;
    }
    std::memcpy(pData, info->DeclarationTokens.data(), byteSize);
    ReleaseSRWLockShared(&LifecycleLock);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetVertexShaderFunction(DWORD Handle, void* pData, DWORD* pSizeOfData)
{
    if ((Handle & 0x80000000u) == 0 || pSizeOfData == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    AcquireSRWLockShared(&LifecycleLock);
    auto it = AllocatedVertexShaders.find(Handle);
    if (it == AllocatedVertexShaders.end() || it->second == nullptr)
    {
        ReleaseSRWLockShared(&LifecycleLock);
        return D3DERR_INVALIDCALL;
    }
    VertexShaderInfo* info = it->second;
    if (info->FunctionTokens.empty())
    {
        ReleaseSRWLockShared(&LifecycleLock);
        return D3DERR_INVALIDCALL;
    }
    const DWORD byteSize = static_cast<DWORD>(info->FunctionTokens.size() * sizeof(DWORD));
    if (pData == nullptr)
    {
        *pSizeOfData = byteSize;
        ReleaseSRWLockShared(&LifecycleLock);
        return D3D_OK;
    }
    if (*pSizeOfData < byteSize)
    {
        *pSizeOfData = byteSize;
        ReleaseSRWLockShared(&LifecycleLock);
        return D3DERR_MOREDATA;
    }
    std::memcpy(pData, info->FunctionTokens.data(), byteSize);
    ReleaseSRWLockShared(&LifecycleLock);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetStreamSource(UINT StreamNumber, Direct3DVertexBuffer8* pStreamData, UINT Stride)
{
    return ProxyInterface->SetStreamSource(StreamNumber, pStreamData != nullptr ? pStreamData->GetProxyInterface() : nullptr, 0, Stride);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetStreamSource(UINT StreamNumber, Direct3DVertexBuffer8** ppStreamData, UINT* pStride)
{
    if (ppStreamData == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppStreamData = nullptr;
    UINT OffsetInBytes = 0;
    IDirect3DVertexBuffer9* BufferInterface = nullptr;
    const HRESULT hr = ProxyInterface->GetStreamSource(StreamNumber, &BufferInterface, &OffsetInBytes, pStride);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppStreamData = GetOrCreateWrapper<Direct3DVertexBuffer8>(this, BufferInterface);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetIndices(Direct3DIndexBuffer8* pIndexData, UINT BaseVertexIndex)
{
    if (BaseVertexIndex > 0x7FFFFFFF)
    {
        return D3DERR_INVALIDCALL;
    }
    const HRESULT hr = ProxyInterface->SetIndices(pIndexData != nullptr ? pIndexData->GetProxyInterface() : nullptr);
    if (SUCCEEDED(hr))
    {
        CurrentBaseVertexIndex = static_cast<INT>(BaseVertexIndex);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetIndices(Direct3DIndexBuffer8** ppIndexData, UINT* pBaseVertexIndex)
{
    if (ppIndexData == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppIndexData = nullptr;
    if (pBaseVertexIndex != nullptr)
    {
        *pBaseVertexIndex = static_cast<UINT>(CurrentBaseVertexIndex);
    }
    IDirect3DIndexBuffer9* BufferInterface = nullptr;
    const HRESULT hr = ProxyInterface->GetIndices(&BufferInterface);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppIndexData = GetOrCreateWrapper<Direct3DIndexBuffer8>(this, BufferInterface);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreatePixelShader(const DWORD* pFunction, DWORD* pHandle)
{
    if (pFunction == nullptr || pHandle == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *pHandle = 0;
    IDirect3DPixelShader9* shader = nullptr;
    const HRESULT hr = ProxyInterface->CreatePixelShader(pFunction, &shader);
    if (FAILED(hr) || shader == nullptr)
    {
        return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
    }
    AcquireSRWLockExclusive(&LifecycleLock);
    DWORD id = NextPixelShaderId++;
    if (id == 0) id = NextPixelShaderId++;
    while (AllocatedPixelShaders.find(id) != AllocatedPixelShaders.end())
    {
        id = NextPixelShaderId++;
        if (id == 0) id = NextPixelShaderId++;
    }
    AllocatedPixelShaders[id] = shader;
    ReleaseSRWLockExclusive(&LifecycleLock);
    *pHandle = id;
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetPixelShader(DWORD Handle)
{
    IDirect3DPixelShader9* shader = nullptr;
    if (Handle != 0)
    {
        AcquireSRWLockShared(&LifecycleLock);
        auto it = AllocatedPixelShaders.find(Handle);
        if (it != AllocatedPixelShaders.end() && it->second != nullptr)
        {
            shader = it->second;
            shader->AddRef();
        }
        ReleaseSRWLockShared(&LifecycleLock);
        if (shader == nullptr)
        {
            return D3DERR_INVALIDCALL;
        }
    }
    const HRESULT hr = ProxyInterface->SetPixelShader(shader);
    if (shader != nullptr)
    {
        shader->Release();
    }
    if (SUCCEEDED(hr))
    {
        CurrentPixelShaderHandle.store(Handle, std::memory_order_release);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetPixelShader(DWORD* pHandle)
{
    if (pHandle == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *pHandle = CurrentPixelShaderHandle.load(std::memory_order_acquire);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::DeletePixelShader(DWORD Handle)
{
    if (Handle == 0)
    {
        return D3DERR_INVALIDCALL;
    }
    IDirect3DPixelShader9* shader = nullptr;
    bool found = false;
    bool resetCurrent = false;
    AcquireSRWLockExclusive(&LifecycleLock);
    auto it = AllocatedPixelShaders.find(Handle);
    if (it != AllocatedPixelShaders.end())
    {
        found = true;
        shader = it->second;
        AllocatedPixelShaders.erase(it);
        DWORD expected = Handle;
        if (CurrentPixelShaderHandle.compare_exchange_strong(expected, 0, std::memory_order_acq_rel))
        {
            resetCurrent = true;
        }
    }
    ReleaseSRWLockExclusive(&LifecycleLock);
    if (!found)
    {
        return D3DERR_INVALIDCALL;
    }
    if (resetCurrent)
    {
        ProxyInterface->SetPixelShader(nullptr);
    }
    if (shader != nullptr)
    {
        shader->Release();
    }
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetPixelShaderConstant(DWORD Register, const void* pConstantData, DWORD ConstantCount)
{
    return ProxyInterface->SetPixelShaderConstantF(Register, static_cast<const float*>(pConstantData), ConstantCount);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetPixelShaderConstant(DWORD Register, void* pConstantData, DWORD ConstantCount)
{
    return ProxyInterface->GetPixelShaderConstantF(Register, static_cast<float*>(pConstantData), ConstantCount);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetPixelShaderFunction(DWORD Handle, void* pData, DWORD* pSizeOfData)
{
    if (Handle == 0 || pSizeOfData == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    IDirect3DPixelShader9* shader = nullptr;
    AcquireSRWLockShared(&LifecycleLock);
    auto it = AllocatedPixelShaders.find(Handle);
    if (it != AllocatedPixelShaders.end() && it->second != nullptr)
    {
        shader = it->second;
        shader->AddRef();
    }
    ReleaseSRWLockShared(&LifecycleLock);
    if (shader == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    const HRESULT hr = shader->GetFunction(pData, reinterpret_cast<UINT*>(pSizeOfData));
    shader->Release();
    return hr;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::DrawRectPatch(UINT Handle, const float* pNumSegs, const D3DRECTPATCH_INFO* pRectPatchInfo)
{
    return ProxyInterface->DrawRectPatch(Handle, pNumSegs, pRectPatchInfo);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::DrawTriPatch(UINT Handle, const float* pNumSegs, const D3DTRIPATCH_INFO* pTriPatchInfo)
{
    return ProxyInterface->DrawTriPatch(Handle, pNumSegs, pTriPatchInfo);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::DeletePatch(UINT Handle)
{
    return ProxyInterface->DeletePatch(Handle);
}

// ============================================================================
// Direct3DSwapChain8
// ============================================================================

Direct3DSwapChain8::Direct3DSwapChain8(Direct3DDevice8* Device, IDirect3DSwapChain9* ProxyInterface)
    : Device(Device), ProxyInterface(ProxyInterface)
{
    if (Device != nullptr)
    {
        Device->AddInternalRef();
    }
}

Direct3DSwapChain8::~Direct3DSwapChain8()
{
    UnregisterSwapChainWrapper(ProxyInterface, this);
    if (ProxyInterface != nullptr)
    {
        ProxyInterface->Release();
    }
    if (Device != nullptr)
    {
        Device->ReleaseInternalRef();
    }
}

HRESULT STDMETHODCALLTYPE Direct3DSwapChain8::QueryInterface(REFIID riid, void** ppvObj)
{
    if (ppvObj == nullptr)
    {
        return E_POINTER;
    }
    if (riid == __uuidof(this) || riid == __uuidof(IUnknown))
    {
        AddRef();
        *ppvObj = this;
        return S_OK;
    }
    *ppvObj = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE Direct3DSwapChain8::AddRef()
{
    return static_cast<ULONG>(InterlockedIncrement(&RefCount));
}

ULONG STDMETHODCALLTYPE Direct3DSwapChain8::Release()
{
    const LONG ref = InterlockedDecrement(&RefCount);
    if (ref == 0)
    {
        delete this;
    }
    return static_cast<ULONG>(ref);
}

HRESULT STDMETHODCALLTYPE Direct3DSwapChain8::Present(const RECT* pSourceRect, const RECT* pDestRect, HWND hDestWindowOverride, const RGNDATA* pDirtyRegion)
{
    return ProxyInterface->Present(pSourceRect, pDestRect, hDestWindowOverride, pDirtyRegion, 0);
}

HRESULT STDMETHODCALLTYPE Direct3DSwapChain8::GetBackBuffer(UINT BackBuffer, D3DBACKBUFFER_TYPE Type, Direct3DSurface8** ppBackBuffer)
{
    if (ppBackBuffer == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppBackBuffer = nullptr;
    IDirect3DSurface9* SurfaceInterface = nullptr;
    const HRESULT hr = ProxyInterface->GetBackBuffer(BackBuffer, Type, &SurfaceInterface);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppBackBuffer = GetOrCreateWrapper<Direct3DSurface8>(Device, SurfaceInterface);
    return D3D_OK;
}

// ============================================================================
// Direct3DTexture8
// ============================================================================

Direct3DTexture8::Direct3DTexture8(Direct3DDevice8* Device, IDirect3DTexture9* ProxyInterface)
    : Device(Device), ProxyInterface(ProxyInterface)
{
    if (g_texture8Vtable.load(std::memory_order_relaxed) == nullptr)
    {
        g_texture8Vtable.store(*reinterpret_cast<const void* const*>(this), std::memory_order_release);
    }
    if (ProxyInterface != nullptr)
    {
        D3DSURFACE_DESC desc{};
        if (SUCCEEDED(ProxyInterface->GetLevelDesc(0, &desc)))
        {
            SupportsDiscard = (desc.Usage & D3DUSAGE_DYNAMIC) != 0;
        }
    }
    if (Device != nullptr)
    {
        Device->AddInternalRef();
    }
}

Direct3DTexture8::Direct3DTexture8(Direct3DDevice8* Device, IDirect3DTexture9* ProxyInterface, bool SupportsDiscard)
    : Device(Device), ProxyInterface(ProxyInterface), SupportsDiscard(SupportsDiscard)
{
    if (g_texture8Vtable.load(std::memory_order_relaxed) == nullptr)
    {
        g_texture8Vtable.store(*reinterpret_cast<const void* const*>(this), std::memory_order_release);
    }
    if (Device != nullptr)
    {
        Device->AddInternalRef();
    }
}

Direct3DTexture8::~Direct3DTexture8()
{
    if (Device != nullptr)
    {
        Device->ReleaseInternalRef();
    }
}

HRESULT STDMETHODCALLTYPE Direct3DTexture8::QueryInterface(REFIID riid, void** ppvObj)
{
    if (ppvObj == nullptr)
    {
        return E_POINTER;
    }
    if (riid == __uuidof(this) || riid == __uuidof(IUnknown))
    {
        AddRef();
        *ppvObj = this;
        return S_OK;
    }
    *ppvObj = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE Direct3DTexture8::AddRef()
{
    return AddRefChildWrapper(ProxyInterface, UnattachedRefCount);
}

ULONG STDMETHODCALLTYPE Direct3DTexture8::Release()
{
    return ReleaseChildWrapper(this, ProxyInterface, UnattachedRefCount);
}

HRESULT STDMETHODCALLTYPE Direct3DTexture8::GetDevice(Direct3DDevice8** ppDevice)
{
    if (ppDevice == nullptr || Device == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    IDirect3DDevice9* dev9 = nullptr;
    const HRESULT hr = ProxyInterface->GetDevice(&dev9);
    if (FAILED(hr) || dev9 == nullptr)
    {
        return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
    }
    Device->AcquireFromChild(dev9);
    *ppDevice = Device;
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DTexture8::SetPrivateData(REFGUID refguid, const void* pData, DWORD SizeOfData, DWORD Flags)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->SetPrivateData(refguid, pData, SizeOfData, Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DTexture8::GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->GetPrivateData(refguid, pData, pSizeOfData);
}

HRESULT STDMETHODCALLTYPE Direct3DTexture8::FreePrivateData(REFGUID refguid)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->FreePrivateData(refguid);
}

DWORD STDMETHODCALLTYPE Direct3DTexture8::SetPriority(DWORD PriorityNew)
{
    return ProxyInterface->SetPriority(PriorityNew);
}

DWORD STDMETHODCALLTYPE Direct3DTexture8::GetPriority()
{
    return ProxyInterface->GetPriority();
}

void STDMETHODCALLTYPE Direct3DTexture8::PreLoad()
{
    ProxyInterface->PreLoad();
}

D3DRESOURCETYPE STDMETHODCALLTYPE Direct3DTexture8::GetType()
{
    return D3DRTYPE_TEXTURE;
}

DWORD STDMETHODCALLTYPE Direct3DTexture8::SetLOD(DWORD LODNew)
{
    return ProxyInterface->SetLOD(LODNew);
}

DWORD STDMETHODCALLTYPE Direct3DTexture8::GetLOD()
{
    return ProxyInterface->GetLOD();
}

DWORD STDMETHODCALLTYPE Direct3DTexture8::GetLevelCount()
{
    return ProxyInterface->GetLevelCount();
}

HRESULT STDMETHODCALLTYPE Direct3DTexture8::GetLevelDesc(UINT Level, D3DSURFACE_DESC8* pDesc)
{
    if (pDesc == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    D3DSURFACE_DESC SurfaceDesc;
    const HRESULT hr = ProxyInterface->GetLevelDesc(Level, &SurfaceDesc);
    if (FAILED(hr))
    {
        return hr;
    }
    ConvertSurfaceDesc(SurfaceDesc, *pDesc);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DTexture8::GetSurfaceLevel(UINT Level, Direct3DSurface8** ppSurfaceLevel)
{
    if (ppSurfaceLevel == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppSurfaceLevel = nullptr;
    IDirect3DSurface9* SurfaceInterface = nullptr;
    const HRESULT hr = ProxyInterface->GetSurfaceLevel(Level, &SurfaceInterface);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppSurfaceLevel = GetOrCreateWrapper<Direct3DSurface8>(Device, SurfaceInterface);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DTexture8::LockRect(UINT Level, D3DLOCKED_RECT* pLockedRect, const RECT* pRect, DWORD Flags)
{
    if ((Flags & D3DLOCK_DISCARD) != 0 && !SupportsDiscard)
    {
        Flags &= ~D3DLOCK_DISCARD;
    }
    return ProxyInterface->LockRect(Level, pLockedRect, pRect, Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DTexture8::UnlockRect(UINT Level)
{
    return ProxyInterface->UnlockRect(Level);
}

HRESULT STDMETHODCALLTYPE Direct3DTexture8::AddDirtyRect(const RECT* pDirtyRect)
{
    return ProxyInterface->AddDirtyRect(pDirtyRect);
}

// ============================================================================
// Direct3DCubeTexture8
// ============================================================================

Direct3DCubeTexture8::Direct3DCubeTexture8(Direct3DDevice8* Device, IDirect3DCubeTexture9* ProxyInterface)
    : Device(Device), ProxyInterface(ProxyInterface)
{
    if (g_cubeTexture8Vtable.load(std::memory_order_relaxed) == nullptr)
    {
        g_cubeTexture8Vtable.store(*reinterpret_cast<const void* const*>(this), std::memory_order_release);
    }
    if (ProxyInterface != nullptr)
    {
        D3DSURFACE_DESC desc{};
        if (SUCCEEDED(ProxyInterface->GetLevelDesc(0, &desc)))
        {
            SupportsDiscard = (desc.Usage & D3DUSAGE_DYNAMIC) != 0;
        }
    }
    if (Device != nullptr)
    {
        Device->AddInternalRef();
    }
}

Direct3DCubeTexture8::Direct3DCubeTexture8(Direct3DDevice8* Device, IDirect3DCubeTexture9* ProxyInterface, bool SupportsDiscard)
    : Device(Device), ProxyInterface(ProxyInterface), SupportsDiscard(SupportsDiscard)
{
    if (g_cubeTexture8Vtable.load(std::memory_order_relaxed) == nullptr)
    {
        g_cubeTexture8Vtable.store(*reinterpret_cast<const void* const*>(this), std::memory_order_release);
    }
    if (Device != nullptr)
    {
        Device->AddInternalRef();
    }
}

Direct3DCubeTexture8::~Direct3DCubeTexture8()
{
    if (Device != nullptr)
    {
        Device->ReleaseInternalRef();
    }
}

HRESULT STDMETHODCALLTYPE Direct3DCubeTexture8::QueryInterface(REFIID riid, void** ppvObj)
{
    if (ppvObj == nullptr)
    {
        return E_POINTER;
    }
    if (riid == __uuidof(this) || riid == __uuidof(IUnknown))
    {
        AddRef();
        *ppvObj = this;
        return S_OK;
    }
    *ppvObj = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE Direct3DCubeTexture8::AddRef()
{
    return AddRefChildWrapper(ProxyInterface, UnattachedRefCount);
}

ULONG STDMETHODCALLTYPE Direct3DCubeTexture8::Release()
{
    return ReleaseChildWrapper(this, ProxyInterface, UnattachedRefCount);
}

HRESULT STDMETHODCALLTYPE Direct3DCubeTexture8::GetDevice(Direct3DDevice8** ppDevice)
{
    if (ppDevice == nullptr || Device == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    IDirect3DDevice9* dev9 = nullptr;
    const HRESULT hr = ProxyInterface->GetDevice(&dev9);
    if (FAILED(hr) || dev9 == nullptr)
    {
        return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
    }
    Device->AcquireFromChild(dev9);
    *ppDevice = Device;
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DCubeTexture8::SetPrivateData(REFGUID refguid, const void* pData, DWORD SizeOfData, DWORD Flags)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->SetPrivateData(refguid, pData, SizeOfData, Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DCubeTexture8::GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->GetPrivateData(refguid, pData, pSizeOfData);
}

HRESULT STDMETHODCALLTYPE Direct3DCubeTexture8::FreePrivateData(REFGUID refguid)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->FreePrivateData(refguid);
}

DWORD STDMETHODCALLTYPE Direct3DCubeTexture8::SetPriority(DWORD PriorityNew)
{
    return ProxyInterface->SetPriority(PriorityNew);
}

DWORD STDMETHODCALLTYPE Direct3DCubeTexture8::GetPriority()
{
    return ProxyInterface->GetPriority();
}

void STDMETHODCALLTYPE Direct3DCubeTexture8::PreLoad()
{
    ProxyInterface->PreLoad();
}

D3DRESOURCETYPE STDMETHODCALLTYPE Direct3DCubeTexture8::GetType()
{
    return D3DRTYPE_CUBETEXTURE;
}

DWORD STDMETHODCALLTYPE Direct3DCubeTexture8::SetLOD(DWORD LODNew)
{
    return ProxyInterface->SetLOD(LODNew);
}

DWORD STDMETHODCALLTYPE Direct3DCubeTexture8::GetLOD()
{
    return ProxyInterface->GetLOD();
}

DWORD STDMETHODCALLTYPE Direct3DCubeTexture8::GetLevelCount()
{
    return ProxyInterface->GetLevelCount();
}

HRESULT STDMETHODCALLTYPE Direct3DCubeTexture8::GetLevelDesc(UINT Level, D3DSURFACE_DESC8* pDesc)
{
    if (pDesc == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    D3DSURFACE_DESC SurfaceDesc;
    const HRESULT hr = ProxyInterface->GetLevelDesc(Level, &SurfaceDesc);
    if (FAILED(hr))
    {
        return hr;
    }
    ConvertSurfaceDesc(SurfaceDesc, *pDesc);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DCubeTexture8::GetCubeMapSurface(D3DCUBEMAP_FACES FaceType, UINT Level, Direct3DSurface8** ppCubeMapSurface)
{
    if (ppCubeMapSurface == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppCubeMapSurface = nullptr;
    IDirect3DSurface9* SurfaceInterface = nullptr;
    const HRESULT hr = ProxyInterface->GetCubeMapSurface(FaceType, Level, &SurfaceInterface);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppCubeMapSurface = GetOrCreateWrapper<Direct3DSurface8>(Device, SurfaceInterface);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DCubeTexture8::LockRect(D3DCUBEMAP_FACES FaceType, UINT Level, D3DLOCKED_RECT* pLockedRect, const RECT* pRect, DWORD Flags)
{
    if ((Flags & D3DLOCK_DISCARD) != 0 && !SupportsDiscard)
    {
        Flags &= ~D3DLOCK_DISCARD;
    }
    return ProxyInterface->LockRect(FaceType, Level, pLockedRect, pRect, Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DCubeTexture8::UnlockRect(D3DCUBEMAP_FACES FaceType, UINT Level)
{
    return ProxyInterface->UnlockRect(FaceType, Level);
}

HRESULT STDMETHODCALLTYPE Direct3DCubeTexture8::AddDirtyRect(D3DCUBEMAP_FACES FaceType, const RECT* pDirtyRect)
{
    return ProxyInterface->AddDirtyRect(FaceType, pDirtyRect);
}

// ============================================================================
// Direct3DVolumeTexture8
// ============================================================================

Direct3DVolumeTexture8::Direct3DVolumeTexture8(Direct3DDevice8* Device, IDirect3DVolumeTexture9* ProxyInterface)
    : Device(Device), ProxyInterface(ProxyInterface)
{
    if (g_volumeTexture8Vtable.load(std::memory_order_relaxed) == nullptr)
    {
        g_volumeTexture8Vtable.store(*reinterpret_cast<const void* const*>(this), std::memory_order_release);
    }
    if (ProxyInterface != nullptr)
    {
        D3DVOLUME_DESC desc{};
        if (SUCCEEDED(ProxyInterface->GetLevelDesc(0, &desc)))
        {
            SupportsDiscard = (desc.Usage & D3DUSAGE_DYNAMIC) != 0;
        }
    }
    if (Device != nullptr)
    {
        Device->AddInternalRef();
    }
}

Direct3DVolumeTexture8::Direct3DVolumeTexture8(Direct3DDevice8* Device, IDirect3DVolumeTexture9* ProxyInterface, bool SupportsDiscard)
    : Device(Device), ProxyInterface(ProxyInterface), SupportsDiscard(SupportsDiscard)
{
    if (g_volumeTexture8Vtable.load(std::memory_order_relaxed) == nullptr)
    {
        g_volumeTexture8Vtable.store(*reinterpret_cast<const void* const*>(this), std::memory_order_release);
    }
    if (Device != nullptr)
    {
        Device->AddInternalRef();
    }
}

Direct3DVolumeTexture8::~Direct3DVolumeTexture8()
{
    if (Device != nullptr)
    {
        Device->ReleaseInternalRef();
    }
}

HRESULT STDMETHODCALLTYPE Direct3DVolumeTexture8::QueryInterface(REFIID riid, void** ppvObj)
{
    if (ppvObj == nullptr)
    {
        return E_POINTER;
    }
    if (riid == __uuidof(this) || riid == __uuidof(IUnknown))
    {
        AddRef();
        *ppvObj = this;
        return S_OK;
    }
    *ppvObj = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE Direct3DVolumeTexture8::AddRef()
{
    return AddRefChildWrapper(ProxyInterface, UnattachedRefCount);
}

ULONG STDMETHODCALLTYPE Direct3DVolumeTexture8::Release()
{
    return ReleaseChildWrapper(this, ProxyInterface, UnattachedRefCount);
}

HRESULT STDMETHODCALLTYPE Direct3DVolumeTexture8::GetDevice(Direct3DDevice8** ppDevice)
{
    if (ppDevice == nullptr || Device == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    IDirect3DDevice9* dev9 = nullptr;
    const HRESULT hr = ProxyInterface->GetDevice(&dev9);
    if (FAILED(hr) || dev9 == nullptr)
    {
        return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
    }
    Device->AcquireFromChild(dev9);
    *ppDevice = Device;
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DVolumeTexture8::SetPrivateData(REFGUID refguid, const void* pData, DWORD SizeOfData, DWORD Flags)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->SetPrivateData(refguid, pData, SizeOfData, Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DVolumeTexture8::GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->GetPrivateData(refguid, pData, pSizeOfData);
}

HRESULT STDMETHODCALLTYPE Direct3DVolumeTexture8::FreePrivateData(REFGUID refguid)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->FreePrivateData(refguid);
}

DWORD STDMETHODCALLTYPE Direct3DVolumeTexture8::SetPriority(DWORD PriorityNew)
{
    return ProxyInterface->SetPriority(PriorityNew);
}

DWORD STDMETHODCALLTYPE Direct3DVolumeTexture8::GetPriority()
{
    return ProxyInterface->GetPriority();
}

void STDMETHODCALLTYPE Direct3DVolumeTexture8::PreLoad()
{
    ProxyInterface->PreLoad();
}

D3DRESOURCETYPE STDMETHODCALLTYPE Direct3DVolumeTexture8::GetType()
{
    return D3DRTYPE_VOLUMETEXTURE;
}

DWORD STDMETHODCALLTYPE Direct3DVolumeTexture8::SetLOD(DWORD LODNew)
{
    return ProxyInterface->SetLOD(LODNew);
}

DWORD STDMETHODCALLTYPE Direct3DVolumeTexture8::GetLOD()
{
    return ProxyInterface->GetLOD();
}

DWORD STDMETHODCALLTYPE Direct3DVolumeTexture8::GetLevelCount()
{
    return ProxyInterface->GetLevelCount();
}

HRESULT STDMETHODCALLTYPE Direct3DVolumeTexture8::GetLevelDesc(UINT Level, D3DVOLUME_DESC8* pDesc)
{
    if (pDesc == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    D3DVOLUME_DESC VolumeDesc;
    const HRESULT hr = ProxyInterface->GetLevelDesc(Level, &VolumeDesc);
    if (FAILED(hr))
    {
        return hr;
    }
    ConvertVolumeDesc(VolumeDesc, *pDesc);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DVolumeTexture8::GetVolumeLevel(UINT Level, Direct3DVolume8** ppVolumeLevel)
{
    if (ppVolumeLevel == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppVolumeLevel = nullptr;
    IDirect3DVolume9* VolumeInterface = nullptr;
    const HRESULT hr = ProxyInterface->GetVolumeLevel(Level, &VolumeInterface);
    if (FAILED(hr))
    {
        return hr;
    }
    *ppVolumeLevel = GetOrCreateWrapper<Direct3DVolume8>(Device, VolumeInterface);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DVolumeTexture8::LockBox(UINT Level, D3DLOCKED_BOX* pLockedVolume, const D3DBOX* pBox, DWORD Flags)
{
    if ((Flags & D3DLOCK_DISCARD) != 0 && !SupportsDiscard)
    {
        Flags &= ~D3DLOCK_DISCARD;
    }
    return ProxyInterface->LockBox(Level, pLockedVolume, pBox, Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DVolumeTexture8::UnlockBox(UINT Level)
{
    return ProxyInterface->UnlockBox(Level);
}

HRESULT STDMETHODCALLTYPE Direct3DVolumeTexture8::AddDirtyBox(const D3DBOX* pDirtyBox)
{
    return ProxyInterface->AddDirtyBox(pDirtyBox);
}

// ============================================================================
// Direct3DSurface8
// ============================================================================

Direct3DSurface8::Direct3DSurface8(Direct3DDevice8* Device, IDirect3DSurface9* ProxyInterface)
    : Device(Device), ProxyInterface(ProxyInterface)
{
    if (ProxyInterface != nullptr)
    {
        D3DSURFACE_DESC desc{};
        if (SUCCEEDED(ProxyInterface->GetDesc(&desc)))
        {
            SupportsDiscard = (desc.Usage & D3DUSAGE_DYNAMIC) != 0;
        }
    }
    if (Device != nullptr)
    {
        Device->AddInternalRef();
    }
}

Direct3DSurface8::Direct3DSurface8(Direct3DDevice8* Device, IDirect3DSurface9* ProxyInterface, bool SupportsDiscard)
    : Device(Device), ProxyInterface(ProxyInterface), SupportsDiscard(SupportsDiscard)
{
    if (Device != nullptr)
    {
        Device->AddInternalRef();
    }
}

Direct3DSurface8::~Direct3DSurface8()
{
    if (Device != nullptr)
    {
        Device->ReleaseInternalRef();
    }
}

HRESULT STDMETHODCALLTYPE Direct3DSurface8::QueryInterface(REFIID riid, void** ppvObj)
{
    if (ppvObj == nullptr)
    {
        return E_POINTER;
    }
    if (riid == __uuidof(this) || riid == __uuidof(IUnknown))
    {
        AddRef();
        *ppvObj = this;
        return S_OK;
    }
    *ppvObj = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE Direct3DSurface8::AddRef()
{
    return AddRefChildWrapper(ProxyInterface, UnattachedRefCount);
}

ULONG STDMETHODCALLTYPE Direct3DSurface8::Release()
{
    return ReleaseChildWrapper(this, ProxyInterface, UnattachedRefCount);
}

HRESULT STDMETHODCALLTYPE Direct3DSurface8::GetDevice(Direct3DDevice8** ppDevice)
{
    if (ppDevice == nullptr || Device == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    IDirect3DDevice9* dev9 = nullptr;
    const HRESULT hr = ProxyInterface->GetDevice(&dev9);
    if (FAILED(hr) || dev9 == nullptr)
    {
        return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
    }
    Device->AcquireFromChild(dev9);
    *ppDevice = Device;
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DSurface8::SetPrivateData(REFGUID refguid, const void* pData, DWORD SizeOfData, DWORD Flags)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->SetPrivateData(refguid, pData, SizeOfData, Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DSurface8::GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->GetPrivateData(refguid, pData, pSizeOfData);
}

HRESULT STDMETHODCALLTYPE Direct3DSurface8::FreePrivateData(REFGUID refguid)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->FreePrivateData(refguid);
}

HRESULT STDMETHODCALLTYPE Direct3DSurface8::GetContainer(REFIID riid, void** ppContainer)
{
    if (ppContainer == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppContainer = nullptr;

    if (riid == __uuidof(Direct3DDevice8))
    {
        if (Device == nullptr) return D3DERR_INVALIDCALL;
        IDirect3DDevice9* dev9 = nullptr;
        const HRESULT hr = ProxyInterface->GetDevice(&dev9);
        if (FAILED(hr) || dev9 == nullptr) return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
        Device->AcquireFromChild(dev9);
        *ppContainer = Device;
        return D3D_OK;
    }
    if (riid == __uuidof(Direct3DSwapChain8))
    {
        IDirect3DSwapChain9* sc = nullptr;
        const HRESULT hr = ProxyInterface->GetContainer(__uuidof(IDirect3DSwapChain9), reinterpret_cast<void**>(&sc));
        if (FAILED(hr)) return hr;
        *ppContainer = GetOrCreateSwapChainWrapper(Device, sc);
        return D3D_OK;
    }
    if (riid == __uuidof(Direct3DTexture8))
    {
        IDirect3DTexture9* tex = nullptr;
        const HRESULT hr = ProxyInterface->GetContainer(__uuidof(IDirect3DTexture9), reinterpret_cast<void**>(&tex));
        if (FAILED(hr)) return hr;
        *ppContainer = GetOrCreateWrapper<Direct3DTexture8>(Device, tex);
        return D3D_OK;
    }
    if (riid == __uuidof(Direct3DCubeTexture8))
    {
        IDirect3DCubeTexture9* tex = nullptr;
        const HRESULT hr = ProxyInterface->GetContainer(__uuidof(IDirect3DCubeTexture9), reinterpret_cast<void**>(&tex));
        if (FAILED(hr)) return hr;
        *ppContainer = GetOrCreateWrapper<Direct3DCubeTexture8>(Device, tex);
        return D3D_OK;
    }
    return E_NOINTERFACE;
}

HRESULT STDMETHODCALLTYPE Direct3DSurface8::GetDesc(D3DSURFACE_DESC8* pDesc)
{
    if (pDesc == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    D3DSURFACE_DESC SurfaceDesc;
    const HRESULT hr = ProxyInterface->GetDesc(&SurfaceDesc);
    if (FAILED(hr))
    {
        return hr;
    }
    ConvertSurfaceDesc(SurfaceDesc, *pDesc);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DSurface8::LockRect(D3DLOCKED_RECT* pLockedRect, const RECT* pRect, DWORD Flags)
{
    if ((Flags & D3DLOCK_DISCARD) != 0 && !SupportsDiscard)
    {
        Flags &= ~D3DLOCK_DISCARD;
    }
    return ProxyInterface->LockRect(pLockedRect, pRect, Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DSurface8::UnlockRect()
{
    return ProxyInterface->UnlockRect();
}

// ============================================================================
// Direct3DVolume8
// ============================================================================

Direct3DVolume8::Direct3DVolume8(Direct3DDevice8* Device, IDirect3DVolume9* ProxyInterface)
    : Device(Device), ProxyInterface(ProxyInterface)
{
    if (ProxyInterface != nullptr)
    {
        D3DVOLUME_DESC desc{};
        if (SUCCEEDED(ProxyInterface->GetDesc(&desc)))
        {
            SupportsDiscard = (desc.Usage & D3DUSAGE_DYNAMIC) != 0;
        }
    }
    if (Device != nullptr)
    {
        Device->AddInternalRef();
    }
}

Direct3DVolume8::~Direct3DVolume8()
{
    if (Device != nullptr)
    {
        Device->ReleaseInternalRef();
    }
}

HRESULT STDMETHODCALLTYPE Direct3DVolume8::QueryInterface(REFIID riid, void** ppvObj)
{
    if (ppvObj == nullptr)
    {
        return E_POINTER;
    }
    if (riid == __uuidof(this) || riid == __uuidof(IUnknown))
    {
        AddRef();
        *ppvObj = this;
        return S_OK;
    }
    *ppvObj = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE Direct3DVolume8::AddRef()
{
    return AddRefChildWrapper(ProxyInterface, UnattachedRefCount);
}

ULONG STDMETHODCALLTYPE Direct3DVolume8::Release()
{
    return ReleaseChildWrapper(this, ProxyInterface, UnattachedRefCount);
}

HRESULT STDMETHODCALLTYPE Direct3DVolume8::GetDevice(Direct3DDevice8** ppDevice)
{
    if (ppDevice == nullptr || Device == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    IDirect3DDevice9* dev9 = nullptr;
    const HRESULT hr = ProxyInterface->GetDevice(&dev9);
    if (FAILED(hr) || dev9 == nullptr)
    {
        return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
    }
    Device->AcquireFromChild(dev9);
    *ppDevice = Device;
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DVolume8::SetPrivateData(REFGUID refguid, const void* pData, DWORD SizeOfData, DWORD Flags)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->SetPrivateData(refguid, pData, SizeOfData, Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DVolume8::GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->GetPrivateData(refguid, pData, pSizeOfData);
}

HRESULT STDMETHODCALLTYPE Direct3DVolume8::FreePrivateData(REFGUID refguid)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->FreePrivateData(refguid);
}

HRESULT STDMETHODCALLTYPE Direct3DVolume8::GetContainer(REFIID riid, void** ppContainer)
{
    if (ppContainer == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    *ppContainer = nullptr;
    if (riid == __uuidof(Direct3DDevice8))
    {
        if (Device == nullptr) return D3DERR_INVALIDCALL;
        IDirect3DDevice9* dev9 = nullptr;
        const HRESULT hr = ProxyInterface->GetDevice(&dev9);
        if (FAILED(hr) || dev9 == nullptr) return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
        Device->AcquireFromChild(dev9);
        *ppContainer = Device;
        return D3D_OK;
    }
    if (riid == __uuidof(Direct3DVolumeTexture8))
    {
        IDirect3DVolumeTexture9* tex = nullptr;
        const HRESULT hr = ProxyInterface->GetContainer(__uuidof(IDirect3DVolumeTexture9), reinterpret_cast<void**>(&tex));
        if (FAILED(hr)) return hr;
        *ppContainer = GetOrCreateWrapper<Direct3DVolumeTexture8>(Device, tex);
        return D3D_OK;
    }
    return E_NOINTERFACE;
}

HRESULT STDMETHODCALLTYPE Direct3DVolume8::GetDesc(D3DVOLUME_DESC8* pDesc)
{
    if (pDesc == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    D3DVOLUME_DESC VolumeDesc;
    const HRESULT hr = ProxyInterface->GetDesc(&VolumeDesc);
    if (FAILED(hr))
    {
        return hr;
    }
    ConvertVolumeDesc(VolumeDesc, *pDesc);
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DVolume8::LockBox(D3DLOCKED_BOX* pLockedVolume, const D3DBOX* pBox, DWORD Flags)
{
    if ((Flags & D3DLOCK_DISCARD) != 0 && !SupportsDiscard)
    {
        Flags &= ~D3DLOCK_DISCARD;
    }
    return ProxyInterface->LockBox(pLockedVolume, pBox, Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DVolume8::UnlockBox()
{
    return ProxyInterface->UnlockBox();
}

// ============================================================================
// Direct3DVertexBuffer8
// ============================================================================

Direct3DVertexBuffer8::Direct3DVertexBuffer8(Direct3DDevice8* Device, IDirect3DVertexBuffer9* ProxyInterface)
    : Device(Device), ProxyInterface(ProxyInterface)
{
    if (ProxyInterface != nullptr)
    {
        D3DVERTEXBUFFER_DESC desc{};
        if (SUCCEEDED(ProxyInterface->GetDesc(&desc)))
        {
            // R-08: D3D9 permits D3DLOCK_DISCARD on any D3DUSAGE_DYNAMIC VB regardless of D3DUSAGE_WRITEONLY.
            SupportsDiscard = (desc.Usage & D3DUSAGE_DYNAMIC) != 0;
        }
    }
    if (Device != nullptr)
    {
        Device->AddInternalRef();
    }
}

Direct3DVertexBuffer8::Direct3DVertexBuffer8(Direct3DDevice8* Device, IDirect3DVertexBuffer9* ProxyInterface, bool SupportsDiscard)
    : Device(Device), ProxyInterface(ProxyInterface), SupportsDiscard(SupportsDiscard)
{
    if (Device != nullptr)
    {
        Device->AddInternalRef();
    }
}

Direct3DVertexBuffer8::~Direct3DVertexBuffer8()
{
    if (Device != nullptr)
    {
        Device->ReleaseInternalRef();
    }
}

HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::QueryInterface(REFIID riid, void** ppvObj)
{
    if (ppvObj == nullptr)
    {
        return E_POINTER;
    }
    if (riid == __uuidof(this) || riid == __uuidof(IUnknown))
    {
        AddRef();
        *ppvObj = this;
        return S_OK;
    }
    *ppvObj = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE Direct3DVertexBuffer8::AddRef()
{
    return AddRefChildWrapper(ProxyInterface, UnattachedRefCount);
}

ULONG STDMETHODCALLTYPE Direct3DVertexBuffer8::Release()
{
    return ReleaseChildWrapper(this, ProxyInterface, UnattachedRefCount);
}

HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::GetDevice(Direct3DDevice8** ppDevice)
{
    if (ppDevice == nullptr || Device == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    IDirect3DDevice9* dev9 = nullptr;
    const HRESULT hr = ProxyInterface->GetDevice(&dev9);
    if (FAILED(hr) || dev9 == nullptr)
    {
        return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
    }
    Device->AcquireFromChild(dev9);
    *ppDevice = Device;
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::SetPrivateData(REFGUID refguid, const void* pData, DWORD SizeOfData, DWORD Flags)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->SetPrivateData(refguid, pData, SizeOfData, Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->GetPrivateData(refguid, pData, pSizeOfData);
}

HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::FreePrivateData(REFGUID refguid)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->FreePrivateData(refguid);
}

DWORD STDMETHODCALLTYPE Direct3DVertexBuffer8::SetPriority(DWORD PriorityNew)
{
    return ProxyInterface->SetPriority(PriorityNew);
}

DWORD STDMETHODCALLTYPE Direct3DVertexBuffer8::GetPriority()
{
    return ProxyInterface->GetPriority();
}

void STDMETHODCALLTYPE Direct3DVertexBuffer8::PreLoad()
{
    ProxyInterface->PreLoad();
}

D3DRESOURCETYPE STDMETHODCALLTYPE Direct3DVertexBuffer8::GetType()
{
    return D3DRTYPE_VERTEXBUFFER;
}

HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::Lock(UINT OffsetToLock, UINT SizeToLock, BYTE** ppbData, DWORD Flags)
{
    if ((Flags & D3DLOCK_DISCARD) != 0 && !SupportsDiscard)
    {
        Flags &= ~D3DLOCK_DISCARD;
    }
    return ProxyInterface->Lock(OffsetToLock, SizeToLock, reinterpret_cast<void**>(ppbData), Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::Unlock()
{
    return ProxyInterface->Unlock();
}

HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::GetDesc(D3DVERTEXBUFFER_DESC* pDesc)
{
    return ProxyInterface->GetDesc(pDesc);
}

// ============================================================================
// Direct3DIndexBuffer8
// ============================================================================

Direct3DIndexBuffer8::Direct3DIndexBuffer8(Direct3DDevice8* Device, IDirect3DIndexBuffer9* ProxyInterface)
    : Device(Device), ProxyInterface(ProxyInterface)
{
    if (ProxyInterface != nullptr)
    {
        D3DINDEXBUFFER_DESC desc{};
        if (SUCCEEDED(ProxyInterface->GetDesc(&desc)))
        {
            // R-08: D3D9 permits D3DLOCK_DISCARD on any D3DUSAGE_DYNAMIC IB regardless of D3DUSAGE_WRITEONLY.
            SupportsDiscard = (desc.Usage & D3DUSAGE_DYNAMIC) != 0;
        }
    }
    if (Device != nullptr)
    {
        Device->AddInternalRef();
    }
}

Direct3DIndexBuffer8::Direct3DIndexBuffer8(Direct3DDevice8* Device, IDirect3DIndexBuffer9* ProxyInterface, bool SupportsDiscard)
    : Device(Device), ProxyInterface(ProxyInterface), SupportsDiscard(SupportsDiscard)
{
    if (Device != nullptr)
    {
        Device->AddInternalRef();
    }
}

Direct3DIndexBuffer8::~Direct3DIndexBuffer8()
{
    if (Device != nullptr)
    {
        Device->ReleaseInternalRef();
    }
}

HRESULT STDMETHODCALLTYPE Direct3DIndexBuffer8::QueryInterface(REFIID riid, void** ppvObj)
{
    if (ppvObj == nullptr)
    {
        return E_POINTER;
    }
    if (riid == __uuidof(this) || riid == __uuidof(IUnknown))
    {
        AddRef();
        *ppvObj = this;
        return S_OK;
    }
    *ppvObj = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE Direct3DIndexBuffer8::AddRef()
{
    return AddRefChildWrapper(ProxyInterface, UnattachedRefCount);
}

ULONG STDMETHODCALLTYPE Direct3DIndexBuffer8::Release()
{
    return ReleaseChildWrapper(this, ProxyInterface, UnattachedRefCount);
}

HRESULT STDMETHODCALLTYPE Direct3DIndexBuffer8::GetDevice(Direct3DDevice8** ppDevice)
{
    if (ppDevice == nullptr || Device == nullptr)
    {
        return D3DERR_INVALIDCALL;
    }
    IDirect3DDevice9* dev9 = nullptr;
    const HRESULT hr = ProxyInterface->GetDevice(&dev9);
    if (FAILED(hr) || dev9 == nullptr)
    {
        return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
    }
    Device->AcquireFromChild(dev9);
    *ppDevice = Device;
    return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DIndexBuffer8::SetPrivateData(REFGUID refguid, const void* pData, DWORD SizeOfData, DWORD Flags)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->SetPrivateData(refguid, pData, SizeOfData, Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DIndexBuffer8::GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->GetPrivateData(refguid, pData, pSizeOfData);
}

HRESULT STDMETHODCALLTYPE Direct3DIndexBuffer8::FreePrivateData(REFGUID refguid)
{
    if (IsEqualGUID(refguid, kInternalWrapperGuid)) return D3DERR_INVALIDCALL;
    return ProxyInterface->FreePrivateData(refguid);
}

DWORD STDMETHODCALLTYPE Direct3DIndexBuffer8::SetPriority(DWORD PriorityNew)
{
    return ProxyInterface->SetPriority(PriorityNew);
}

DWORD STDMETHODCALLTYPE Direct3DIndexBuffer8::GetPriority()
{
    return ProxyInterface->GetPriority();
}

void STDMETHODCALLTYPE Direct3DIndexBuffer8::PreLoad()
{
    ProxyInterface->PreLoad();
}

D3DRESOURCETYPE STDMETHODCALLTYPE Direct3DIndexBuffer8::GetType()
{
    return D3DRTYPE_INDEXBUFFER;
}

HRESULT STDMETHODCALLTYPE Direct3DIndexBuffer8::Lock(UINT OffsetToLock, UINT SizeToLock, BYTE** ppbData, DWORD Flags)
{
    if ((Flags & D3DLOCK_DISCARD) != 0 && !SupportsDiscard)
    {
        Flags &= ~D3DLOCK_DISCARD;
    }
    return ProxyInterface->Lock(OffsetToLock, SizeToLock, reinterpret_cast<void**>(ppbData), Flags);
}

HRESULT STDMETHODCALLTYPE Direct3DIndexBuffer8::Unlock()
{
    return ProxyInterface->Unlock();
}

HRESULT STDMETHODCALLTYPE Direct3DIndexBuffer8::GetDesc(D3DINDEXBUFFER_DESC* pDesc)
{
    return ProxyInterface->GetDesc(pDesc);
}
