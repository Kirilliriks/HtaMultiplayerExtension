// Autosaves.h
//
// The co-op dedicated server's autosaves (coop-mode.toml's autosave keys), each a new save among the others
// as the save window writes one, titled by its kind (ep_mp_Autosave..., in the server's language); the oldest of a kind
// beyond max-autosaves are deleted, counted by their titles (a renamed save is the player's). One autosave may wait
// (Request) for a frame CoopMode finds right: no cutscene, not inside the level's tick.

#pragma once

#include <optional>
#include <string>

class Autosaves
{
public:
    enum class Kind
    {
        Timed,
        LocationExit,
        PlayerLeft,
        PlayerLost,
    };

    void SetMaximum(int maximumPerKind) { maximum = maximumPerKind; }

    // Written now (the caller made the level's truck the host-role player's first), then the oldest of its kind
    // deleted. False: not written.
    bool Save(Kind kind, const std::string& description);

    // To be written later (a newer request replaces one waiting).
    void Request(Kind kind, std::string description) { pending = Pending{kind, std::move(description)}; }
    bool IsPending() const { return pending.has_value(); }
    struct Pending
    {
        Kind kind = Kind::Timed;
        std::string description;
    };
    std::optional<Pending> TakePending() { return std::exchange(pending, std::nullopt); }
    void ForgetPending() { pending.reset(); }

    // The level's name as the game's level list has it (data\if\diz\levelinfo.xml fullName; else the level's own).
    static std::string GetLevelShownName(const std::string& level);
    // The kind of the autosave a save's title is (one of this server's language); none for any other title.
    static std::optional<Kind> GetKind(const std::string& description);

private:
    void DeleteOld(Kind kind) const;

    int maximum = 5;
    std::optional<Pending> pending;
};
