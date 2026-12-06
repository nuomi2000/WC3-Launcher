#include "../../dllloader/dllloader/AssistSourceIndicatorAssets.cpp"
#include "../../dllloader/dllloader/AssistSourceSpriteAssets.cpp"
#include <filesystem>
#include <fstream>
#include <iostream>
namespace Fixture {
using Open=DWORD(__cdecl*)(const wchar_t*,DWORD,HANDLE*);
using Close=DWORD(__cdecl*)(HANDLE);
using Read=DWORD(__cdecl*)(HANDLE,const char*,DWORD,void*,DWORD,DWORD*);
Open openMpq=nullptr;Close closeMpq=nullptr;Read readMpq=nullptr;
DWORD thread=17;bool failMount=false,failClose=false;unsigned mounts=0;
DWORD WINAPI Thread(){return thread;}
bool Mount(const std::wstring& path,HANDLE* archive){++mounts;return !failMount&&ResourceArchive::Inspect(path).kind==ResourceArchive::Kind::Archive&&openMpq(path.c_str(),0x100,archive)==0;}
bool CloseFixture(HANDLE archive){return !failClose&&closeMpq(archive)==0;}
}
int main(){
    using namespace WfeSourceIndicatorAssets;using namespace Fixture;int failures=0;
    auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    wchar_t pathBuffer[32768]{};GetFullPathNameW(L"../../map-native/Win32/Release/MapArchiveNative.dll",_countof(pathBuffer),pathBuffer,nullptr);
    const auto module=LoadLibraryExW(pathBuffer,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    check(module!=nullptr,"circle resource validation loads only the first-party MPQ parser without original Game or WFE code");if(!module)return 1;
    openMpq=reinterpret_cast<Open>(GetProcAddress(module,"MpqOpen"));closeMpq=reinterpret_cast<Close>(GetProcAddress(module,"MpqClose"));readMpq=reinterpret_cast<Read>(GetProcAddress(module,"MpqRead"));if(!openMpq||!closeMpq||!readMpq)return 1;
    g_host={Mount,CloseFixture,Thread};WfeSourceSpriteAssets::g_host={Mount,CloseFixture,Thread};
    wchar_t temp[32768]{};GetTempPathW(_countof(temp),temp);const auto root=std::filesystem::path(temp)/(L"WC3-CircleAssets-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    check(std::filesystem::create_directory(root),"circle asset fixture creates an isolated game folder");const auto self=GetModuleHandleW(nullptr);
    check(Prepare(self,L"")&&!Ready()&&!mounts,"empty circle resource directory performs no cache creation or archive mount");
    check(Prepare(GetModuleHandleW(L"kernel32.dll"),root.wstring())&&!Ready()&&!mounts,"missing embedded circle resource rejects preparation before touching the native archive API");
    check(!Prepare(self,root.wstring())&&Ready()&&mounts==1,"original circle texture mounts from its independent bounded embedded archive");
    const auto circlePath=g_path;
    check(circlePath.find(L"\\war3launch\\cache\\source-indicator-")!=std::wstring::npos&&std::filesystem::file_size(circlePath)==115255,"circle cache is bounded and stored under the selected game rather than the launcher directory");
    std::vector<BYTE> bytes(700230);DWORD read=0;
    check(readMpq(g_archive,CircleTexture,0,bytes.data(),static_cast<DWORD>(bytes.size()),&read)==0&&read==bytes.size()&&
        std::memcmp(bytes.data(),"BLP1",4)==0&&Hash(bytes.data(),read)==L"ee2097931cc8de5c25e087ec61291464d8e28c968d23936cff80fa3c079a05ed",
        "embedded circle resource preserves every byte of the original 512 by 512 eight-bit-alpha BLP and all mip levels");
    check(!Prepare(self,root.wstring())&&mounts==1,"repeated circle preparation retains one native mount");
    const auto writer=CreateFileW(circlePath.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    check(writer==INVALID_HANDLE_VALUE,"native circle textures keep the archive read-locked against replacement");if(writer!=INVALID_HANDLE_VALUE)CloseHandle(writer);
    thread=18;check(!Ready()&&Prepare(self,root.wstring())&&!Clear(),"foreign threads cannot borrow or close a mounted circle archive");thread=17;
    failClose=true;check(!Clear()&&Ready()&&g_file!=INVALID_HANDLE_VALUE,"failed circle archive close retains its native handle and file lock");failClose=false;
    check(Clear()&&!Ready()&&g_file==INVALID_HANDLE_VALUE,"circle cleanup closes the native archive before releasing its read lock");
    failMount=true;check(Prepare(self,root.wstring())&&!Ready()&&g_file==INVALID_HANDLE_VALUE,"failed circle archive mount releases its file lock for an explicit retry");failMount=false;
    check(!Prepare(self,root.wstring())&&Ready(),"verified circle archive can be reused after a transient mount failure");
    check(!WfeSourceSpriteAssets::Prepare(self,root.wstring())&&WfeSourceSpriteAssets::Ready()&&Ready()&&g_archive!=WfeSourceSpriteAssets::g_archive,
        "circle and original status cooldown archives keep independent native mount state");
    const auto spritePath=WfeSourceSpriteAssets::g_path;
    check(spritePath!=circlePath&&WfeSourceSpriteAssets::Clear()&&Ready(),"closing status artwork does not release or overwrite the independent circle archive");
    check(Clear()&&!Ready(),"independent circle archive closes after its own use ends");
    GetFullPathNameW(L"../native/Storm.dll",_countof(pathBuffer),pathBuffer,nullptr);
    const auto storm=LoadLibraryExW(pathBuffer,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    check(storm!=nullptr,"circle native ABI fixture uses the first-party Storm implementation");
    if(storm){g_host={};check(!Prepare(self,root.wstring())&&Ready(),"production circle mount resolves native Storm ordinals and validates the actual resource archive");
        const auto priority=reinterpret_cast<DWORD(__cdecl*)()>(GetProcAddress(storm,"LastPriority"));const auto initialized=reinterpret_cast<LONG(__cdecl*)()>(GetProcAddress(storm,"InitializeCount"));
        check(priority&&priority()==15&&initialized&&initialized()==0,"circle archive mounts with priority fifteen without initializing any legacy plugin");
        check(Clear(),"production circle cleanup uses the original archive-close ordinal ABI");g_host={Mount,CloseFixture,Thread};FreeLibrary(storm);}
    {std::ofstream file(std::filesystem::path(circlePath),std::ios::binary|std::ios::trunc);file<<"other data";}
    const auto beforeMount=mounts;
    check(Prepare(self,root.wstring())&&!Ready()&&mounts==beforeMount&&std::filesystem::file_size(circlePath)==10,"corrupt circle cache is preserved and rejected before any native mount");
    std::filesystem::remove(circlePath);std::filesystem::remove(spritePath);
    std::filesystem::remove(root/L"war3launch"/L"cache");std::filesystem::remove(root/L"war3launch");std::filesystem::remove(root);FreeLibrary(module);
    return failures?1:0;
}
