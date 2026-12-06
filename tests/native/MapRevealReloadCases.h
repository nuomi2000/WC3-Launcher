// Exact Reload/Tick/RestoreOwned paths, using inert private bytes only.
template<class Check> void MapRevealReloadCases(Check& check){
    using namespace MapReveal;
    auto memory=static_cast<BYTE*>(VirtualAlloc(nullptr,0xC00000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    if(!memory){check(false,"reload fixture allocates private memory");return;}
    g_game=reinterpret_cast<uintptr_t>(memory);g_hook=reinterpret_cast<HHOOK>(1);g_owner=GetCurrentThreadId();
    *reinterpret_cast<DWORD*>(memory+kContext)=static_cast<DWORD>(g_game+0x1000);
    *reinterpret_cast<DWORD*>(memory+0x1034)=static_cast<DWORD>(g_game+0x2000);
    *reinterpret_cast<DWORD*>(memory+0x2010)=static_cast<DWORD>(g_game+0x3000);
    *reinterpret_cast<DWORD*>(memory+0x3008)=static_cast<DWORD>(g_game+0x4000);
    *reinterpret_cast<DWORD*>(memory+0x4278)=4;*reinterpret_cast<DWORD*>(memory+kWar3)=1;*reinterpret_cast<DWORD*>(memory+kUi)=1;
    const auto reset=[&]{
        g_settings={};g_settings.revealUnits=g_settings.clickableUnits=g_settings.enemyPings=g_settings.enableTrade=g_settings.dotaAHBypass=false;
        g_settings.cameraEnabled=g_settings.showMessages=false;g_settings.fogMode=0;
        g_patches={{0x740420,{0x74,0x04},{0x90,0x90}},{0x3B9479,{0x66,0x23,0xC3},{0x66,0x09,0xD8}}};g_current.clear();
        for(const auto& p:g_patches){std::memcpy(memory+p.rva,p.original.data(),p.original.size());g_current.push_back(p.original);}
        g_faulted=g_restorePending=g_transitionBusy=false;g_inMatch=g_enabled=true;g_fog=0;CodePatchThreads::fault=false;
        Fixture::writeRefused=false;Fixture::rejectedWrite=Fixture::rejectedRollback=nullptr;
    };
    reset();auto next=g_settings;next.fogMode=1;
    Fixture::rejectedWrite=memory+0x3B9479;Fixture::rejectedRollback=memory+0x740420;
    const auto error=Reload(next);
    check(error&&g_current[0]==g_patches[0].enabled&&g_restorePending,"rejected Reload rollback retains actual residual ownership and schedules protected restoration");
    check(CodePatchThreads::fault&&g_faulted&&!g_enabled,"incomplete Reload recovery explicitly requires restart and stops the feature");
    Fixture::rejectedWrite=Fixture::rejectedRollback=nullptr;Tick();
    check(!g_restorePending&&Matches(g_game+g_patches[0].rva,g_patches[0].original),"faulted Reload residue is restored when the injected write failure clears");
    reset();next=g_settings;next.revealUnits=true;auto added=BuildPatches(next);
    for(const auto& p:added)std::memcpy(memory+p.rva,p.original.data(),p.original.size());
    Fixture::rejectedWrite=memory+added[1].rva;Fixture::rejectedRollback=memory+added[0].rva;
    const auto newError=Reload(next);
    auto found=std::find_if(g_patches.begin(),g_patches.end(),[&](const auto& p){return p.rva==added[0].rva;});
    check(newError&&found!=g_patches.end()&&g_current[static_cast<size_t>(found-g_patches.begin())]==added[0].enabled,"Reload also tracks residual patches introduced by a newly enabled group");
    Fixture::rejectedWrite=Fixture::rejectedRollback=nullptr;Tick();
    check(Matches(g_game+added[0].rva,added[0].original)&&!g_restorePending,"deferred restoration includes patches absent from the previous configuration");
    reset();g_settings.fogMode=1;g_inMatch=g_enabled=false;
    Fixture::pauseUnavailable=true;Tick();Fixture::pauseUnavailable=false;
    next=g_settings;next.cameraStep=200;const auto busy=Reload(next);
    check(busy&&g_transitionBusy&&g_pendingEnabled&&g_settings.cameraStep==100,"unrelated Reload rejects busy startup without discarding its pending enabled state");
    Tick();const auto retried=Reload(next);
    check(!retried&&g_enabled&&g_fog==1&&g_settings.cameraStep==200,"startup completes before the retried camera setting publishes");
    Fixture::pauseUnavailable=true;Change(false,0);Fixture::pauseUnavailable=false;
    next=g_settings;next.cameraStep=300;const auto closing=Reload(next);
    check(closing&&g_transitionBusy&&!g_pendingEnabled,"unrelated Reload also preserves a pending manual disable");
    Tick();check(!Reload(next)&&!g_enabled&&g_fog==0&&g_settings.cameraStep==300,"manual disable completes before unrelated settings publish");
    g_hook=nullptr;g_game=0;g_patches.clear();g_current.clear();g_faulted=g_restorePending=g_transitionBusy=false;CodePatchThreads::fault=false;
    VirtualFree(memory,0,MEM_RELEASE);
}
