// TransferMoneyWindow.cpp

#include "ui/TransferMoneyWindow.h"

#include "lua/LuaGame.h"
#include "objects/EngineTexts.h"

void TransferMoneyWindow::OpenFor(PlayerId playerId, const std::string& playerName)
{
    Open(EngineTexts::Format("ep_mp_TransferMoneyTo", {playerName}), "^ep_mp_Transfer^",
         [this, playerId](int amount)
         {
             if (transfer)
             {
                 transfer(playerId, amount);
             }
         });
}

std::string TransferMoneyWindow::Validate(std::string_view typed, int& value) const
{
    if (std::string error = NumberInputWindow::Validate(typed, value); !error.empty())
    {
        return error;
    }
    // this game's own money: the host's record of it is the same but for what is on its way
    int money = 0;
    return LuaGame::GetPlayerMoney(money) ? CheckAtMost(value, money, "ep_mp_NotEnoughMoney") : std::string();
}
