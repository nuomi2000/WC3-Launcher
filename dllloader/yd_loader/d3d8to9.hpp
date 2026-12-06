// d3d8to9 - Direct3D 8 to Direct3D 9 translation layer
// Copyright (C) 2015 Patrick Mours. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause
// See licenses/d3d8to9.BSD-2-Clause.txt for the full license text.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d9.h>
#include <atomic>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include <pshpack4.h>

#define D3DSWAPEFFECT_COPY_VSYNC static_cast<D3DSWAPEFFECT>(4)
#define D3DVS_VERSION_8(Major, Minor) (0xFFFE0000 | ((Major) << 8) | (Minor))
#define D3DPS_VERSION_8(Major, Minor) (0xFFFF0000 | ((Major) << 8) | (Minor))
#ifndef D3DFMT_W11V11U10
#define D3DFMT_W11V11U10 static_cast<D3DFORMAT>(65)
#endif
#ifndef D3DCAPS2_CANRENDERWINDOWED
#define D3DCAPS2_CANRENDERWINDOWED 0x00080000L
#endif

struct D3DADAPTER_IDENTIFIER8
{
    char Driver[MAX_DEVICE_IDENTIFIER_STRING];
    char Description[MAX_DEVICE_IDENTIFIER_STRING];
    LARGE_INTEGER DriverVersion;
    DWORD VendorId;
    DWORD DeviceId;
    DWORD SubSysId;
    DWORD Revision;
    GUID DeviceIdentifier;
    DWORD WHQLLevel;
};

struct D3DPRESENT_PARAMETERS8
{
    UINT BackBufferWidth;
    UINT BackBufferHeight;
    D3DFORMAT BackBufferFormat;
    UINT BackBufferCount;
    D3DMULTISAMPLE_TYPE MultiSampleType;
    D3DSWAPEFFECT SwapEffect;
    HWND hDeviceWindow;
    BOOL Windowed;
    BOOL EnableAutoDepthStencil;
    D3DFORMAT AutoDepthStencilFormat;
    DWORD Flags;
    UINT FullScreen_RefreshRateInHz;
    UINT FullScreen_PresentationInterval;
};

struct D3DSURFACE_DESC8
{
    D3DFORMAT Format;
    D3DRESOURCETYPE Type;
    DWORD Usage;
    D3DPOOL Pool;
    UINT Size;
    D3DMULTISAMPLE_TYPE MultiSampleType;
    UINT Width;
    UINT Height;
};

struct D3DVOLUME_DESC8
{
    D3DFORMAT Format;
    D3DRESOURCETYPE Type;
    DWORD Usage;
    D3DPOOL Pool;
    UINT Size;
    UINT Width;
    UINT Height;
    UINT Depth;
};

struct D3DCAPS8
{
    D3DDEVTYPE DeviceType;
    UINT AdapterOrdinal;
    DWORD Caps;
    DWORD Caps2;
    DWORD Caps3;
    DWORD PresentationIntervals;
    DWORD CursorCaps;
    DWORD DevCaps;
    DWORD PrimitiveMiscCaps;
    DWORD RasterCaps;
    DWORD ZCmpCaps;
    DWORD SrcBlendCaps;
    DWORD DestBlendCaps;
    DWORD AlphaCmpCaps;
    DWORD ShadeCaps;
    DWORD TextureCaps;
    DWORD TextureFilterCaps;
    DWORD CubeTextureFilterCaps;
    DWORD VolumeTextureFilterCaps;
    DWORD TextureAddressCaps;
    DWORD VolumeTextureAddressCaps;
    DWORD LineCaps;
    DWORD MaxTextureWidth;
    DWORD MaxTextureHeight;
    DWORD MaxVolumeExtent;
    DWORD MaxTextureRepeat;
    DWORD MaxTextureAspectRatio;
    DWORD MaxAnisotropy;
    float MaxVertexW;
    float GuardBandLeft;
    float GuardBandTop;
    float GuardBandRight;
    float GuardBandBottom;
    float ExtentsAdjust;
    DWORD StencilCaps;
    DWORD FVFCaps;
    DWORD TextureOpCaps;
    DWORD MaxTextureBlendStages;
    DWORD MaxSimultaneousTextures;
    DWORD VertexProcessingCaps;
    DWORD MaxActiveLights;
    DWORD MaxUserClipPlanes;
    DWORD MaxVertexBlendMatrices;
    DWORD MaxVertexBlendMatrixIndex;
    float MaxPointSize;
    DWORD MaxPrimitiveCount;
    DWORD MaxVertexIndex;
    DWORD MaxStreams;
    DWORD MaxStreamStride;
    DWORD VertexShaderVersion;
    DWORD MaxVertexShaderConst;
    DWORD PixelShaderVersion;
    float MaxPixelShaderValue;
};

#include <poppack.h>

// Forward declarations of D3D8to9 wrapper classes
struct VertexShaderInfo;
class Direct3D8;
class Direct3DDevice8;
class Direct3DSwapChain8;
class Direct3DTexture8;
class Direct3DCubeTexture8;
class Direct3DVolumeTexture8;
class Direct3DSurface8;
class Direct3DVolume8;
class Direct3DVertexBuffer8;
class Direct3DIndexBuffer8;

