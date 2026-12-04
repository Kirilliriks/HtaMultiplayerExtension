// MainPlayerBorrower.h
//
// The main player - the truck the game's scripts, cutscenes and routines take as the player's
// (EngineGame::SetPlayerVehicleStandIn) and, when given, the player's money - lent to another truck
// while the object lives: for a routine the game binds to the player run for that truck (the host's
// workshop repair of a client's puppet with the client's money), a script run on the story teller's
// truck, a save that keeps the level's own truck. The destructor gives both back as they were.
// While money is lent, IsLendingMoney: the money's changes are the routine's, not the player's (the
// reward listener lets them through).
//
//     MainPlayerBorrower borrower(clientTruckId, clientMoney);
//     if (borrower.IsBorrowed() && RunTheGamesRoutine()) taken = clientMoney - borrower.GetMoney();

#pragma once

#include <cstdint>
#include <optional>

class MainPlayerBorrower
{
public:
    // vehicleObjectId: the truck that takes the player's place (-1: the player's own); money: the
    // player's money meanwhile (nothing: the player's own).
    explicit MainPlayerBorrower(int vehicleObjectId, std::optional<std::int32_t> money = std::nullopt);
    ~MainPlayerBorrower();
    MainPlayerBorrower(const MainPlayerBorrower&) = delete;
    MainPlayerBorrower& operator=(const MainPlayerBorrower&) = delete;

    // False: the truck could not take the player's place, or the money given could not be lent (logged); nothing
    // was changed.
    bool IsBorrowed() const { return borrowed; }
    // The player's money now (while money is lent: the lent money, as the game left it); -1 unknown.
    std::int32_t GetMoney() const;
    // Some borrower lends the player's money now.
    static bool IsLendingMoney() { return moneyLenders > 0; }

private:
    int previousStandIn = -1;
    std::int32_t previousMoney = -1;
    bool borrowed = false;
    bool standInChanged = false;
    bool moneyLent = false;
    static inline int moneyLenders = 0;
};
