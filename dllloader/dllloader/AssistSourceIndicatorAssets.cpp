#include "AssistSourceIndicatorAssets.h"
#include "ResourceArchive.h"
#ifdef EMBED_JAPI_RUNTIME
#include "JapiEmbeddedRuntime.h"
#endif
#include <wincrypt.h>
#include <vector>
#include <cstring>
#pragma comment(lib,"Advapi32.lib")

namespace WfeSourceIndicatorAssets {
namespace {constexpr WORD ResourceId=5111;constexpr DWORD MaximumArchiveBytes=262144;constexpr wchar_t CachePrefix[]=L"source-indicator-";}
#include "AssistSourceAssetArchive.inl"
}