class __declspec(uuid("1DD9E8DA-1C77-4D40-B0CF-98FEFDFF9512")) Direct3D8 : public IUnknown
{
    Direct3D8(const Direct3D8&) = delete;
    Direct3D8& operator=(const Direct3D8&) = delete;

public:
    explicit Direct3D8(IDirect3D9* ProxyInterface);
    ~Direct3D8();

    IDirect3D9* GetProxyInterface() const { return ProxyInterface; }

    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    virtual ULONG STDMETHODCALLTYPE AddRef() override;
    virtual ULONG STDMETHODCALLTYPE Release() override;

    virtual HRESULT STDMETHODCALLTYPE RegisterSoftwareDevice(void* pInitializeFunction);
    virtual UINT STDMETHODCALLTYPE GetAdapterCount();
    virtual HRESULT STDMETHODCALLTYPE GetAdapterIdentifier(UINT Adapter, DWORD Flags, D3DADAPTER_IDENTIFIER8* pIdentifier);
    virtual UINT STDMETHODCALLTYPE GetAdapterModeCount(UINT Adapter);
    virtual HRESULT STDMETHODCALLTYPE EnumAdapterModes(UINT Adapter, UINT Mode, D3DDISPLAYMODE* pMode);
    virtual HRESULT STDMETHODCALLTYPE GetAdapterDisplayMode(UINT Adapter, D3DDISPLAYMODE* pMode);
    virtual HRESULT STDMETHODCALLTYPE CheckDeviceType(UINT Adapter, D3DDEVTYPE CheckType, D3DFORMAT DisplayFormat, D3DFORMAT BackBufferFormat, BOOL Windowed);
    virtual HRESULT STDMETHODCALLTYPE CheckDeviceFormat(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat, DWORD Usage, D3DRESOURCETYPE RType, D3DFORMAT CheckFormat);
    virtual HRESULT STDMETHODCALLTYPE CheckDeviceMultiSampleType(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT SurfaceFormat, BOOL Windowed, D3DMULTISAMPLE_TYPE MultiSampleType);
    virtual HRESULT STDMETHODCALLTYPE CheckDepthStencilMatch(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat, D3DFORMAT RenderTargetFormat, D3DFORMAT DepthStencilFormat);
    virtual HRESULT STDMETHODCALLTYPE GetDeviceCaps(UINT Adapter, D3DDEVTYPE DeviceType, D3DCAPS8* pCaps);
    virtual HMONITOR STDMETHODCALLTYPE GetAdapterMonitor(UINT Adapter);
    virtual HRESULT STDMETHODCALLTYPE CreateDevice(UINT Adapter, D3DDEVTYPE DeviceType, HWND hFocusWindow, DWORD BehaviorFlags, D3DPRESENT_PARAMETERS8* pPresentationParameters, Direct3DDevice8** ppReturnedDeviceInterface);

private:
    IDirect3D9* const ProxyInterface;
    LONG RefCount = 1;
    UINT CurrentAdapterCount = 0;
    UINT CurrentAdapterModeCount[64] = {};
    std::vector<D3DDISPLAYMODE> CurrentAdapterModes[64];
};

class __declspec(uuid("7385E5DF-8FE8-41D5-86B6-D7B48547B6CF")) Direct3DDevice8 : public IUnknown
{
    Direct3DDevice8(const Direct3DDevice8&) = delete;
    Direct3DDevice8& operator=(const Direct3DDevice8&) = delete;

public:
    Direct3DDevice8(Direct3D8* d3d, IDirect3DDevice9* ProxyInterface, BOOL EnableZBufferDiscarding = FALSE);
    ~Direct3DDevice8();

    IDirect3DDevice9* GetProxyInterface() const { return ProxyInterface; }
    void AddInternalRef();
    void ReleaseInternalRef();
    void AcquireFromChild(IDirect3DDevice9* dev9);

    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    virtual ULONG STDMETHODCALLTYPE AddRef() override;
    virtual ULONG STDMETHODCALLTYPE Release() override;

