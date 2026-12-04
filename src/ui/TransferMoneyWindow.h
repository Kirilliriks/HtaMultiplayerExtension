// TransferMoneyWindow.h
//
// How much of this player's money to give another player (a script's transfer_money_window.open): the number window
// with the player's name in its text and Transfer for OK. It takes digits only, a whole number above 0 and at most
// the money this player has; then the transfer function asks the host to move it (the host checks it again against
// its own record).

#pragma once

#include "network/packets/PacketBase.h"
#include "ui/NumberInputWindow.h"

#include <functional>
#include <string>
#include <string_view>

class TransferMoneyWindow : public NumberInputWindow
{
public:
    // Asks the host to give amount of this player's money to playerId; false when not asked (logged).
    using TransferFunction = std::function<bool(PlayerId playerId, int amount)>;

    void SetTransfer(TransferFunction newTransfer) { transfer = std::move(newTransfer); }
    void OpenFor(PlayerId playerId, const std::string& playerName);

protected:
    std::string Validate(std::string_view typed, int& value) const override;

private:
    TransferFunction transfer;
};
