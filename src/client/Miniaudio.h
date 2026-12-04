// Miniaudio.h - miniaudio (the microphone and the speakers) with the parts the voice chat uses:
// the device API on Windows' own backends, no decoding, encoding, mixing graph or engine. Every
// file includes it through here, so all of them see the same structures;
// MiniaudioImplementation.cpp compiles the library itself.

#pragma once

#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#define MA_ENABLE_WASAPI
#define MA_ENABLE_DSOUND
#define MA_ENABLE_WINMM
#include <miniaudio.h>