    virtual HRESULT STDMETHODCALLTYPE TestCooperativeLevel();
    virtual UINT STDMETHODCALLTYPE GetAvailableTextureMem();
    virtual HRESULT STDMETHODCALLTYPE ResourceManagerDiscardBytes(DWORD Bytes);
    virtual HRESULT STDMETHODCALLTYPE GetDirect3D(Direct3D8** ppD3D8);
    virtual HRESULT STDMETHODCALLTYPE GetDeviceCaps(D3DCAPS8* pCaps);
    virtual HRESULT STDMETHODCALLTYPE GetDisplayMode(D3DDISPLAYMODE* pMode);
    virtual HRESULT STDMETHODCALLTYPE GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS* pParameters);
    virtual HRESULT STDMETHODCALLTYPE SetCursorProperties(UINT XHotSpot, UINT YHotSpot, Direct3DSurface8* pCursorBitmap);
    virtual void STDMETHODCALLTYPE SetCursorPosition(UINT XScreenSpace, UINT YScreenSpace, DWORD Flags);
    virtual BOOL STDMETHODCALLTYPE ShowCursor(BOOL bShow);
    virtual HRESULT STDMETHODCALLTYPE CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS8* pPresentationParameters, Direct3DSwapChain8** ppSwapChain);
    virtual HRESULT STDMETHODCALLTYPE Reset(D3DPRESENT_PARAMETERS8* pPresentationParameters);
    virtual HRESULT STDMETHODCALLTYPE Present(const RECT* pSourceRect, const RECT* pDestRect, HWND hDestWindowOverride, const RGNDATA* pDirtyRegion);
    virtual HRESULT STDMETHODCALLTYPE GetBackBuffer(UINT BackBuffer, D3DBACKBUFFER_TYPE Type, Direct3DSurface8** ppBackBuffer);
    virtual HRESULT STDMETHODCALLTYPE GetRasterStatus(D3DRASTER_STATUS* pRasterStatus);
    virtual void STDMETHODCALLTYPE SetGammaRamp(DWORD Flags, const D3DGAMMARAMP* pRamp);
    virtual void STDMETHODCALLTYPE GetGammaRamp(D3DGAMMARAMP* pRamp);
    virtual HRESULT STDMETHODCALLTYPE CreateTexture(UINT Width, UINT Height, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, Direct3DTexture8** ppTexture);
    virtual HRESULT STDMETHODCALLTYPE CreateVolumeTexture(UINT Width, UINT Height, UINT Depth, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, Direct3DVolumeTexture8** ppVolumeTexture);
    virtual HRESULT STDMETHODCALLTYPE CreateCubeTexture(UINT EdgeLength, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, Direct3DCubeTexture8** ppCubeTexture);
    virtual HRESULT STDMETHODCALLTYPE CreateVertexBuffer(UINT Length, DWORD Usage, DWORD FVF, D3DPOOL Pool, Direct3DVertexBuffer8** ppVertexBuffer);
    virtual HRESULT STDMETHODCALLTYPE CreateIndexBuffer(UINT Length, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, Direct3DIndexBuffer8** ppIndexBuffer);
    virtual HRESULT STDMETHODCALLTYPE CreateRenderTarget(UINT Width, UINT Height, D3DFORMAT Format, D3DMULTISAMPLE_TYPE MultiSample, BOOL Lockable, Direct3DSurface8** ppSurface);
    virtual HRESULT STDMETHODCALLTYPE CreateDepthStencilSurface(UINT Width, UINT Height, D3DFORMAT Format, D3DMULTISAMPLE_TYPE MultiSample, Direct3DSurface8** ppSurface);
    virtual HRESULT STDMETHODCALLTYPE CreateImageSurface(UINT Width, UINT Height, D3DFORMAT Format, Direct3DSurface8** ppSurface);
    virtual HRESULT STDMETHODCALLTYPE CopyRects(Direct3DSurface8* pSourceSurface, const RECT* pSourceRectsArray, UINT cRects, Direct3DSurface8* pDestinationSurface, const POINT* pDestPointsArray);
    virtual HRESULT STDMETHODCALLTYPE UpdateTexture(IUnknown* pSourceTexture, IUnknown* pDestinationTexture);
    virtual HRESULT STDMETHODCALLTYPE GetFrontBuffer(Direct3DSurface8* pDestSurface);
    virtual HRESULT STDMETHODCALLTYPE SetRenderTarget(Direct3DSurface8* pRenderTarget, Direct3DSurface8* pNewZStencil);
    virtual HRESULT STDMETHODCALLTYPE GetRenderTarget(Direct3DSurface8** ppRenderTarget);
    virtual HRESULT STDMETHODCALLTYPE GetDepthStencilSurface(Direct3DSurface8** ppZStencilSurface);
    virtual HRESULT STDMETHODCALLTYPE BeginScene();
    virtual HRESULT STDMETHODCALLTYPE EndScene();
    virtual HRESULT STDMETHODCALLTYPE Clear(DWORD Count, const D3DRECT* pRects, DWORD Flags, D3DCOLOR Color, float Z, DWORD Stencil);
    virtual HRESULT STDMETHODCALLTYPE SetTransform(D3DTRANSFORMSTATETYPE State, const D3DMATRIX* pMatrix);
    virtual HRESULT STDMETHODCALLTYPE GetTransform(D3DTRANSFORMSTATETYPE State, D3DMATRIX* pMatrix);
    virtual HRESULT STDMETHODCALLTYPE MultiplyTransform(D3DTRANSFORMSTATETYPE State, const D3DMATRIX* pMatrix);
    virtual HRESULT STDMETHODCALLTYPE SetViewport(const D3DVIEWPORT9* pViewport);
    virtual HRESULT STDMETHODCALLTYPE GetViewport(D3DVIEWPORT9* pViewport);
    virtual HRESULT STDMETHODCALLTYPE SetMaterial(const D3DMATERIAL9* pMaterial);
    virtual HRESULT STDMETHODCALLTYPE GetMaterial(D3DMATERIAL9* pMaterial);
    virtual HRESULT STDMETHODCALLTYPE SetLight(DWORD Index, const D3DLIGHT9* pLight);
    virtual HRESULT STDMETHODCALLTYPE GetLight(DWORD Index, D3DLIGHT9* pLight);
    virtual HRESULT STDMETHODCALLTYPE LightEnable(DWORD Index, BOOL Enable);
    virtual HRESULT STDMETHODCALLTYPE GetLightEnable(DWORD Index, BOOL* pEnable);
    virtual HRESULT STDMETHODCALLTYPE SetClipPlane(DWORD Index, const float* pPlane);
    virtual HRESULT STDMETHODCALLTYPE GetClipPlane(DWORD Index, float* pPlane);
    virtual HRESULT STDMETHODCALLTYPE SetRenderState(D3DRENDERSTATETYPE State, DWORD Value);
    virtual HRESULT STDMETHODCALLTYPE GetRenderState(D3DRENDERSTATETYPE State, DWORD* pValue);
    virtual HRESULT STDMETHODCALLTYPE BeginStateBlock();
    virtual HRESULT STDMETHODCALLTYPE EndStateBlock(DWORD* pToken);
    virtual HRESULT STDMETHODCALLTYPE ApplyStateBlock(DWORD Token);
    virtual HRESULT STDMETHODCALLTYPE CaptureStateBlock(DWORD Token);
    virtual HRESULT STDMETHODCALLTYPE DeleteStateBlock(DWORD Token);
    virtual HRESULT STDMETHODCALLTYPE CreateStateBlock(D3DSTATEBLOCKTYPE Type, DWORD* pToken);
    virtual HRESULT STDMETHODCALLTYPE SetClipStatus(const D3DCLIPSTATUS9* pClipStatus);
    virtual HRESULT STDMETHODCALLTYPE GetClipStatus(D3DCLIPSTATUS9* pClipStatus);
    virtual HRESULT STDMETHODCALLTYPE GetTexture(DWORD Stage, IUnknown** ppTexture);
    virtual HRESULT STDMETHODCALLTYPE SetTexture(DWORD Stage, IUnknown* pTexture);
    virtual HRESULT STDMETHODCALLTYPE GetTextureStageState(DWORD Stage, D3DTEXTURESTAGESTATETYPE Type, DWORD* pValue);
    virtual HRESULT STDMETHODCALLTYPE SetTextureStageState(DWORD Stage, D3DTEXTURESTAGESTATETYPE Type, DWORD Value);
    virtual HRESULT STDMETHODCALLTYPE ValidateDevice(DWORD* pNumPasses);
    virtual HRESULT STDMETHODCALLTYPE GetInfo(DWORD DevInfoID, void* pDevInfoStruct, DWORD DevInfoStructSize);
    virtual HRESULT STDMETHODCALLTYPE SetPaletteEntries(UINT PaletteNumber, const PALETTEENTRY* pEntries);
    virtual HRESULT STDMETHODCALLTYPE GetPaletteEntries(UINT PaletteNumber, PALETTEENTRY* pEntries);
    virtual HRESULT STDMETHODCALLTYPE SetCurrentTexturePalette(UINT PaletteNumber);
    virtual HRESULT STDMETHODCALLTYPE GetCurrentTexturePalette(UINT* pPaletteNumber);
    virtual HRESULT STDMETHODCALLTYPE DrawPrimitive(D3DPRIMITIVETYPE PrimitiveType, UINT StartVertex, UINT PrimitiveCount);
    virtual HRESULT STDMETHODCALLTYPE DrawIndexedPrimitive(D3DPRIMITIVETYPE PrimitiveType, UINT MinIndex, UINT NumVertices, UINT StartIndex, UINT PriCount);
    virtual HRESULT STDMETHODCALLTYPE DrawPrimitiveUP(D3DPRIMITIVETYPE PrimitiveType, UINT PrimitiveCount, const void* pVertexStreamZeroData, UINT VertexStreamZeroStride);
    virtual HRESULT STDMETHODCALLTYPE DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE PrimitiveType, UINT MinVertexIndex, UINT NumVertexIndices, UINT PrimitiveCount, const void* pIndexData, D3DFORMAT IndexDataFormat, const void* pVertexStreamZeroData, UINT VertexStreamZeroStride);
    virtual HRESULT STDMETHODCALLTYPE ProcessVertices(UINT SrcStartIndex, UINT DestIndex, UINT VertexCount, Direct3DVertexBuffer8* pDestBuffer, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE CreateVertexShader(const DWORD* pDeclaration, const DWORD* pFunction, DWORD* pHandle, DWORD Usage);
    virtual HRESULT STDMETHODCALLTYPE SetVertexShader(DWORD Handle);
    virtual HRESULT STDMETHODCALLTYPE GetVertexShader(DWORD* pHandle);
    virtual HRESULT STDMETHODCALLTYPE DeleteVertexShader(DWORD Handle);
    virtual HRESULT STDMETHODCALLTYPE SetVertexShaderConstant(DWORD Register, const void* pConstantData, DWORD ConstantCount);
    virtual HRESULT STDMETHODCALLTYPE GetVertexShaderConstant(DWORD Register, void* pConstantData, DWORD ConstantCount);
    virtual HRESULT STDMETHODCALLTYPE GetVertexShaderDeclaration(DWORD Handle, void* pData, DWORD* pSizeOfData);
    virtual HRESULT STDMETHODCALLTYPE GetVertexShaderFunction(DWORD Handle, void* pData, DWORD* pSizeOfData);
    virtual HRESULT STDMETHODCALLTYPE SetStreamSource(UINT StreamNumber, Direct3DVertexBuffer8* pStreamData, UINT Stride);
    virtual HRESULT STDMETHODCALLTYPE GetStreamSource(UINT StreamNumber, Direct3DVertexBuffer8** ppStreamData, UINT* pStride);
    virtual HRESULT STDMETHODCALLTYPE SetIndices(Direct3DIndexBuffer8* pIndexData, UINT BaseVertexIndex);
    virtual HRESULT STDMETHODCALLTYPE GetIndices(Direct3DIndexBuffer8** ppIndexData, UINT* pBaseVertexIndex);
    virtual HRESULT STDMETHODCALLTYPE CreatePixelShader(const DWORD* pFunction, DWORD* pHandle);
    virtual HRESULT STDMETHODCALLTYPE SetPixelShader(DWORD Handle);
    virtual HRESULT STDMETHODCALLTYPE GetPixelShader(DWORD* pHandle);
    virtual HRESULT STDMETHODCALLTYPE DeletePixelShader(DWORD Handle);
    virtual HRESULT STDMETHODCALLTYPE SetPixelShaderConstant(DWORD Register, const void* pConstantData, DWORD ConstantCount);
    virtual HRESULT STDMETHODCALLTYPE GetPixelShaderConstant(DWORD Register, void* pConstantData, DWORD ConstantCount);
    virtual HRESULT STDMETHODCALLTYPE GetPixelShaderFunction(DWORD Handle, void* pData, DWORD* pSizeOfData);
    virtual HRESULT STDMETHODCALLTYPE DrawRectPatch(UINT Handle, const float* pNumSegs, const D3DRECTPATCH_INFO* pRectPatchInfo);
    virtual HRESULT STDMETHODCALLTYPE DrawTriPatch(UINT Handle, const float* pNumSegs, const D3DTRIPATCH_INFO* pTriPatchInfo);
    virtual HRESULT STDMETHODCALLTYPE DeletePatch(UINT Handle);

private:
    void ReleaseStateBlocks();
    void ReleaseOwnedResources();

    Direct3D8* const D3D;
    IDirect3DDevice9* const ProxyInterface;
    const BOOL ZBufferDiscarding = FALSE;
    SRWLOCK LifecycleLock = SRWLOCK_INIT;
    LONG RefCount = 1;
    LONG LiveRefCount = 1;
    INT CurrentBaseVertexIndex = 0;
    std::atomic<DWORD> CurrentVertexShaderHandle{ 0 };
    std::atomic<DWORD> CurrentPixelShaderHandle{ 0 };
    BOOL PaletteFlag = FALSE;
    DWORD NextVertexShaderId = 1;
    std::unordered_map<DWORD, VertexShaderInfo*> AllocatedVertexShaders;
    DWORD NextPixelShaderId = 1;
    std::unordered_map<DWORD, IDirect3DPixelShader9*> AllocatedPixelShaders;
    DWORD NextStateBlockId = 1;
    std::unordered_map<DWORD, IDirect3DStateBlock9*> AllocatedStateBlocks;
};

