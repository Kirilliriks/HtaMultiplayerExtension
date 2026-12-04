// MainPlayerBorrower.cpp

#include "multiplayer/MainPlayerBorrower.h"

#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"
#include "objects/EngineGame.h"

#include <algorithm>

MainPlayerBorrower::MainPlayerBorrower(int vehicleObjectId, std::optional<std::int32_t> money)
    : previousStandIn(EngineGame::GetPlayerVehicleStandIn())
{
    if (vehicleObjectId != previousStandIn && !EngineGame::SetPlayerVehicleStandIn(vehicleObjectId))
    {
        return;
    }
    standInChanged = vehicleObjectId != previousStandIn;
    int own = -1;
    if (money && LuaGame::GetPlayerMoney(own))
    {
        previousMoney = own;
        ++moneyLenders;  // (before the change: the game's own setter raises the money event)
        moneyLent = LuaGame::SetPlayerMoney(std::max(*money, 0));
        if (!moneyLent)
        {
            --moneyLenders;
        }
    }
    if (money && !moneyLent)
    {
        // a routine run now would charge and price with the player's own money: nothing is borrowed
        Log::Write("main player: money {} not lent to object {}: {}", *money, vehicleObjectId, LuaScript::GetLastError());
        if (standInChanged)
        {
            EngineGame::SetPlayerVehicleStandIn(previousStandIn);
            standInChanged = false;
        }
        return;
    }
    borrowed = true;
}

MainPlayerBorrower::~MainPlayerBorrower()
{
    if (moneyLent)
    {
        LuaGame::SetPlayerMoney(previousMoney);
        --moneyLenders;
    }
    if (standInChanged)
    {
        EngineGame::SetPlayerVehicleStandIn(previousStandIn);
    }
}

std::int32_t MainPlayerBorrower::GetMoney() const
{
    int money = -1;
    return LuaGame::GetPlayerMoney(money) ? money : -1;
}
