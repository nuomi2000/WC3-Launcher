#pragma once
#include <cstdint>
namespace WfeSource { struct GameImage; }
namespace WfeSourceSprites {
struct Sprite { uintptr_t address=0; uint64_t generation=0; };
const char* Initialize(const WfeSource::GameImage& image);
Sprite CreateDuration(uintptr_t ui,uintptr_t icon);
// Changes only an existing native cooldown sprite's artwork. Its native
// command timer and frame remain owned by the game.
bool SetCooldownArt(uintptr_t frame,bool enabled);
void ClearCooldownArt();
bool Alive(Sprite sprite);
bool Show(Sprite sprite,bool visible);
bool Progress(Sprite sprite,float remainingFraction);
void Destroy(Sprite& sprite);
void Clear();
const char* LastError();
}
