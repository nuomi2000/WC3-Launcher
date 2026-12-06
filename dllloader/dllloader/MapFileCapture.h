#pragma once
namespace MapFileCapture {
// Call outside loader lock, after Storm.dll is present. Disabled unless the
// launcher's 15-second heartbeat exists beside the running War3 executable.
const char* Initialize();
void RequestStop();
}
