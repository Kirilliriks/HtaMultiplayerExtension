// PuppetController.h
//
// What makes an object of this game a puppet: it copies an object of another game (the host's, or
// another player's truck) instead of following this game's logic. The object's own AI is switched
// off while it is controlled, and what that game decides - its aim, its health, its death - is
// done to it here through the game's own functions. Release gives the object back to this game.
//
// VehiclePuppetController: a vehicle (another player's truck, a client's copy of a host's world
// vehicle). StaticAutoGunPuppetController: a turret of the level (a client's copy of the host's).

#pragma once

#include <string>
#include <utility>

class PuppetController
{
public:
    explicit PuppetController(std::string logName) : logName(std::move(logName)) {}
    virtual ~PuppetController() = default;

    PuppetController(const PuppetController&) = default;
    PuppetController& operator=(const PuppetController&) = default;
    PuppetController(PuppetController&&) = default;
    PuppetController& operator=(PuppetController&&) = default;

    // Gives back what taking control set up outside the object, without touching the object (it
    // may be deleted already).
    virtual void Release() = 0;

    // How it is named in the log, e.g. "player 1 puppet".
    const std::string& GetLogName() const { return logName; }

protected:
    std::string logName;
};