class __declspec(uuid("928C088B-76B9-4C6B-A536-A590853876CD")) Direct3DSwapChain8 : public IUnknown
{
    Direct3DSwapChain8(const Direct3DSwapChain8&) = delete;
    Direct3DSwapChain8& operator=(const Direct3DSwapChain8&) = delete;

public:
    Direct3DSwapChain8(Direct3DDevice8* Device, IDirect3DSwapChain9* ProxyInterface);
    ~Direct3DSwapChain8();

    IDirect3DSwapChain9* GetProxyInterface() const { return ProxyInterface; }
    bool TryAddRef() noexcept
    {
        LONG cur = InterlockedCompareExchange(&RefCount, 0, 0);
        while (cur > 0)
        {
            if (InterlockedCompareExchange(&RefCount, cur + 1, cur) == cur)
            {
                return true;
            }
            cur = InterlockedCompareExchange(&RefCount, 0, 0);
        }
        return false;
    }

    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    virtual ULONG STDMETHODCALLTYPE AddRef() override;
    virtual ULONG STDMETHODCALLTYPE Release() override;

    virtual HRESULT STDMETHODCALLTYPE Present(const RECT* pSourceRect, const RECT* pDestRect, HWND hDestWindowOverride, const RGNDATA* pDirtyRegion);
    virtual HRESULT STDMETHODCALLTYPE GetBackBuffer(UINT BackBuffer, D3DBACKBUFFER_TYPE Type, Direct3DSurface8** ppBackBuffer);

private:
    Direct3DDevice8* const Device;
    IDirect3DSwapChain9* const ProxyInterface;
    LONG RefCount = 1;
};

