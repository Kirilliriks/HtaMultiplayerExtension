// NumberInputWindow.cpp

#include "ui/NumberInputWindow.h"

#include "logging/Log.h"
#include "objects/EngineTexts.h"
#include "objects/EngineWindow.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace
{
    // the window (numberinputwnd.xml)
    constexpr std::string_view TextName = "lblNumberText";
    constexpr std::string_view EditName = "editNumber";
    constexpr std::string_view StatusName = "lblNumberStatus";
    constexpr std::string_view OkName = "btnNumberOk";
    constexpr int OkId = 700121;
}

void NumberInputWindow::Open(std::string newText, std::string newOkCaption, AcceptFunction newAccepted)
{
    text = std::move(newText);
    okCaption = std::move(newOkCaption);
    accepted = std::move(newAccepted);
    ModalDialog::Open();
}

bool NumberInputWindow::OnClick(const EngineWindow* sender, int commandId)
{
    if (commandId != OkId || !IsShown() || sender != GetWindow())
    {
        return false;
    }
    const EngineWindow* const edit = GetWindow()->FindChild(EditName);
    const std::string_view typed = edit != nullptr ? edit->GetText() : std::string_view();
    int value = 0;
    if (const std::string error = Validate(typed, value); !error.empty())
    {
        Log::Write("number window: '{}' not taken ({})", typed, error);
        ShowStatus(error);
        return true;
    }
    const AcceptFunction accept = accepted;
    Close();
    if (accept)
    {
        accept(value);
    }
    return true;
}

std::string NumberInputWindow::CheckDigitsOnly(std::string_view typed)
{
    const bool digits = std::ranges::all_of(typed, [](char character) { return character >= '0' && character <= '9'; });
    return digits ? std::string() : std::string("ep_mp_NumberDigitsOnly");
}

std::string NumberInputWindow::CheckWholeNumberAbove0(std::string_view typed, int& value)
{
    const auto [end, error] = std::from_chars(typed.data(), typed.data() + typed.size(), value);
    if (typed.empty() || error != std::errc() || end != typed.data() + typed.size() || value <= 0)
    {
        return "ep_mp_NumberInvalid";
    }
    return {};
}

std::string NumberInputWindow::CheckAtMost(int value, int maximum, std::string_view errorId)
{
    return value <= maximum ? std::string() : std::string(errorId);
}

std::string NumberInputWindow::Validate(std::string_view typed, int& value) const
{
    if (std::string error = CheckDigitsOnly(typed); !error.empty())
    {
        return error;
    }
    return CheckWholeNumberAbove0(typed, value);
}

void NumberInputWindow::Fill()
{
    EngineWindow* const window = GetWindow();
    if (EngineWindow* const line = window->FindChild(TextName))
    {
        line->SetText(ResolveText(text));
    }
    if (EngineWindow* const edit = window->FindChild(EditName))
    {
        edit->SetText("");
    }
    ShowStatus({});
    if (EngineWindow* const ok = window->FindChild(OkName))
    {
        ok->SetText(ResolveText(okCaption));
    }
}

void NumberInputWindow::ShowStatus(std::string_view textId) const
{
    if (EngineWindow* const status = GetWindow()->FindChild(StatusName))
    {
        status->SetText(textId.empty() ? std::string() : EngineTexts::Get(textId));
    }
}
