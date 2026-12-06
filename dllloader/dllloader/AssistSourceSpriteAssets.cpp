#include "AssistSourceSpriteAssets.h"
#include "ResourceArchive.h"
#ifdef EMBED_JAPI_RUNTIME
#include "JapiEmbeddedRuntime.h"
#endif
#include <wincrypt.h>
#include <vector>
#include <cstring>
#pragma comment(lib,"Advapi32.lib")

namespace WfeSourceSpriteAssets {
namespace {constexpr WORD ResourceId=5110;constexpr DWORD MaximumArchiveBytes=65536;constexpr wchar_t CachePrefix[]=L"source-ui-";}
#include "AssistSourceAssetArchive.inl"
}
