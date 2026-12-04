// SpeakerMarks.h
//
// A speaker icon above the truck of each player who talks (the voice chat, client/VoiceChat), drawn
// on the game's picture when the renderer shows its frame (RenderPresentEvent): every point given
// (SetPoints, world places above the trucks) is put on the screen with the frame's own camera
// (EngineGame::GetViewProjection) and gets the icon there, a fixed share of the screen's height,
// in front of everything. A point behind the camera or off the screen gets none. The icon is a
// white speaker with a dark outline, made once in a managed texture (it outlives a device reset);
// the device's states are kept in a state block made once per device and given back around the
// drawing. A device's Reset fails while a state block of it lives: the block is released before it
// (RenderResetEvent) and made again at the next drawing.

#pragma once

#include "listeners/EngineListener.h"
#include "math/MathTypes.h"

#include <mutex>
#include <vector>

struct IDirect3DDevice9;
struct IDirect3DStateBlock9;
struct IDirect3DTexture9;

class SpeakerMarks : public EngineListener
{
public:
    ~SpeakerMarks() override;

    // Registers the render event; false when this game build has none (logged): no icons.
    bool Start();

    // The world points to mark from the next frame on (none: no icon).
    void SetPoints(std::vector<Vector3> points);

private:
    static constexpr int TextureSize = 64;
    static constexpr float IconScreenShare = 0.035f;  // of the screen's height

    void OnRenderPresent(const RenderPresentEvent& event);
    void OnRenderReset(const RenderResetEvent& event);
    bool MakeTexture(IDirect3DDevice9* device);
    void ReleaseStateBlock();
    void ReleaseDeviceObjects();  // the texture and the state block

    std::mutex lock;
    std::vector<Vector3> points;  // lock
    IDirect3DDevice9* textureDevice = nullptr;
    IDirect3DTexture9* texture = nullptr;
    IDirect3DStateBlock9* stateBlock = nullptr;  // textureDevice's
    bool stateBlockKept = false;  // RenderResetEvent is heard: the block stays from frame to frame
    bool textureFailed = false;
};
