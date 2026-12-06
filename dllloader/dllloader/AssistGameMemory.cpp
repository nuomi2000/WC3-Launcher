#include "AssistGameMemory.h"
#include <algorithm>

namespace WfeSource {
GameImage InspectGame(HMODULE module, DWORD ms, DWORD ls) {
    if (ms != MAKELONG(27, 1) || ls != MAKELONG(52240, 0)) return {};
    const auto base = reinterpret_cast<uintptr_t>(module);
    IMAGE_DOS_HEADER dos{}; IMAGE_NT_HEADERS32 nt{};
    if (!Memory::Read(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 || dos.e_lfanew > 0x100000 ||
        !Memory::Read(Memory::Add(base, dos.e_lfanew), nt) || nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386 || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
        nt.FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER32) || nt.OptionalHeader.SizeOfImage < 0xBF0000 ||
        !Memory::Add(base, nt.OptionalHeader.SizeOfImage)) return {};
    return { base, nt.OptionalHeader.SizeOfImage };
}
GameImage LoadedGame() {
    const auto module = GetModuleHandleW(L"Game.dll");
    if (!module) return {};
    wchar_t path[32768]{};
    const auto length = GetModuleFileNameW(module, path, _countof(path));
    if (!length || length >= _countof(path)) return {};
    DWORD ignored = 0;
    const auto size = GetFileVersionInfoSizeW(path, &ignored);
    if (!size || size > 1024 * 1024) return {};
    std::vector<BYTE> bytes(size);
    if (!GetFileVersionInfoW(path, 0, size, bytes.data())) return {};
    VS_FIXEDFILEINFO* version = nullptr; UINT count = 0;
    if (!VerQueryValueW(bytes.data(), L"\\", reinterpret_cast<void**>(&version), &count) ||
        count < sizeof(*version) || version->dwSignature != 0xFEEF04BD) return {};
    return InspectGame(module, version->dwFileVersionMS, version->dwFileVersionLS);
}

namespace {
bool CopyCode(uintptr_t address, const std::vector<BYTE>& bytes) {
    if (!Memory::Range(address, bytes.size(), Memory::Executable)) return false;
    DWORD before = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(address), bytes.size(), PAGE_EXECUTE_READWRITE, &before)) return false;
    // CopyCode is called on the game thread after validation, never from DllMain.
    bool copied = true;
    __try { std::memcpy(reinterpret_cast<void*>(address), bytes.data(), bytes.size()); }
    __except (Memory::Exception(GetExceptionCode())) { copied = false; }
    const bool flushed = FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(address), bytes.size()) != FALSE;
    DWORD ignored = 0;
    const bool restored = VirtualProtect(reinterpret_cast<void*>(address), bytes.size(), before, &ignored) != FALSE;
    return copied && flushed && restored;
}
}
bool OwnedPatches::Install(const GameImage& image) {
    // Validate the entire set, including disjoint ranges, before changing a byte.
    for (size_t i = 0; i < entries_.size(); ++i) {
        const auto& entry = entries_[i];
        if (entry.original.empty() || entry.original.size() != entry.patched.size() ||
            !image.Address(entry.rva, entry.original.size()) ||
            !Memory::Range(image.Address(entry.rva), entry.original.size(), Memory::Executable)) return false;
        for (size_t j = 0; j < i; ++j) {
            const auto& other = entries_[j];
            if (entry.rva < uint64_t(other.rva) + other.original.size() &&
                other.rva < uint64_t(entry.rva) + entry.original.size()) return false;
        }
        if (!Memory::Matches(image.Address(entry.rva), entry.patched) &&
            (entry.owned || !Memory::Matches(image.Address(entry.rva), entry.original))) return false;
    }
    std::vector<CodePatchThreads::Range> ranges;
    ranges.reserve(entries_.size());
    for (const auto& entry : entries_) {
        const auto address = image.Address(entry.rva);
        if (!Memory::Matches(address, entry.patched)) {
            ranges.push_back({ address, entry.patched.size() });
        }
    }
    if (ranges.empty()) return true;
    CodePatchThreads::Pause threads;
    if (!threads.Stop(ranges.data(), ranges.size())) {
        threads.Resume();
        return false;
    }
    // Re-verify under thread pause that every entry we intend to patch still matches original.
    for (const auto& entry : entries_) {
        const auto address = image.Address(entry.rva);
        if (!Memory::Matches(address, entry.patched) && (entry.owned || !Memory::Matches(address, entry.original))) {
            threads.Resume();
            return false;
        }
    }
    for (size_t i = 0; i < entries_.size(); ++i) {
        auto& entry = entries_[i];
        const auto address = image.Address(entry.rva);
        if (Memory::Matches(address, entry.patched)) continue;
        // Track ownership even if a post-copy flush/protection step fails, so
        // rollback can restore any bytes already written by this attempt.
        const bool changed = CopyCode(address, entry.patched);
        entry.owned = Memory::Matches(address, entry.patched);
        if (!changed || !entry.owned) {
            bool rollbackFailed = false;
            // Roll back while other threads stay suspended (allocation-free).
            for (size_t j = entries_.size(); j > 0; --j) {
                auto& undo = entries_[j - 1];
                if (!undo.owned) continue;
                const auto undoAddr = image.Address(undo.rva);
                if (CopyCode(undoAddr, undo.original)) {
                    undo.owned = false;
                } else {
                    rollbackFailed = true;
                }
            }
            threads.Resume();
            if (rollbackFailed) {
                CodePatchThreads::fault.store(true, std::memory_order_release);
                OutputDebugStringA("Code patch install rollback failed; restart required\n");
            }
            return false;
        }
    }
    threads.Resume();
    return true;
}
bool PatchReload::Prepare(OwnedPatches& target,const GameImage& image,OwnedPatches next){
    if(target_||previous_)return false;
    for(const auto& entry:target.entries_)
        if(entry.owned&&!Memory::Matches(image.Address(entry.rva),entry.patched))return false;
    std::vector<Write> changes;
    for(size_t i=0;i<next.entries_.size();++i){
        auto& entry=next.entries_[i];
        if(entry.original.empty()||entry.original.size()!=entry.patched.size()||!image.Address(entry.rva,entry.original.size()))return false;
        for(size_t j=0;j<i;++j){const auto& other=next.entries_[j];
            if(entry.rva<uint64_t(other.rva)+other.original.size()&&other.rva<uint64_t(entry.rva)+entry.original.size())return false;}
        const auto old=std::find_if(target.entries_.begin(),target.entries_.end(),[&](const auto& value){return value.rva==entry.rva&&value.owned;});
        if(old!=target.entries_.end()){
            if(old->original!=entry.original)return false;
            entry.owned=true;
            if(old->patched!=entry.patched)changes.push_back({image.Address(entry.rva),old->patched,entry.patched});
        }else if(Memory::Matches(image.Address(entry.rva),entry.patched))entry.owned=false;
        else if(Memory::Matches(image.Address(entry.rva),entry.original)){
            entry.owned=true;changes.push_back({image.Address(entry.rva),entry.original,entry.patched});
        }else return false;
    }
    for(const auto& old:target.entries_)if(old.owned){
        bool retained=false;
        for(const auto& entry:next.entries_){
            if(entry.rva==old.rva){retained=true;break;}
            if(entry.rva<uint64_t(old.rva)+old.original.size()&&old.rva<uint64_t(entry.rva)+entry.original.size())return false;
        }
        if(!retained)changes.push_back({image.Address(old.rva),old.patched,old.original});
    }
    previous_.emplace(target); // All CRT allocation finishes before suspension.
    writes_=std::move(changes);
    for(const auto& write:writes_)ranges_.push_back({write.address,write.after.size()});
    if(writes_.empty()){target_=&target;image_=image;target=std::move(next);return true;}
    CodePatchThreads::Pause threads;
    if(!threads.Stop(ranges_.data(),ranges_.size())){threads.Resume();previous_.reset();return false;}
    for(size_t i=0;i<writes_.size();++i){const auto& write=writes_[i];
        const bool matchedBefore=Memory::Matches(write.address,write.before);
        if(!matchedBefore||!CopyCode(write.address,write.after)){
            bool failed=false;
            for(size_t j=matchedBefore?i+1:i;j>0;--j){const auto& undo=writes_[j-1];
                if(Memory::Matches(undo.address,undo.after)&&!CopyCode(undo.address,undo.before))failed=true;}
            threads.Resume();
            if(failed){CodePatchThreads::fault.store(true,std::memory_order_release);OutputDebugStringA("Live code patch rollback failed; restart required\n");}
            writes_.clear();previous_.reset();return false;
        }
    }
    threads.Resume();target_=&target;image_=image;target=std::move(next);return true;
}
PatchReload::~PatchReload(){
    if(target_&&previous_){
        CodePatchThreads::Pause threads;
        bool failed=false;
        if(!writes_.empty()&&!threads.Stop(ranges_.data(),ranges_.size()))failed=true;
        else for(auto i=writes_.rbegin();i!=writes_.rend();++i)
            if(!Memory::Matches(i->address,i->after)||!CopyCode(i->address,i->before))failed=true;
        threads.Resume();
        if(failed){CodePatchThreads::fault.store(true,std::memory_order_release);OutputDebugStringA("Live code patch rollback failed; restart required\n");}
        else *target_=std::move(*previous_);
    }
}
bool OwnedPatches::Restore(const GameImage& image) {
    bool complete = true;
    std::vector<CodePatchThreads::Range> ranges;
    ranges.reserve(entries_.size());
    for (auto& entry : entries_) if (entry.owned) {
        const auto address = image.Address(entry.rva, entry.patched.size());
        if (!address || !Memory::Matches(address, entry.patched)) {
            // A different component owns these bytes now. Preserve its edit.
            entry.owned = false; complete = false; continue;
        }
        ranges.push_back({ address, entry.original.size() });
    }
    if (ranges.empty()) return complete;
    CodePatchThreads::Pause threads;
    if (!threads.Stop(ranges.data(), ranges.size())) {
        threads.Resume();
        return false;
    }
    for (auto& entry : entries_) if (entry.owned) {
        const auto address = image.Address(entry.rva, entry.patched.size());
        if (!address || !Memory::Matches(address, entry.patched)) {
            entry.owned = false; complete = false; continue;
        }
        if (CopyCode(address, entry.original)) entry.owned = false;
        else complete = false;
    }
    threads.Resume();
    return complete;
}
}
