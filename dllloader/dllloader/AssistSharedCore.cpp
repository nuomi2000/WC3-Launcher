#include "AssistSharedCore.h"
#include "AssistSourceFrames.h"
#include "AssistSourceGraphics.h"
#include "AssistSourcePatches.h"
#include "AssistSourceWindow.h"
#include "AssistSourceRender.h"
#include "AssistSourceHooks.h"
namespace WfeSharedCore {
namespace {
DWORD owner=0;
bool active=false,busy=false;
void Pulse(){
    if(!active||busy||GetCurrentThreadId()!=owner)return;
    struct Guard{Guard(){busy=true;}~Guard(){busy=false;}} guard;
    WfeSourcePatches::RefreshRenderer();WfeSourceGraphics::Pulse();
}
bool Message(HWND,UINT message,WPARAM,LPARAM payload){return active&&!busy&&WfeSourceGraphics::Message(message,payload);}
}
bool Active(){return active;}
bool Busy(){return active&&(busy||owner!=GetCurrentThreadId());}
const char* Initialize(const WfeSettings& settings){
    if(active)return GetCurrentThreadId()==owner?nullptr:"Shared graphics belongs to another thread";
    WfeSource::Hooks::Batch batch;if(batch.Start()!=NO_ERROR)return "Cannot begin shared graphics transaction";
    const char* error=nullptr;
    if((error=WfeSourceFrames::Initialize())||(error=WfeSourcePatches::Initialize(settings))||
        (error=WfeSourceGraphics::Initialize(settings))||
        (error=WfeSourceWindow::Initialize(settings,{WfeSourceGraphics::Entered,WfeSourceGraphics::Leaving,nullptr,Message,nullptr}))||
        (error=WfeSourceRender::Initialize(Pulse)))return error;
    if(batch.Finish()!=NO_ERROR)return "Cannot commit shared graphics transaction";
    owner=GetCurrentThreadId();active=true;return nullptr;
}
const char* Reload(const WfeSettings& settings){
    if(!active||busy||owner!=GetCurrentThreadId()||!WfeSourceGraphics::CanReload()||!WfeSourceWindow::CanReload())return "Shared graphics is busy";
    if(!settings.Valid())return "Invalid shared graphics settings";
    struct Guard{Guard(){busy=true;}~Guard(){busy=false;}} guard;
    auto graphics=settings,patches=settings,window=settings;
    WfeSource::PatchReload patchChange,graphicsChange;
    WfeSource::Hooks::Batch batch;if(batch.Start()!=NO_ERROR)return "Cannot begin shared settings transaction";
    const char* error=nullptr;
    if((error=WfeSourcePatches::PrepareReload(settings,patchChange))||(error=WfeSourceGraphics::PrepareReload(settings,graphicsChange)))return error;
    if(batch.Finish()!=NO_ERROR)return "Cannot commit shared settings transaction";
    WfeSourcePatches::PublishSettings(patches);WfeSourceGraphics::PublishSettings(graphics);WfeSourceWindow::PublishSettings(window);
    patchChange.Commit();graphicsChange.Commit();return nullptr;
}
}
