#include "../../dllloader/dllloader/AssistSourceSpriteAssets.cpp"
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
using Open=DWORD(__cdecl*)(const wchar_t*,DWORD,HANDLE*);
using Close=DWORD(__cdecl*)(HANDLE);
using Read=DWORD(__cdecl*)(HANDLE,const char*,DWORD,void*,DWORD,DWORD*);
Open openMpq=nullptr;Close closeMpq=nullptr;Read readMpq=nullptr;
DWORD thread=17;bool failMount=false,failClose=false;unsigned mounts=0,closes=0;
DWORD WINAPI ThreadFixture(){return thread;}
bool MountFixture(const std::wstring& path,HANDLE* archive){
    ++mounts;if(failMount)return false;
    return ResourceArchive::Inspect(path).kind==ResourceArchive::Kind::Archive&&openMpq(path.c_str(),0x100,archive)==0;
}
bool CloseFixture(HANDLE archive){++closes;return !failClose&&closeMpq(archive)==0;}
}
int main(){
    using namespace WfeSourceSpriteAssets;int failures=0;
    auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    wchar_t modulePath[32768]{};
    const auto length=GetFullPathNameW(L"../../map-native/Win32/Release/MapArchiveNative.dll",_countof(modulePath),modulePath,nullptr);
    const auto module=length&&length<_countof(modulePath)?LoadLibraryExW(modulePath,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS):nullptr;
    check(module!=nullptr,"sprite assets use only the first-party archive parser without loading Game or WFE code");if(!module)return 1;
    openMpq=reinterpret_cast<Open>(GetProcAddress(module,"MpqOpen"));closeMpq=reinterpret_cast<Close>(GetProcAddress(module,"MpqClose"));readMpq=reinterpret_cast<Read>(GetProcAddress(module,"MpqRead"));
    if(!openMpq||!closeMpq||!readMpq)return 1;
    g_host={MountFixture,CloseFixture,ThreadFixture};
    wchar_t temp[32768]{};GetTempPathW(_countof(temp),temp);
    const auto root=std::filesystem::path(temp)/(L"WC3-SpriteAssets-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    check(std::filesystem::create_directory(root),"sprite asset tests create an isolated game folder");
    const auto self=GetModuleHandleW(nullptr);
    check(Prepare(self,L"")&&!Ready()&&mounts==0,"empty sprite asset directories fail before creating a cache");
    check(Prepare(GetModuleHandleW(L"kernel32.dll"),root.wstring())&&!Ready()&&mounts==0,
        "missing embedded sprite resources fail before creating or mounting a cache");
    check(!Prepare(self,root.wstring())&&Ready()&&mounts==1,"embedded duration resources mount through real MPQ validation and parsing");
    const auto path=g_path;
    check(path.find(L"\\war3launch\\cache\\source-ui-")!=std::wstring::npos,"model cache stays in the selected game directory");
    for(const auto& entry: {std::pair<const char*,DWORD>{DurationModel,5240},{"WFEModels\\DurationUI\\Texture.blp",3910},
        {CooldownModel,5260},{"WFEModels\\CooldownUI\\Texture.blp",3910},{"WFEModels\\CooldownUI\\Glow.blp",23025}}){
        std::vector<BYTE> buffer(entry.second);DWORD read=0;
        check(readMpq(g_archive,entry.first,0,buffer.data(),entry.second,&read)==0&&read==entry.second&&
            std::memcmp(buffer.data(),std::string(entry.first).find(".mdx")!=std::string::npos?"MDLX":"BLP1",4)==0,"embedded archive provides the original duration and cooldown models with all required textures");
    }
    check(!Prepare(self,root.wstring())&&mounts==1,"repeated sprite preparation reuses the existing native mount");
    auto writer=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    check(writer==INVALID_HANDLE_VALUE,"mounted sprite resources cannot be overwritten while native models use them");if(writer!=INVALID_HANDLE_VALUE)CloseHandle(writer);
    thread=18;check(Prepare(self,root.wstring())&&!Clear()&&!Ready(),"foreign threads cannot reuse or release native sprite resources");thread=17;
    failClose=true;check(!Clear()&&Ready()&&g_file!=INVALID_HANDLE_VALUE,"failed native close keeps the sprite mount and file lock for retry");failClose=false;
    check(Clear()&&!Ready()&&g_file==INVALID_HANDLE_VALUE,"successful sprite cleanup releases the native archive before its file lock");
    failMount=true;check(Prepare(self,root.wstring())&&!Ready()&&g_file==INVALID_HANDLE_VALUE,"failed sprite mounting releases the cache file lock");failMount=false;
    check(!Prepare(self,root.wstring())&&Ready(),"verified sprite cache is reusable after a transient mount failure");check(Clear(),"reused sprite cache closes cleanly");
    wchar_t stormPath[32768]{};
    const auto stormLength=GetFullPathNameW(L"../native/Storm.dll",_countof(stormPath),stormPath,nullptr);
    const auto storm=stormLength&&stormLength<_countof(stormPath)?LoadLibraryExW(stormPath,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS):nullptr;
    check(storm!=nullptr,"first-party Storm ordinal fixture loads without any original Storm or game binary");
    if(storm){
        g_host={};
        check(!Prepare(self,root.wstring())&&Ready(),"production sprite mount resolves the original Storm ordinal ABI and opens real embedded MPQ resources");
        const auto priority=reinterpret_cast<DWORD(__cdecl*)()>(GetProcAddress(storm,"LastPriority"));
        const auto initialized=reinterpret_cast<LONG(__cdecl*)()>(GetProcAddress(storm,"InitializeCount"));
        check(priority&&priority()==15&&initialized&&initialized()==0,"sprite archive registration uses the intended priority without invoking legacy plugin initialization");
        check(Clear(),"production sprite cleanup resolves the original native archive-close ordinal");
        g_host={MountFixture,CloseFixture,ThreadFixture};FreeLibrary(storm);
    }
    {std::ofstream corrupt(std::filesystem::path(path),std::ios::binary|std::ios::trunc);corrupt<<"other data";}
    const auto before=mounts;
    check(Prepare(self,root.wstring())&&!Ready()&&mounts==before,"cache content mismatches fail before native archive loading");
    check(std::filesystem::file_size(path)==10,"mismatched cache files remain unchanged");
    // Remove only files explicitly created in this disposable fixture, then its
    // now-empty directories. No recursive deletion or caller data traversal.
    std::filesystem::remove(path);std::filesystem::remove(root/L"war3launch"/L"cache");std::filesystem::remove(root/L"war3launch");
    std::filesystem::remove(root);FreeLibrary(module);return failures?1:0;
}
