#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace ydbase_hook_reapply {

struct QueuedHookEntry {
    uintptr_t* old_proc_ptr = nullptr;
    uintptr_t new_proc = 0;
    std::string name;
    // Actual handler installed in the native table after table_hook returns (may differ from
    // new_proc when an outer detour such as PlatformPlayerName::TableHook wraps new_proc).
    uintptr_t installed_proc = 0;
};

// Idempotently re-applies queued JASS native hooks grouped by native name.
// - read_effective_handler(name, out_addr): returns false if native is absent from table;
//   otherwise writes the current effective handler into out_addr (for IsUnitInRangeXY with an
//   active trampoline, reads g_real_is_unit_in_range_xy rather than fake_is_unit_in_range_xy)
//   and returns true.
// - apply_hook(name, old_proc_ptr, new_proc): installs one hook onto the table / trampoline
//   and returns true if applied.
//
// Invariant:
//   If the current effective handler for `name` already matches ANY known `new_proc` OR non-zero
//   `installed_proc` in that name's async_hooks (or sync_hooks when non-empty), the chain is still
//   intact (not overwritten back to the engine/Dz native address), so the entire group is skipped
//   without touching any *old_proc_ptr (preventing B->A->B, A->S->A, and wrapped-proc cycles).
//   Only when the current effective handler is NOT any known hook in the group are async_hooks
//   (followed by sync_hooks, if any) re-applied in registration order, refreshing each entry's
//   `installed_proc` from read_effective_handler immediately after apply_hook succeeds.
template <typename ReadEffectiveHandlerFn, typename ApplyHookFn>
inline size_t ReapplyHookGroupsIdempotent(
    std::vector<QueuedHookEntry>& async_hooks,
    std::vector<QueuedHookEntry>& sync_hooks,
    ReadEffectiveHandlerFn&& read_effective_handler,
    ApplyHookFn&& apply_hook) {
    struct HookGroup {
        std::string name;
        std::vector<QueuedHookEntry*> entries;
    };

    std::vector<HookGroup> groups;
    std::unordered_map<std::string, size_t> name_to_idx;
    groups.reserve(async_hooks.size());

    for (auto& h : async_hooks) {
        if (h.name.empty() || h.new_proc == 0) continue;
        auto [it, inserted] = name_to_idx.emplace(h.name, groups.size());
        if (inserted) groups.push_back(HookGroup{ h.name, {} });
        groups[it->second].entries.push_back(&h);
    }
    for (auto& h : sync_hooks) {
        if (h.name.empty() || h.new_proc == 0) continue;
        if (auto it = name_to_idx.find(h.name); it != name_to_idx.end()) {
            groups[it->second].entries.push_back(&h);
        }
    }

    size_t reapplied_groups = 0;
    for (auto& grp : groups) {
        uintptr_t cur_handler = 0;
        if (!read_effective_handler(grp.name.c_str(), cur_handler) || cur_handler == 0) continue;
        bool already_hooked = false;
        for (const auto* h : grp.entries) {
            if (cur_handler == h->new_proc || (h->installed_proc != 0 && cur_handler == h->installed_proc)) {
                already_hooked = true;
                break;
            }
        }
        if (already_hooked) continue;
        for (auto* h : grp.entries) {
            if (apply_hook(h->name.c_str(), h->old_proc_ptr, h->new_proc)) {
                uintptr_t after_handler = 0;
                if (read_effective_handler(h->name.c_str(), after_handler) && after_handler != 0) {
                    h->installed_proc = after_handler;
                }
            }
        }
        ++reapplied_groups;
    }
    return reapplied_groups;
}

} // namespace ydbase_hook_reapply
