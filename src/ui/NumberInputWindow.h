// NumberInputWindow.h
//
// A number to type (ui\numberinputwnd.xml): a text line above the field, OK with its own caption, Cancel. OK checks
// what was typed (Validate): a wrong one shows what is wrong under the field and keeps the window open; a good one
// closes it and goes to the window's accept function. The plain window takes any whole number above 0 (a script's
// number_window.open); a window for one purpose derives from it and adds its own checks to Validate, made of the
// Check... methods (TransferMoneyWindow: at most the player's money).

#pragma once

#include "ui/ModalDialog.h"

#include <functional>
#include <string>
#include <string_view>

class NumberInputWindow : public ModalDialog
{
public:
    using AcceptFunction = std::function<void(int value)>;

    NumberInputWindow() : ModalDialog("numberinputwnd.xml") {}

    // text: the line above the field; okCaption: the OK button's ("^id^": the mod's text of id); accepted: OK with a
    // number Validate took
    void Open(std::string newText, std::string newOkCaption, AcceptFunction newAccepted);

    bool OnClick(const EngineWindow* sender, int commandId) override;

protected:
    // The checks a Validate is made of: each the text id of what is wrong with the typed text, empty when it passes.
    // Digits only: a sign, a space, a letter is no number ("Input only numbers"); an empty text passes.
    static std::string CheckDigitsOnly(std::string_view text);
    // A whole number above 0 that an int holds, read into value.
    static std::string CheckWholeNumberAbove0(std::string_view text, int& value);
    // At most maximum; errorId otherwise.
    static std::string CheckAtMost(int value, int maximum, std::string_view errorId);

    // The typed text's number into value, or the text id of what is wrong. The plain window: digits only, a whole
    // number above 0.
    virtual std::string Validate(std::string_view typed, int& value) const;

    void Fill() override;

private:
    void ShowStatus(std::string_view textId) const;

    std::string text;
    std::string okCaption;
    AcceptFunction accepted;
};
