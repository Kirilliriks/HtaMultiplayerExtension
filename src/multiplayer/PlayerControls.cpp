// PlayerControls.cpp

#include "multiplayer/PlayerControls.h"

namespace
{
    std::string Describe(std::uint8_t reasons, std::uint8_t ownCutscene, std::uint8_t ownWindowOpen,
                         std::uint8_t ownTruckWaiting)
    {
        std::string text;
        const auto add = [&text, reasons](std::uint8_t reason, const char* name)
        {
            if ((reasons & reason) != 0)
            {
                text += text.empty() ? name : std::string(", ") + name;
            }
        };
        add(PlayerControls::Cutscene, "a cutscene");
        add(PlayerControls::Talk, "a talk");
        add(PlayerControls::Town, "a town");
        add(PlayerControls::ServerDriven, "the host drives it");
        add(PlayerControls::Ghost, "a ghost");
        add(ownCutscene, "this game's cutscene");
        add(ownWindowOpen, "a window");
        add(ownTruckWaiting, "waiting for its place");
        return text;
    }
}

std::string PlayerControls::DescribeState(std::uint8_t reasons)
{
    const std::string described = Describe(reasons, OwnCutscene, OwnWindowOpen, OwnTruckWaiting);
    if (reasons == 0)
    {
        return "controls its truck again";
    }
    if ((reasons & (NoControlReasons | OwnTruckWaiting)) == 0)
    {
        return (reasons & OwnWindowOpen) != 0 ? "brakes its truck: " + described
               : (reasons & Ghost) != 0       ? "drives its truck without its guns and inventory: " + described
                                              : "holds its truck's fire: " + described;
    }
    return "does not control its truck: " + described;
}