class __declspec(uuid("E4CDD575-2866-4F01-B12E-7EECE1EC9358")) Direct3DTexture8 : public IUnknown
{
    Direct3DTexture8(const Direct3DTexture8&) = delete;
    Direct3DTexture8& operator=(const Direct3DTexture8&) = delete;

public:
    Direct3DTexture8(Direct3DDevice8* Device, IDirect3DTexture9* ProxyInterface);
    Direct3DTexture8(Direct3DDevice8* Device, IDirect3DTexture9* ProxyInterface, bool SupportsDiscard);
    ~Direct3DTexture8();

    IDirect3DTexture9* GetProxyInterface() const { return ProxyInterface; }
    void MarkUnattached() noexcept { UnattachedRefCount = 1; }

    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    virtual ULONG STDMETHODCALLTYPE AddRef() override;
    virtual ULONG STDMETHODCALLTYPE Release() override;

    virtual HRESULT STDMETHODCALLTYPE GetDevice(Direct3DDevice8** ppDevice);
    virtual HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID refguid, const void* pData, DWORD SizeOfData, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData);
    virtual HRESULT STDMETHODCALLTYPE FreePrivateData(REFGUID refguid);
    virtual DWORD STDMETHODCALLTYPE SetPriority(DWORD PriorityNew);
    virtual DWORD STDMETHODCALLTYPE GetPriority();
    virtual void STDMETHODCALLTYPE PreLoad();
    virtual D3DRESOURCETYPE STDMETHODCALLTYPE GetType();
    virtual DWORD STDMETHODCALLTYPE SetLOD(DWORD LODNew);
    virtual DWORD STDMETHODCALLTYPE GetLOD();
    virtual DWORD STDMETHODCALLTYPE GetLevelCount();
    virtual HRESULT STDMETHODCALLTYPE GetLevelDesc(UINT Level, D3DSURFACE_DESC8* pDesc);
    virtual HRESULT STDMETHODCALLTYPE GetSurfaceLevel(UINT Level, Direct3DSurface8** ppSurfaceLevel);
    virtual HRESULT STDMETHODCALLTYPE LockRect(UINT Level, D3DLOCKED_RECT* pLockedRect, const RECT* pRect, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE UnlockRect(UINT Level);
    virtual HRESULT STDMETHODCALLTYPE AddDirtyRect(const RECT* pDirtyRect);

private:
    Direct3DDevice8* const Device;
    IDirect3DTexture9* const ProxyInterface;
    LONG UnattachedRefCount = 0;
    bool SupportsDiscard = true;
};

