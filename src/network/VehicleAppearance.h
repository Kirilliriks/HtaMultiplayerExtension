// VehicleAppearance.h - how a vehicle is built and looks: its skin and the prototype in every
// part slot (body parts and guns). Sent apart from the 20-per-second state, whenever it changes.
// A player's truck as the host shares it also carries each gun's and gadget's own save (its
// affixes, accuracy, price): the other games build their copy's guns of it.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct VehicleAppearance
{
    struct Part
    {
        std::string slotName;       // one of VehiclePrototypes::GetPartSlotNames
        std::string prototypeName;  // e.g. "hornet01"
        // a gun or gadget of a player's truck as the host shares it: the part serialized
        // (EngineObject::SaveXml, ObjectXmlCodec); empty: the part is known by its prototype only
        std::vector<std::uint8_t> serialized;

        bool operator==(const Part&) const = default;
    };

    int skin = -1;            // -1: unknown
    std::vector<Part> parts;  // only filled slots, body parts first

    bool operator==(const VehicleAppearance&) const = default;
};
