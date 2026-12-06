// Isolated first-party bytes only; no Game.dll or copied target instructions run.
template<class Check> void MapRevealRecoveryCases(Check& check){
    using namespace MapReveal;
    auto memory=static_cast<BYTE*>(VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    if(!memory){check(false,"recovery fixture allocates private memory");return;}
    Fixture::recoveryMemory=memory;g_game=reinterpret_cast<uintptr_t>(memory);
    BYTE* loop=memory+0x100;loop[0]=0xEB;loop[1]=0xFE;loop[2]=0xCC;memory[0x200]=0xCC;
    const BYTE exitCode[]={0x33,0xC0,0xC2,0x04,0};std::memcpy(memory+0x300,exitCode,sizeof(exitCode));
    FlushInstructionCache(GetCurrentProcess(),memory,4096);
    HANDLE worker=CreateThread(nullptr,0,reinterpret_cast<LPTHREAD_START_ROUTINE>(loop),nullptr,0,nullptr);
    if(!worker){check(false,"recovery fixture starts its private worker");VirtualFree(memory,0,MEM_RELEASE);return;}
    Sleep(20);CONTEXT context{};context.ContextFlags=CONTEXT_CONTROL;SuspendThread(worker);GetThreadContext(worker,&context);
    const bool inRange=context.Eip==reinterpret_cast<DWORD>(loop);ResumeThread(worker);
    g_patches={{0x100,{0xEB,0xFE,0x90},{0xEB,0xFE,0xCC}},{0x200,{0x90},{0xCC}}};
    g_current={{0xEB,0xFE,0xCC},{0xCC}};g_enabled=true;g_faulted=false;CodePatchThreads::fault=false;
    memory[0x200]=0xC3;Change(false,0);
    check(inRange&&loop[2]==0xCC,"fault restoration defers every owned write while a thread remains in a patch range");
    check(!CodePatchThreads::fault,"a busy but untouched fault restoration does not claim an unrecoverable write");
    SuspendThread(worker);context={};context.ContextFlags=CONTEXT_CONTROL;GetThreadContext(worker,&context);
    context.Eip=reinterpret_cast<DWORD>(memory+0x300);SetThreadContext(worker,&context);ResumeThread(worker);
    const bool joined=WaitForSingleObject(worker,5000)==WAIT_OBJECT_0;CloseHandle(worker);
    Tick();check(joined&&loop[2]==0x90&&memory[0x200]==0xC3,"deferred fault restoration retries after the private worker exits and preserves foreign bytes");
    memory[0x100]=memory[0x200]=0x90;g_patches={{0x100,{0x90},{0xCC}},{0x200,{0x90},{0xCC}}};g_current={{0x90},{0x90}};
    g_faulted=false;g_enabled=false;Fixture::failWrite=Fixture::failRollback=true;CodePatchThreads::fault=false;
    Change(true,1);
    check(memory[0x100]==0xCC&&g_current[0]==g_patches[0].enabled,"failed rollback retains ownership of the actual residual enabled bytes");
    check(CodePatchThreads::fault&&g_faulted&&!g_enabled,"failed rollback raises the shared restart requirement instead of reporting clean restoration");
    Fixture::failWrite=Fixture::failRollback=false;Tick();
    check(memory[0x100]==0x90&&g_current[0]==g_patches[0].original,"remaining owned bytes can still be restored after the original write failure clears");
    g_faulted=false;g_enabled=false;CodePatchThreads::fault=false;Fixture::failProtectionRestore=true;Fixture::firstProtectCalls=0;
    Change(true,1);
    check(memory[0x100]==0x90&&CodePatchThreads::fault&&g_faulted,"failed page-protection restoration requires restart even when the original bytes are recovered");
    Fixture::failProtectionRestore=false;
    Fixture::recoveryMemory=nullptr;g_game=0;g_patches.clear();g_current.clear();g_faulted=false;CodePatchThreads::fault=false;
    VirtualFree(memory,0,MEM_RELEASE);
}