class __declspec(uuid("3EE5B968-2ACA-4C34-8BB5-7E0C3D19B750")) Direct3DCubeTexture8 : public IUnknown
{
    Direct3DCubeTexture8(const Direct3DCubeTexture8&) = delete;
    Direct3DCubeTexture8& operator=(const Direct3DCubeTexture8&) = delete;

public:
    Direct3DCubeTexture8(Direct3DDevice8* Device, IDirect3DCubeTexture9* ProxyInterface);
    Direct3DCubeTexture8(Direct3DDevice8* Device, IDirect3DCubeTexture9* ProxyInterface, bool SupportsDiscard);
    ~Direct3DCubeTexture8();

    IDirect3DCubeTexture9* GetProxyInterface() const { return ProxyInterface; }
    void MarkUnattached() noexcept { UnattachedRefCount = 1; }

    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    virtual ULONG STDMETHODCALLTYPE AddRef() override;
    virtual ULONG STDMETHODCALLTYPE Release() override;

    virtual HRESULT STDMETHODCALLTYPE GetDevice(Direct3DDevice8** ppDevice);
    virtual HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID refguid, const void* pData, DWORD SizeOfData, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData);
    virtual HRESULT STDMETHODCALLTYPE FreePrivateData(REFGUID refguid);
    virtual DWORD STDMETHODCALLTYPE SetPriority(DWORD PriorityNew);
    virtual DWORD STDMETHODCALLTYPE GetPriority();
    virtual void STDMETHODCALLTYPE PreLoad();
    virtual D3DRESOURCETYPE STDMETHODCALLTYPE GetType();
    virtual DWORD STDMETHODCALLTYPE SetLOD(DWORD LODNew);
    virtual DWORD STDMETHODCALLTYPE GetLOD();
    virtual DWORD STDMETHODCALLTYPE GetLevelCount();
    virtual HRESULT STDMETHODCALLTYPE GetLevelDesc(UINT Level, D3DSURFACE_DESC8* pDesc);
    virtual HRESULT STDMETHODCALLTYPE GetCubeMapSurface(D3DCUBEMAP_FACES FaceType, UINT Level, Direct3DSurface8** ppCubeMapSurface);
    virtual HRESULT STDMETHODCALLTYPE LockRect(D3DCUBEMAP_FACES FaceType, UINT Level, D3DLOCKED_RECT* pLockedRect, const RECT* pRect, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE UnlockRect(D3DCUBEMAP_FACES FaceType, UINT Level);
    virtual HRESULT STDMETHODCALLTYPE AddDirtyRect(D3DCUBEMAP_FACES FaceType, const RECT* pDirtyRect);

private:
    Direct3DDevice8* const Device;
    IDirect3DCubeTexture9* const ProxyInterface;
    LONG UnattachedRefCount = 0;
    bool SupportsDiscard = true;
};

