#ifndef PCH_H
#define PCH_H

#include <Windows.h>
#include <cstdio>
#include <map>
#include <mutex>
#include <vector>
#include <cstring>
#endif // PCH_H

bool InitializeStormBreaker();
void ShutdownStormBreaker();
bool InstallStormHooks();
bool UninstallStormHooks();
bool StartMemoryMonitoring();
bool StopMemoryMonitoring();
