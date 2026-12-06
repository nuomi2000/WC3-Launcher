/************************************************************
 * StormOffsets.h
 *
 * 宣告 Storm.dll 全域變數偏移量與存取巨集（實際偏移於執行期解析）。
 ************************************************************/
#pragma once
#include "pch.h"
#include <cstddef>

// Storm.dll 基底位址
extern uintptr_t gStormDllBase;

// Storm.dll 全域變數偏移量
extern uintptr_t OFFSET_g_MemorySystemInitialized;
extern uintptr_t OFFSET_g_ErrorHandlingEnabled;
extern uintptr_t OFFSET_dword_15056F74;
extern uintptr_t OFFSET_dword_1505536C;
extern uintptr_t OFFSET_dword_15056F70;
extern uintptr_t OFFSET_dword_15055368;
extern uintptr_t OFFSET_g_TotalAllocatedMemory;
extern uintptr_t OFFSET_dword_15057728;

extern uintptr_t OFFSET_g_DebugHeapPtr;
extern uintptr_t OFFSET_g_HeapActiveFlag;
extern uintptr_t OFFSET_g_HeapCriticalSections;

// Storm_g_HeapTable 偏移量
extern uintptr_t OFFSET_g_HeapTable;

// 對應 Storm.dll 內部的全域變數
#define Storm_g_MemorySystemInitialized  (*(bool*)      (gStormDllBase + OFFSET_g_MemorySystemInitialized))
#define Storm_g_ErrorHandlingEnabled     (*(bool*)      (gStormDllBase + OFFSET_g_ErrorHandlingEnabled))
#define Storm_ForceAllocSizeToFour        (*(uint32_t*)  (gStormDllBase + OFFSET_dword_15056F74))
#define Storm_ExtraAlignPadding           (*(uint32_t*)  (gStormDllBase + OFFSET_dword_1505536C))
#define Storm_dword_15056F70            (*(uint32_t*)  (gStormDllBase + OFFSET_dword_15056F70))
#define Storm_dword_15055368            (*(uint32_t*)  (gStormDllBase + OFFSET_dword_15055368))
#define Storm_g_TotalAllocatedMemory    (*(size_t*)    (gStormDllBase + OFFSET_g_TotalAllocatedMemory))
#define Storm_dword_15057728            (*(int*)       (gStormDllBase + OFFSET_dword_15057728))

#define Storm_g_DebugHeapPtr            (*(int*)       (gStormDllBase + OFFSET_g_DebugHeapPtr))
inline int& Storm_g_HeapActiveFlag(int index)
{
    return *(int*)((gStormDllBase + OFFSET_g_HeapActiveFlag) + index * sizeof(int));
}

// 存取 CriticalSection 陣列
#include <windows.h>
inline LPCRITICAL_SECTION Storm_g_HeapCriticalSectionPtr(uint8_t index)
{
    constexpr size_t CRITICAL_SECTION_SIZE = 24; // CRITICAL_SECTION 結構大小
    constexpr int MAX_CRITICAL_SECTIONS = 256;   // 最多支援 256 個臨界區

    if (index >= MAX_CRITICAL_SECTIONS)
    {
        char message[128];
        _snprintf_s(message, sizeof(message), _TRUNCATE,
            "StormOffsets: invalid heap index after truncation: %u\n", index);
        OutputDebugStringA(message);
        return nullptr;
    }

    // 計算臨界區位址
    uintptr_t baseAddress = gStormDllBase + OFFSET_g_HeapCriticalSections;
    uintptr_t sectionAddress = baseAddress + index * CRITICAL_SECTION_SIZE;

    return reinterpret_cast<LPCRITICAL_SECTION>(sectionAddress);
}

// Storm_g_HeapTable 巨集定義
#define Storm_g_HeapTable (*(DWORD***)(gStormDllBase + OFFSET_g_HeapTable))

bool InitializeStormOffsets();
uintptr_t GetStormDllBase();
bool IsStormOffsetsInitialized();