class __declspec(uuid("4B8AAAFA-140F-42BA-9131-597EAFAA2EAD")) Direct3DVolumeTexture8 : public IUnknown
{
    Direct3DVolumeTexture8(const Direct3DVolumeTexture8&) = delete;
    Direct3DVolumeTexture8& operator=(const Direct3DVolumeTexture8&) = delete;

public:
    Direct3DVolumeTexture8(Direct3DDevice8* Device, IDirect3DVolumeTexture9* ProxyInterface);
    Direct3DVolumeTexture8(Direct3DDevice8* Device, IDirect3DVolumeTexture9* ProxyInterface, bool SupportsDiscard);
    ~Direct3DVolumeTexture8();

    IDirect3DVolumeTexture9* GetProxyInterface() const { return ProxyInterface; }
    void MarkUnattached() noexcept { UnattachedRefCount = 1; }

    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    virtual ULONG STDMETHODCALLTYPE AddRef() override;
    virtual ULONG STDMETHODCALLTYPE Release() override;

    virtual HRESULT STDMETHODCALLTYPE GetDevice(Direct3DDevice8** ppDevice);
    virtual HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID refguid, const void* pData, DWORD SizeOfData, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData);
    virtual HRESULT STDMETHODCALLTYPE FreePrivateData(REFGUID refguid);
    virtual DWORD STDMETHODCALLTYPE SetPriority(DWORD PriorityNew);
    virtual DWORD STDMETHODCALLTYPE GetPriority();
    virtual void STDMETHODCALLTYPE PreLoad();
    virtual D3DRESOURCETYPE STDMETHODCALLTYPE GetType();
    virtual DWORD STDMETHODCALLTYPE SetLOD(DWORD LODNew);
    virtual DWORD STDMETHODCALLTYPE GetLOD();
    virtual DWORD STDMETHODCALLTYPE GetLevelCount();
    virtual HRESULT STDMETHODCALLTYPE GetLevelDesc(UINT Level, D3DVOLUME_DESC8* pDesc);
    virtual HRESULT STDMETHODCALLTYPE GetVolumeLevel(UINT Level, Direct3DVolume8** ppVolumeLevel);
    virtual HRESULT STDMETHODCALLTYPE LockBox(UINT Level, D3DLOCKED_BOX* pLockedVolume, const D3DBOX* pBox, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE UnlockBox(UINT Level);
    virtual HRESULT STDMETHODCALLTYPE AddDirtyBox(const D3DBOX* pDirtyBox);

private:
    Direct3DDevice8* const Device;
    IDirect3DVolumeTexture9* const ProxyInterface;
    LONG UnattachedRefCount = 0;
    bool SupportsDiscard = true;
};

class __declspec(uuid("B96EEBCA-B326-4EA5-882F-2FF5BAE021DD")) Direct3DSurface8 : public IUnknown
{
    Direct3DSurface8(const Direct3DSurface8&) = delete;
    Direct3DSurface8& operator=(const Direct3DSurface8&) = delete;

public:
    Direct3DSurface8(Direct3DDevice8* Device, IDirect3DSurface9* ProxyInterface);
    Direct3DSurface8(Direct3DDevice8* Device, IDirect3DSurface9* ProxyInterface, bool SupportsDiscard);
    ~Direct3DSurface8();

    IDirect3DSurface9* GetProxyInterface() const { return ProxyInterface; }
    void MarkUnattached() noexcept { UnattachedRefCount = 1; }

    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    virtual ULONG STDMETHODCALLTYPE AddRef() override;
    virtual ULONG STDMETHODCALLTYPE Release() override;

    virtual HRESULT STDMETHODCALLTYPE GetDevice(Direct3DDevice8** ppDevice);
    virtual HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID refguid, const void* pData, DWORD SizeOfData, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData);
    virtual HRESULT STDMETHODCALLTYPE FreePrivateData(REFGUID refguid);
    virtual HRESULT STDMETHODCALLTYPE GetContainer(REFIID riid, void** ppContainer);
    virtual HRESULT STDMETHODCALLTYPE GetDesc(D3DSURFACE_DESC8* pDesc);
    virtual HRESULT STDMETHODCALLTYPE LockRect(D3DLOCKED_RECT* pLockedRect, const RECT* pRect, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE UnlockRect();

private:
    Direct3DDevice8* const Device;
    IDirect3DSurface9* const ProxyInterface;
    LONG UnattachedRefCount = 0;
    bool SupportsDiscard = true;
};

class __declspec(uuid("BD7349F5-14F1-42E4-9C79-972380DB40C0")) Direct3DVolume8 : public IUnknown
{
    Direct3DVolume8(const Direct3DVolume8&) = delete;
    Direct3DVolume8& operator=(const Direct3DVolume8&) = delete;

public:
    Direct3DVolume8(Direct3DDevice8* Device, IDirect3DVolume9* ProxyInterface);
    ~Direct3DVolume8();

    IDirect3DVolume9* GetProxyInterface() const { return ProxyInterface; }
    void MarkUnattached() noexcept { UnattachedRefCount = 1; }

    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    virtual ULONG STDMETHODCALLTYPE AddRef() override;
    virtual ULONG STDMETHODCALLTYPE Release() override;

