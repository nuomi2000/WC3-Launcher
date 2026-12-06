    static int SharedChatParity(const std::string& path){
        DllLoader loader;const bool loaded=loader.ParseJsonConfig(path);const auto& config=loader.m_config;
        const bool matches=loaded&&!config.cheatEnabled&&config.wfe.ChatBindings().size()==1&&config.wfe.ChatBindings()[0].Key=="F11"&&!config.wfe.QuickChatSendToAll&&config.unitInfo.runtimeChatKey=='E'&&config.unitInfo.runtimeChatModifiers==2;
        std::cout<<(matches?"PASS ":"FAIL ")<<"formal loader reads managed unified chat without enabling WFE or changing the unit template shortcut\n";return matches?0:1;
    }
    static int SharedParity(const std::string& path){
        DllLoader loader;const bool loaded=loader.ParseJsonConfig(path);
        const auto& config=loader.m_config;
        const bool matches=loaded&&config.cheatEnabled&&!config.wfe.runtimeUnlockFPS&&config.wfe.FpsDisplay&&config.wfe.GraphicsFpsLimit==0&&config.wfe.GraphicsRefreshRate==144&&
            !config.wfe.RemoveMapSizeLimit&&!config.warcraftHelper.unlockMapSize&&!config.warcraftHelper.unlockFPS&&!config.warcraftHelper.fpsLimit&&config.warcraftHelper.autoFullScreen&&
            config.sharedFeatures.mouseLock==true&&config.sharedFeatures.disablePause==false&&!config.unitInfo.disableSinglePlayerPause;
        std::cout<<(matches?"PASS ":"FAIL ")<<"formal loader reads managed shared preferences while preserving every explicit opt-out\n";return matches?0:1;
    }
    static int HotkeyParity(const std::string& manifestPath) {
        nlohmann::json cases;
        { std::ifstream file(manifestPath); cases = nlohmann::json::parse(file); }
        if (!cases.is_array() || cases.size() != 21) return 1;
        int failures = 0;
        for (const auto& item : cases) {
            DllLoader loader;
            const bool loaded = loader.ParseJsonConfig(item.at("Path").get<std::string>());
            const bool valid = item.at("Valid").get<bool>();
            const bool matches = loaded == item.at("Accepted").get<bool>() && loaded == valid;
            std::cout << (matches ? "PASS " : "FAIL ") << "managed save and native full parser agree for " << item.at("Kind") << ' ' << item.at("Input") << '\n';
            if (!matches) ++failures;
            if (valid) {
                const auto& c = loader.m_config;
                const bool preserved = c.cheatEnabled && c.smartCast.inventory && c.smartCast.smartCast && c.mapHackEnabled &&
                    c.showUnitInfoEnabled && !c.platformPlayerNameEnabled && c.smartCast.slots[0] == item.at("VirtualKey").get<int>();
                std::cout << (preserved ? "PASS " : "FAIL ") << "managed-accepted JSON preserves enabled and disabled native features\n";
                if (!preserved) ++failures;
            }
        }
        return failures ? 1 : 0;
    }
    static int OriginalArchive(const std::string& path) {
        const auto description = ResourceArchive::Inspect(Widen(path));
        if (description.kind != ResourceArchive::Kind::Archive || description.offset != 53248 || description.priority != 10) {
            std::cout << "FAIL supplied original archive recognition\n"; return 1;
        }
        std::cout << "PASS supplied original archive recognized by content\n";
        HMODULE storm = LoadLibraryW(L"STORM.dll");
        if (!storm) return 1;
        auto readable = reinterpret_cast<bool(__cdecl*)(const char*)>(GetProcAddress(storm, "NamedResourceReadable"));
        DllLoader loader;
        if (!loader.SafeLoadLibrary(path, "original archive") || !loader.m_loadedModules.empty() ||
            !readable || !readable("war3mapImported\\sans-1.mp3")) {
            std::cout << "FAIL original archive mounted or resource unavailable\n"; return 1;
        }
        std::cout << "PASS original archive mounts and existing audio resource is readable\n";
        return 0;
    }
    static int ArchiveLifetime() {
        int failures = 0;
        auto check = [&](bool passed, const char* name) {
            std::cout << (passed ? "PASS " : "FAIL ") << name << '\n';
            if (!passed) ++failures;
        };
        HMODULE storm = LoadLibraryW(L"STORM.dll");
        if (!storm) return 1;
        auto opens = reinterpret_cast<LONG(__cdecl*)()>(GetProcAddress(storm, "OpenCount"));
        auto closes = reinterpret_cast<LONG(__cdecl*)()>(GetProcAddress(storm, "CloseCount"));
        auto nullCloses = reinterpret_cast<LONG(__cdecl*)()>(GetProcAddress(storm, "NullCloseCount"));
        auto readable = reinterpret_cast<bool(__cdecl*)()>(GetProcAddress(storm, "ResourceReadable"));
        auto priority = reinterpret_cast<DWORD(__cdecl*)()>(GetProcAddress(storm, "LastPriority"));
        if (!opens || !closes || !nullCloses || !readable || !priority) return 1;
        HANDLE exitWorker = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE events[] = { ready, exitWorker };
        HANDLE worker = CreateThread(nullptr, 0, [](void* argument) -> DWORD {
            auto* e = static_cast<HANDLE*>(argument);
            SetEvent(e[0]); WaitForSingleObject(e[1], 5000); return 0;
        }, events, 0, nullptr);
        if (!worker || WaitForSingleObject(ready, 5000) != WAIT_OBJECT_0) return 1;
        {
            DllLoader loader;
            check(loader.SafeLoadLibrary("legacy-resource-loader.mix", "resource fixture"), "resource container loads");
            check(opens() == 1 && priority() == 10 && readable(), "resources are available immediately with original priority");
            SetEvent(exitWorker);
            check(WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0, "pre-existing worker exits after resource load");
            check(nullCloses() == 0 && closes() == 0 && readable(), "worker detach cannot close null or invalidate resources");
            check(loader.m_loadedModules.empty(), "pure resource container never executes DLL notifications");
            check(loader.m_resourceArchives.size() == 1, "resource handle has process lifetime storage");
            check(loader.SafeLoadLibrary(".\\legacy-resource-loader.mix", "same archive") && opens() == 1,
                "canonical duplicate paths mount only once");
        }
        check(closes() == 0 && readable(), "loader cleanup retains archive until process termination");
        CloseHandle(worker); CloseHandle(ready); CloseHandle(exitWorker);
        std::ifstream input("legacy-resource-loader.mix", std::ios::binary);
        const std::vector<char> original((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        constexpr size_t kFixtureMpqOffset = 0x0A00; // 2560-byte clean-room open-source PE32 stub
        if (original.size() < kFixtureMpqOffset + 657) return 1;
        auto save = [](const std::string& path, const std::vector<char>& data) {
            std::ofstream output(path, std::ios::binary);
            output.write(data.data(), static_cast<std::streamsize>(data.size()));
        };
        auto rvaToRaw = [](const std::vector<char>& pe, DWORD rva) -> size_t {
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(pe.data());
            const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(pe.data() + dos->e_lfanew);
            const auto* secs = reinterpret_cast<const IMAGE_SECTION_HEADER*>(
                pe.data() + dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32));
            for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
                if (rva >= secs[i].VirtualAddress && rva < secs[i].VirtualAddress + secs[i].SizeOfRawData)
                    return static_cast<size_t>(secs[i].PointerToRawData + (rva - secs[i].VirtualAddress));
            }
            return rva;
        };
        for (const auto* name : { "unrelated-name.ASI", "another-pack.DLL", "renamed-model.mix" }) {
            save(name, original);
            DllLoader loader;
            const LONG before = opens();
            check(loader.SafeLoadLibrary(name, "renamed resource") && opens() == before + 1 &&
                loader.m_loadedModules.empty() && readable(), "resource recognition is independent of file name and extension");
            // StormLib deliberately retains its archive; do not delete an open fixture.
        }
        {
            auto corrected = original;
            corrected[0x20e] = 1; corrected[0x213] = 0; corrected[0x24f] = 37;
            save("correct-lifecycle.mix", corrected);
            DllLoader loader;
            check(loader.SafeLoadLibrary("correct-lifecycle.mix", "corrected resource") &&
                loader.m_loadedModules.empty() && priority() == 37 && readable(),
                "same loader family supports correct callbacks and different archive priority");
        }
        for (int mutation = 0; mutation < 7; ++mutation) {
            auto broken = original;
            if (mutation == 0) broken.resize(kFixtureMpqOffset); // known loader with missing payload
            if (mutation == 1) broken.resize(kFixtureMpqOffset + 12); // truncated MPQ header
            if (mutation == 2) *reinterpret_cast<DWORD*>(broken.data() + kFixtureMpqOffset + 8) = MAXDWORD;
            if (mutation == 3) *reinterpret_cast<DWORD*>(broken.data() + kFixtureMpqOffset + 16) = MAXDWORD;
            if (mutation == 4) *reinterpret_cast<DWORD*>(broken.data() + kFixtureMpqOffset + 24) = 3;
            if (mutation == 5) *reinterpret_cast<WORD*>(broken.data() + kFixtureMpqOffset + 12) = 9;
            if (mutation == 6) *reinterpret_cast<DWORD*>(broken.data() + kFixtureMpqOffset + 28) = MAXDWORD;
            const auto path = "broken-archive-" + std::to_string(mutation) + ".mix";
            save(path, broken);
            DllLoader loader;
            const LONG before = opens();
            check(!loader.SafeLoadLibrary(path, "broken resource") && opens() == before && loader.m_loadedModules.empty(),
                "malformed resource archive is rejected without executing DLL fallback");
            DeleteFileA(path.c_str());
        }
        for (int mutation = 0; mutation < 10; ++mutation) {
            auto plugin = original;
            auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(plugin.data());
            auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(plugin.data() + dos->e_lfanew);
            if (mutation == 0) nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].Size = 40;
            if (mutation == 1) nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS].Size = 24;
            if (mutation == 2) nt->OptionalHeader.AddressOfEntryPoint = 0x1000;
            if (mutation == 3) plugin[0x21e] ^= 4; // user DllMain now calls a different API
            if (mutation == 4) plugin[0x258] ^= 8; // open call no longer resolves to Storm#266
            if (mutation == 5) plugin[0x2b8] ^= 8; // dispatcher calls a different user entry
            if (mutation == 6) plugin[0x2c8] ^= 8; // entry's first call does extra startup work
            if (mutation == 7) plugin[0x2aa] ^= 8; // dispatcher attach call changed, user DllMain unchanged
            if (mutation == 8) *reinterpret_cast<DWORD*>(plugin.data() + 0x500) = nt->OptionalHeader.ImageBase + 0x1000; // nonempty init callback
            if (mutation == 9) plugin[0x2e0] = static_cast<char>(0xc3); // cookie initialization replaced
            const auto path = "code-plugin-" + std::to_string(mutation) + ".dll";
            save(path, plugin);
            check(ResourceArchive::Inspect(Widen(path)).kind == ResourceArchive::Kind::Plugin,
                "exported/TLS/custom-entry or mixed executable plugin is not treated as pure resources");
            DeleteFileA(path.c_str());
        }
        {
            auto rebased = original;
            auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(rebased.data());
            auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(rebased.data() + dos->e_lfanew);
            const auto directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
            DWORD cursor = directory.VirtualAddress;
            while (cursor < directory.VirtualAddress + directory.Size) {
                const size_t blockRaw = rvaToRaw(rebased, cursor);
                const auto block = *reinterpret_cast<IMAGE_BASE_RELOCATION*>(rebased.data() + blockRaw);
                for (DWORD i = sizeof(block); i < block.SizeOfBlock; i += 2) {
                    WORD relocation = *reinterpret_cast<WORD*>(rebased.data() + blockRaw + i);
                    if ((relocation >> 12) == IMAGE_REL_BASED_HIGHLOW) {
                        DWORD rva = block.VirtualAddress + (relocation & 0xfff);
                        *reinterpret_cast<DWORD*>(rebased.data() + rvaToRaw(rebased, rva)) += 0x10000000;
                    }
                }
                cursor += block.SizeOfBlock;
            }
            nt->OptionalHeader.ImageBase += 0x10000000;
            save("rebased-resources.mix", rebased);
            check(ResourceArchive::Inspect(L"rebased-resources.mix").kind == ResourceArchive::Kind::Archive,
                "full section verification supports a correctly rebased loader without executing it");
            DeleteFileW(L"rebased-resources.mix");
        }
        {
            auto failing = original; save("mount-failure.mix", failing);
            auto fail = reinterpret_cast<void(__cdecl*)(bool)>(GetProcAddress(storm, "FailNextOpen"));
            if (!fail) return 1;
            fail(true);
            DllLoader loader;
            check(!loader.SafeLoadLibrary("mount-failure.mix", "mount failure") &&
                loader.m_resourceArchives.empty() && loader.m_loadedModules.empty(), "Storm open failure cannot trigger unsafe DLL fallback");
            fail(false); DeleteFileA("mount-failure.mix");
        }
        {
            const std::vector<char> data(original.begin() + kFixtureMpqOffset, original.end());
            save("plain-resources.mix", data);
            DllLoader loader;
            check(loader.IsFileSignatureValid("plain-resources.mix") && loader.SafeLoadLibrary("plain-resources.mix", "raw MPQ") &&
                loader.m_loadedModules.empty() && readable(), "raw MPQ container is validated and mounted as data");
        }
        {
            std::ifstream dllInput("STORM.dll", std::ios::binary);
            std::vector<char> plugin((std::istreambuf_iterator<char>(dllInput)), std::istreambuf_iterator<char>());
            while (plugin.size() % 512) plugin.push_back(0);
            plugin.insert(plugin.end(), original.begin() + kFixtureMpqOffset, original.end());
            save("real-code-plus-data.dll", plugin);
            DllLoader loader;
            check(loader.SafeLoadLibrary("real-code-plus-data.dll", "executable plugin") && loader.m_loadedModules.size() == 1 &&
                loader.m_resourceArchives.empty(), "normal code plugin with appended MPQ retains LoadLibrary behavior");
            if (!loader.m_loadedModules.empty()) {
                auto count = reinterpret_cast<LONG(__cdecl*)()>(GetProcAddress(loader.m_loadedModules[0], "InitializeCount"));
                check(count && count() == 1, "normal plugin still receives Initialize exactly once");
            }
        }
        {
            const LONG before = closes();
            for (int i = 0; i < 20; ++i) {
                HANDLE thread = CreateThread(nullptr, 0, [](void*) -> DWORD { return 0; }, nullptr, 0, nullptr);
                if (!thread || WaitForSingleObject(thread, 5000) != WAIT_OBJECT_0) return 1;
                CloseHandle(thread);
            }
            check(closes() == before && nullCloses() == 0 && readable(), "repeated thread attach/detach never closes resources");
            check(wfeStarts == 0, "resource loading requires no WFE initialization");
        }
        return failures ? 1 : 0;
    }
