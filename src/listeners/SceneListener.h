// SceneListener.h
//
// The level's trigger scripts, for SceneManager (TriggerScriptEvent / TriggerScriptFinishedEvent):
//  - recording (host): every script run is reported (TakeEvents) with the vehicles the script
//    created, so that the clients can run the same script;
//  - blocking (client): a fired trigger does not run its script, it goes back to waiting as if
//    it had - except the ones Run asks for (the host ran them);
//  - deferring (a dedicated server's lobby): the same, each such trigger kept (TakeDeferred) to be
//    fired again once the players are in;
//  - the story teller (client): while a script Run asked for runs, the game's player truck
//    (Lua GetPlayerVehicle) is this game's copy of the caravan's story teller's truck
//    (SetStoryVehicle), so a cutscene moves the truck it moves on the host, not the own one;
//  - the game's player truck a script moved (the story teller's copy, a personal run's player's truck, by more than
//    MovedTruckDistance): the moved truck handler is told at the script's end, before this game's next driving of
//    its copies (its player's game runs the same script later: what it sent before is older than the move);
//  - the message boxes (MessageBoxEvent; Lua SpawnMessageBox: a travel prompt) a script shows:
//    host: none opens (nobody reads the server's game), the message box asker answers it (the
//    story teller's player), the answers are reported with the run; client: a script Run asked
//    for shows none, it gets the host's answers (Run's) in their order;
//  - personal triggers (WrappedTrigger::IsPersonal), each one player's own: one this game fires itself runs nothing
//    while connected - a client reports it (personalFired: the host runs it for this player), the host keeps it for
//    a player whose game fires it (personalObserved). The host's run of it for one player is PersonalScriptRuns';
//    what it activates or deactivates of the personal triggers (TriggerActivationEvent) is that player's own,
//    reported with the run (ServerPersonalTriggers). A client runs the host's run of its own personal trigger (Run
//    personal) on its own truck;
//  - a paused script (host, EngineGame::SetScriptPausing): the asker's PauseScriptAnswer pauses the script at its box
//    while the server's game goes on, its run kept by PausedScripts until it goes on with the answer; the run is
//    reported once it ends, with every answer. A shared trigger fired again while a run of it waits runs nothing.

#pragma once

#include "listeners/EngineListener.h"
#include "listeners/ScriptRun.h"

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

class SceneListener : public EngineListener
{
public:
    struct Events
    {
        std::vector<ScriptRun> runs;              // while recording every run, else the requested ones
        std::map<std::string, unsigned> blocked;  // trigger name -> scripts not run
        // trigger name -> the game event that fired it last: a personal trigger this game fired, which ran nothing
        // (client: for the host)
        std::map<std::string, std::int32_t> personalFired;
        // host: personal triggers a script that was no personal run activated or deactivated
        std::vector<std::string> levelActivations;
        // host: a personal trigger this game fired by an object's event (an object in its location): run for the
        // player whose truck that is (ServerPersonalTriggers::AcceptObserved)
        struct ObservedFire
        {
            std::string triggerName;
            int eventObjectId = -1;
            std::int32_t eventId = -1;
        };
        std::vector<ObservedFire> personalObserved;
    };

    // A message box's answer when the host's gave none, and the host's when nobody answered: the
    // boxes' "no".
    static constexpr std::int8_t NoAnswer = 2;
    static constexpr std::int8_t YesAnswer = 1;

    // host: the asker's answer that ends the script at its message box, with a Lua error, as if it had
    // not fired: no run is reported, and the trigger can fire again (the engine takes the script away
    // from a trigger whose script raised an error, and a script's own deactivation would stay). The
    // script's lines before its box have run, in this game only.
    static constexpr std::int8_t EndScriptAnswer = -2;
    // host: the asker's answer that pauses the script at its message box (ScriptMessageBox::pauseKey not 0) until
    // PausedScripts::Resume(pauseKey, answer).
    static constexpr std::int8_t PauseScriptAnswer = -3;

    // A message box a script shows, for the asker.
    struct ScriptMessageBox
    {
        std::int32_t messageId = 0;
        bool pause = false;           // the script's
        int triggerObjectId = -1;
        int eventObjectId = -1;       // what fired it (TriggerScriptEvent): what entered its location
        int personalPlayer = -1;      // a personal trigger's run for this player: it answers
        std::vector<std::int8_t> answers;  // this run's earlier boxes' answers, in their order
        int pauseKey = 0;             // host: not 0: the script can pause here (PauseScriptAnswer), Resume's key
    };

    // host: answers a message box a script shows; the script waits for it. None: NoAnswer.
    using MessageBoxAsker = std::function<std::int8_t(const ScriptMessageBox& box)>;
    static void SetMessageBoxAsker(MessageBoxAsker asker);
    // A level's trigger script this game reports or was asked to run is running on this thread.
    static bool IsScriptRunning() { return !runningScripts.empty(); }
    // A personal trigger's script runs on this thread for one player: host, a PersonalScriptRuns run; client, the
    // host's run of this player's own.
    static bool IsPersonalScriptRunning();

