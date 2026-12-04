// Screenshot.h
//
// The frame the game is about to show (its renderer's back buffer, in RenderPresentEvent) as a PNG
// file: what the player sees in the game's window, without the desktop around it. A multisampled
// back buffer is resolved first.

#pragma once

#include <filesystem>
#include <string>

struct IDirect3DDevice9;

namespace Screenshot
{
    // Writes the device's back buffer to file (its folder is made). False (and why in
    // errorMessage) when it cannot: a back buffer of another format than 32-bit RGB, a full disk.
    bool Save(IDirect3DDevice9& device, const std::filesystem::path& file, int& width, int& height,
              std::string& errorMessage);
}
