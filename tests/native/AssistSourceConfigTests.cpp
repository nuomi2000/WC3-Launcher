#include "../../dllloader/dllloader/AssistSourceConfig.h"
#include <atomic>
#include <iostream>
#include <thread>
#include <vector>

int main(){
    namespace C=WfeSourceConfig;int failures=0;
    auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    wchar_t temporary[32768]{};const DWORD length=GetTempPathW(_countof(temporary),temporary);if(!length||length>=_countof(temporary))return 1;
    const std::wstring root=std::wstring(temporary,length)+L"WFE-config-設定-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    if(!CreateDirectoryW(root.c_str(),nullptr))return 1;
    const auto path=root+L"\\設定-\U0001F327.json";
    auto write=[](const std::wstring& path,const std::string& text){
        HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE)return false;
        DWORD count=0;const bool ok=WriteFile(file,text.data(),static_cast<DWORD>(text.size()),&count,nullptr)&&count==text.size();CloseHandle(file);return ok;
    };
    check(!GetModuleHandleW(L"Game.dll")&&!GetModuleHandleW(L"WFEDll.dll"),"snapshot reading needs neither an original game nor WFE module");
    auto missing=C::Read(path);check(!missing&&missing.failure==C::Failure::Open&&missing.systemError==ERROR_FILE_NOT_FOUND&&!missing.error.empty(),"missing files return an owned error result without a candidate");
    const std::string valid=u8R"({"Name":"玩家","Cheat":false,"Wfe":{"AutoCast":false,"FastMenu":false,"LegacyConfig":true,"DamageTextSize":15,"QuickChat":false,"QuickChatBindings":[{"Key":"Ctrl+F12","Message":"  文字 ; # = 訊息  "}]},"Other":{"value":23}})";
    if(!write(path,valid))return 1;
    auto first=C::Read(path);
    check(first&&first.failure==C::Failure::None&&first.error.empty()&&!first.snapshot->settings.AutoCast&&!first.snapshot->settings.FastMenu&&first.snapshot->settings.LegacyConfig&&first.snapshot->settings.DamageTextSize==15,"one validated snapshot preserves explicit opt-outs and numeric WFE values");
    check(first&&first.snapshot->document.at("Name")==u8"玩家"&&first.snapshot->document.at("Other").at("value")==23&&!first.snapshot->document.at("Cheat").get<bool>(),"the same snapshot retains other loader fields without applying or coercing them");
    check(first&&first.snapshot->settings.QuickChatBindings&&first.snapshot->settings.QuickChatBindings->front().Message==u8"  文字 ; # = 訊息  ","UTF-8 filenames and literal message text survive the native read");
    if(!write(path,"\xEF\xBB\xBF"+valid))return 1;
    auto bom=C::Read(path);check(bom&&bom.snapshot->document==first.snapshot->document,"UTF-8 BOM documents keep the same complete settings");
    if(!write(path,"{\"Name\":\"legacy\"}"))return 1;
    auto legacy=C::Read(path);check(legacy&&legacy.snapshot->settings.Profile()==WfeSettings{}.Profile(),"old loader documents without Wfe preserve startup default semantics");
    if(!write(path,"{\"Wfe\":{\"FastMenu\":true,\"AutoCast\":true}}"))return 1;
    auto second=C::Read(path);
    check(second&&second.snapshot->settings.FastMenu&&first&&!first.snapshot->settings.FastMenu&&first.snapshot->document.at("Other").at("value")==23,"earlier results own their JSON and strings independently of later file contents");
    for(const auto& text:std::vector<std::string>{"","{","[]","null","5",std::string("{\"Wfe\":\"",8)+char(0xFF)+"\"}"}){
        write(path,text);auto bad=C::Read(path);check(!bad&&!bad.snapshot&&!bad.error.empty(),"empty malformed invalid-UTF8 and non-object documents never return a candidate");
    }
    for(const auto& text:std::vector<std::string>{R"({"Wfe":null})",R"({"Wfe":[]})",R"({"Wfe":{"AutoCast":"no"}})",R"({"Wfe":{"LegacyConfig":1}})",R"({"Wfe":{"DamageTextSize":1000}})",R"({"Wfe":{"CommandBindings":[]}})",R"({"Wfe":{"QuickChatBindings":null}})"}){
        write(path,text);auto bad=C::Read(path);check(!bad&&bad.failure==C::Failure::Settings&&!bad.error.empty(),"invalid typed WFE settings fail as a whole instead of publishing partial values");
    }
    write(path,std::string(C::MaximumBytes-2,' ')+"{}");auto boundary=C::Read(path);
    check(boundary&&boundary.snapshot->document.is_object(),"a complete document exactly at the byte budget is accepted");
    write(path,std::string(C::MaximumBytes-1,' ')+"{}");auto oversized=C::Read(path);
    check(!oversized&&oversized.failure==C::Failure::Read,"a file beyond the byte budget is rejected before allocating a larger document");
    auto nested=[](unsigned n){return std::string("{\"unused\":")+std::string(n,'[')+"0"+std::string(n,']')+"}";};
    write(path,nested(63));check(bool(C::Read(path)),"64 nested containers including the root retain the documented depth budget");
    write(path,nested(64));auto deep=C::Read(path);check(!deep&&deep.failure==C::Failure::Format,"the first container beyond the depth budget is rejected");
    write(path,valid);HANDLE editor=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    check(editor!=INVALID_HANDLE_VALUE,"first-party writer fixture opens an in-place edit handle");
    auto busy=C::Read(path);check(!busy&&busy.failure==C::Failure::Open&&busy.systemError==ERROR_SHARING_VIOLATION,"an active in-place writer cannot yield a mixed configuration snapshot");
    if(editor!=INVALID_HANDLE_VALUE)CloseHandle(editor);
    HANDLE exclusive=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);
    check(exclusive!=INVALID_HANDLE_VALUE,"every successful and rejected read releases its file handle");if(exclusive!=INVALID_HANDLE_VALUE)CloseHandle(exclusive);
    const std::string a="{\"Wfe\":{\"FastMenu\":false,\"AutoCast\":false},\"padding\":\""+std::string(131072,'a')+"\"}";
    const std::string b="{\"Wfe\":{\"FastMenu\":true,\"AutoCast\":true},\"padding\":\""+std::string(131072,'b')+"\"}";
    write(path,a);std::atomic<bool> done{false};std::atomic<unsigned> writeErrors{0};DWORD writerError=0;unsigned writerStage=0,writerIndex=0;
    std::thread writer([&]{for(unsigned i=0;i<64;++i){
        const auto swap=root+L"\\swap-"+std::to_wstring(i)+L".json",backup=root+L"\\backup-"+std::to_wstring(i)+L".json";
        writerIndex=i;
        if(!write(swap,(i&1)?a:b)){writerStage=1;writerError=GetLastError();++writeErrors;break;}
        if(!ReplaceFileW(path.c_str(),swap.c_str(),backup.c_str(),0,nullptr,nullptr)){writerStage=2;writerError=GetLastError();++writeErrors;break;}
    }done=true;});
    bool consistent=true;unsigned observed=0,attempts=0,mixed=0,readErrors=0;DWORD firstError=0;
    do{
        ++attempts;
        auto current=C::Read(path);
        if(!current){
            // A continuous series of Windows replacements may exhaust the
            // finite open budget. That must be an explicit, candidate-free
            // error, never malformed JSON or partial/default settings.
            consistent=consistent&&!current.snapshot&&current.failure==C::Failure::Open&&
                (current.systemError==ERROR_FILE_NOT_FOUND||current.systemError==ERROR_SHARING_VIOLATION||current.systemError==ERROR_ACCESS_DENIED);
            ++readErrors;if(!firstError)firstError=current.systemError;continue;
        }
        const bool flag=current.snapshot->settings.FastMenu;const std::string pad=current.snapshot->document.at("padding").get<std::string>();
        const bool equal=flag==current.snapshot->settings.AutoCast&&pad==std::string(131072,flag?'b':'a');mixed+=!equal;consistent=consistent&&equal;++observed;
    }while((!done||observed<128)&&attempts<4096);
    writer.join();if(!consistent||writeErrors)std::cerr<<"Atomic replacement: reads="<<observed<<" failures="<<readErrors<<" first_error="<<firstError<<" mixed="<<mixed<<" writes_failed="<<writeErrors<<" writer_error="<<writerError<<" writer_stage="<<writerStage<<" writer_index="<<writerIndex<<'\n';
    check(consistent&&!writeErrors&&observed>=128,"concurrent replacements yield complete snapshots or explicit bounded open errors without partial candidates");
    auto final=C::Read(path);check(final&&!final.snapshot->settings.FastMenu&&!final.snapshot->settings.AutoCast&&final.snapshot->document.at("padding")==std::string(131072,'a'),"after concurrent saving ends new reads receive the complete final replacement");
    bool backups=true;for(unsigned i=0;i<64;++i){
        auto prior=C::Read(root+L"\\backup-"+std::to_wstring(i)+L".json");
        backups=backups&&prior&&prior.snapshot->settings.FastMenu==bool(i&1)&&prior.snapshot->document.at("padding")==std::string(131072,(i&1)?'b':'a');
    }
    check(backups,"all concurrent replacements retain the complete previous snapshot as a recoverable backup");
    bool cycles=true;for(unsigned i=0;i<128;++i){write(path,(i&1)?valid:"{bad");auto current=C::Read(path);cycles=cycles&&(bool(current)==bool(i&1));}
    check(cycles,"128 alternating valid and rejected reads keep error and candidate state independent");
    check(first&&first.snapshot->settings.LegacyConfig&&!GetModuleHandleW(L"Game.dll")&&!GetModuleHandleW(L"WFEDll.dll"),"native file and schema validation never initializes gameplay or mutates prior snapshots");
    DeleteFileW(path.c_str());for(unsigned i=0;i<64;++i){DeleteFileW((root+L"\\swap-"+std::to_wstring(i)+L".json").c_str());DeleteFileW((root+L"\\backup-"+std::to_wstring(i)+L".json").c_str());}
    check(RemoveDirectoryW(root.c_str())!=0,"owned Unicode fixture files and directory clean up after handle release");
    return failures?1:0;
}