    // A script moved the game's player truck while it ran (object id: a player's puppet, a client's copy of the story
    // teller's truck; not the game's own truck), told as the script ends: personal, a personal trigger's run for that
    // truck's player; from, where the truck stood as the script started. Game thread.
    static constexpr float MovedTruckDistance = 1.0f;
    using MovedTruckHandler = std::function<void(int truckId, bool personal, const Vector3& from)>;
    static void SetMovedTruckHandler(MovedTruckHandler handler);
    // The game moved that truck itself while a script runs (host: off a building the script placed on it): the running
    // scripts take its new place as where it stood, so the move is not theirs. Game thread.
    static void NoteTruckPlaced(int truckId);
    // host: a camera item or a line a script gives the cinematic, not in a personal run (those are the run's own):
    // the shared cutscene's, as it is given (before it acts). Game thread.
    using SharedCutsceneCallHandler = std::function<void(const CutsceneCalls& call)>;
    static void SetSharedCutsceneCallHandler(SharedCutsceneCallHandler handler);

    // Registers the events. False when they are not available (logged).
    bool Start();

    static void SetRecording(bool recording);

    // Stays until set again or Forget (a level load: the main menu's triggers must run). A client
    // sets it right at the load of the host's level, before the level's first trigger update
    // (a trigger of timeout 0, like a level's intro cinematic, fires there).
    static void SetBlocking(bool blocking);

    // Game thread: the trigger (object id) runs its script on its next update, as if its events
    // had fired, also while blocking; its script may create allowedVehicles although vehicle
    // creation is blocked; the message boxes it shows are not shown, they answer messageBoxAnswers
    // (in their order; NoAnswer once they are used up). False when that object is not a trigger.
    // personal: the host's run of this player's own personal trigger (on the own truck).
    static bool Run(int triggerObjectId, std::vector<std::string> allowedVehicles,
                    std::vector<std::int8_t> messageBoxAnswers = {}, bool personal = false);

    // client: this game's copy of the caravan's story teller's truck (its puppet; object id), the
    // player's truck for the host's scripts while they run (EngineGame::SetPlayerVehicleStandIn);
    // -1: the own truck (this player tells the story, or no copy).
    static void SetStoryVehicle(int objectId);

    // host: while deferring, a fired trigger runs no script; it is kept, in the order they fired
    // (TakeDeferred: their object ids, each once), to be fired again (EngineTrigger::Fire).
    static void SetDeferring(bool deferring);
    // ... the ones kept so far (object ids), left kept.
    static std::vector<int> GetDeferred();

    // host: the trigger's next run answers its first message boxes these answers, in their order, without asking
    // anybody (reported with the run, as any): the players' answers to an earlier run of it that ended at its box
    // (EndScriptAnswer). Game thread.
    static void AnswerNextRun(int triggerObjectId, std::vector<std::int8_t> answers);
    static std::vector<int> TakeDeferred();

    // What happened since the last call.
    static Events TakeEvents();

    // A level is being loaded: the game deletes its triggers (the deferred ones, the personal runs asked for and the
    // paused scripts are forgotten) and its vehicles (the story vehicle is the own truck again). Nothing is blocked
    // until SetBlocking(true) again.
    static void Forget();

private:
    struct RequestedRun
    {
        std::vector<std::string> allowedVehicles;  // by name
        std::vector<std::int8_t> messageBoxAnswers;
        bool personal = false;
    };

    EventResult OnTriggerScript(const TriggerScriptEvent& event);
    void OnTriggerScriptFinished(const TriggerScriptFinishedEvent& event);
    EventResult OnMessageBox(MessageBoxEvent& event);
    EventResult OnTriggerActivation(const TriggerActivationEvent& event);
    EventResult OnScriptCinematic(const ScriptCinematicEvent& event);
    static bool IsBlocking();
    // the run goes on the running stack: a personal run with its player's truck, money and variables, the game's
    // player truck's place noted (a start or a resume)
    static void BeginRun(RunningScript running, std::string_view triggerName);
    // whether the script moved the game's player truck since playerTruckPlace (the moved truck handler told so)
    static bool CheckMovedTruck(const RunningScript& running);
    // host: a run paused at its box, parked with what it did so far
    static void ParkRun(RunningScript running, const TriggerScriptFinishedEvent& event, bool movedPlayerTruck);

    static inline thread_local std::vector<RunningScript> runningScripts;

    static inline std::mutex mutex;  // everything below; never held while a script runs
    static inline bool recording = false;
    static inline bool blocking = false;
    static inline int storyVehicleId = -1;
    static inline std::map<int, RequestedRun> requestedRuns;  // by object id
    static inline std::map<int, std::vector<std::int8_t>> answeredRuns;  // AnswerNextRun, by object id
    static inline MessageBoxAsker messageBoxAsker;
    static inline MovedTruckHandler movedTruckHandler;  // game thread only
    static inline SharedCutsceneCallHandler sharedCutsceneCallHandler;  // game thread only
    static inline bool deferring = false;
    static inline std::vector<int> deferredTriggers;  // by object id
    static inline Events events;
};