    virtual HRESULT STDMETHODCALLTYPE GetDevice(Direct3DDevice8** ppDevice);
    virtual HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID refguid, const void* pData, DWORD SizeOfData, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData);
    virtual HRESULT STDMETHODCALLTYPE FreePrivateData(REFGUID refguid);
    virtual HRESULT STDMETHODCALLTYPE GetContainer(REFIID riid, void** ppContainer);
    virtual HRESULT STDMETHODCALLTYPE GetDesc(D3DVOLUME_DESC8* pDesc);
    virtual HRESULT STDMETHODCALLTYPE LockBox(D3DLOCKED_BOX* pLockedVolume, const D3DBOX* pBox, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE UnlockBox();

private:
    Direct3DDevice8* const Device;
    IDirect3DVolume9* const ProxyInterface;
    LONG UnattachedRefCount = 0;
    bool SupportsDiscard = true;
};

class __declspec(uuid("8AEEEAC7-05F9-44D4-B591-000B0DF1CB95")) Direct3DVertexBuffer8 : public IUnknown
{
    Direct3DVertexBuffer8(const Direct3DVertexBuffer8&) = delete;
    Direct3DVertexBuffer8& operator=(const Direct3DVertexBuffer8&) = delete;

public:
    Direct3DVertexBuffer8(Direct3DDevice8* Device, IDirect3DVertexBuffer9* ProxyInterface);
    Direct3DVertexBuffer8(Direct3DDevice8* Device, IDirect3DVertexBuffer9* ProxyInterface, bool SupportsDiscard);
    ~Direct3DVertexBuffer8();

    IDirect3DVertexBuffer9* GetProxyInterface() const { return ProxyInterface; }
    void MarkUnattached() noexcept { UnattachedRefCount = 1; }

    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    virtual ULONG STDMETHODCALLTYPE AddRef() override;
    virtual ULONG STDMETHODCALLTYPE Release() override;

    virtual HRESULT STDMETHODCALLTYPE GetDevice(Direct3DDevice8** ppDevice);
    virtual HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID refguid, const void* pData, DWORD SizeOfData, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData);
    virtual HRESULT STDMETHODCALLTYPE FreePrivateData(REFGUID refguid);
    virtual DWORD STDMETHODCALLTYPE SetPriority(DWORD PriorityNew);
    virtual DWORD STDMETHODCALLTYPE GetPriority();
    virtual void STDMETHODCALLTYPE PreLoad();
    virtual D3DRESOURCETYPE STDMETHODCALLTYPE GetType();
    virtual HRESULT STDMETHODCALLTYPE Lock(UINT OffsetToLock, UINT SizeToLock, BYTE** ppbData, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE Unlock();
    virtual HRESULT STDMETHODCALLTYPE GetDesc(D3DVERTEXBUFFER_DESC* pDesc);

private:
    Direct3DDevice8* const Device;
    IDirect3DVertexBuffer9* const ProxyInterface;
    LONG UnattachedRefCount = 0;
    bool SupportsDiscard = false;
};

class __declspec(uuid("0E689C9A-053D-44A0-9D92-DB0E3D750F86")) Direct3DIndexBuffer8 : public IUnknown
{
    Direct3DIndexBuffer8(const Direct3DIndexBuffer8&) = delete;
    Direct3DIndexBuffer8& operator=(const Direct3DIndexBuffer8&) = delete;

public:
    Direct3DIndexBuffer8(Direct3DDevice8* Device, IDirect3DIndexBuffer9* ProxyInterface);
    Direct3DIndexBuffer8(Direct3DDevice8* Device, IDirect3DIndexBuffer9* ProxyInterface, bool SupportsDiscard);
    ~Direct3DIndexBuffer8();

    IDirect3DIndexBuffer9* GetProxyInterface() const { return ProxyInterface; }
    void MarkUnattached() noexcept { UnattachedRefCount = 1; }

    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    virtual ULONG STDMETHODCALLTYPE AddRef() override;
    virtual ULONG STDMETHODCALLTYPE Release() override;

    virtual HRESULT STDMETHODCALLTYPE GetDevice(Direct3DDevice8** ppDevice);
    virtual HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID refguid, const void* pData, DWORD SizeOfData, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData);
    virtual HRESULT STDMETHODCALLTYPE FreePrivateData(REFGUID refguid);
    virtual DWORD STDMETHODCALLTYPE SetPriority(DWORD PriorityNew);
    virtual DWORD STDMETHODCALLTYPE GetPriority();
    virtual void STDMETHODCALLTYPE PreLoad();
    virtual D3DRESOURCETYPE STDMETHODCALLTYPE GetType();
    virtual HRESULT STDMETHODCALLTYPE Lock(UINT OffsetToLock, UINT SizeToLock, BYTE** ppbData, DWORD Flags);
    virtual HRESULT STDMETHODCALLTYPE Unlock();
    virtual HRESULT STDMETHODCALLTYPE GetDesc(D3DINDEXBUFFER_DESC* pDesc);

private:
    Direct3DDevice8* const Device;
    IDirect3DIndexBuffer9* const ProxyInterface;
    LONG UnattachedRefCount = 0;
    bool SupportsDiscard = false;
};

extern "C" Direct3D8* WINAPI Direct3DCreate8(UINT SDKVersion);
