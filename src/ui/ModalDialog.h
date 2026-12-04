// ModalDialog.h
//
// A modal dialog of the mod in the game's look, made from a layout of the extension's ui\ folder (EngineProtocol's
// CreateWindowFromLayout takes its 16_9 version on a 16:9 interface). A click out of it does nothing; Esc or its
// button 3 (Close, Cancel) closes it, as every game dialog.
// Open shows it at the start of the next frame, once none of the mod's dialogs is shown: the game's ShowWindow of a
// modal returns only when the modal's loop ends (the dialog closed), so a dialog's button may open the next one, and
// it opens after the first is gone, not inside its loop. The dialogs opened in one frame show one after another, in
// the order they were started.

#pragma once

#include "tools/EngineProtocolScheduler.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

class EngineWindow;

class ModalDialog
{
public:
    ModalDialog(const ModalDialog&) = delete;
    ModalDialog& operator=(const ModalDialog&) = delete;
    virtual ~ModalDialog();

    // scheduler: the mode's (one co-op mode at a time); layoutDirectory: the extension's ui\ folder, relative to the
    // game folder as the game's own layout paths are
    void Start(EngineProtocolScheduler& scheduler, const std::filesystem::path& layoutDirectory);

    void Open();
    void Close();
    bool IsShown() const;
    // shown, or to show at the next frame
    bool IsOpen() const { return wanted || IsShown(); }

    // A click of a button in it (WindowCommandEvent: the window that sent it, the button's id): true when the dialog
    // handled it.
    virtual bool OnClick([[maybe_unused]] const EngineWindow* sender, [[maybe_unused]] int commandId) { return false; }

protected:
    explicit ModalDialog(const char* layoutFile) : layoutFile(layoutFile) {}

    // "^id^": the mod's text of id (as a layout's caption writes one); any other text as it is
    static std::string ResolveText(std::string_view text);

    EngineWindow* GetWindow() const { return dialogWindow; }
    std::filesystem::path GetLayoutPath(const char* file) const { return layoutDirectory / file; }
    // Its window was made: when first needed, again for a new interface (a level's load makes the UI manager's
    // windows anew).
    virtual void OnCreated() {}
    // Right before each show: its texts and parts as this opening wants them.
    virtual void Fill() = 0;

private:
    static void ScheduleShow();
    static void ShowWanted();
    EngineWindow* Create();

    static inline std::vector<ModalDialog*> dialogs;  // every started one, in the order of Start
    static inline EngineProtocolScheduler* scheduler = nullptr;
    static inline EngineProtocolScheduler::Handle showTask = 0;
    static inline int showWaitFrames = 0;  // frames a wanted dialog waited for the one before to close
    static inline bool modalShowing = false;  // inside a dialog's ShowWindow: its modal loop runs

    const char* layoutFile;
    std::filesystem::path layoutDirectory;
    EngineWindow* dialogWindow = nullptr;
    int windowId = -1;
    bool wanted = false;  // to show at the next frame
    bool failed = false;  // its layout could not be opened (logged once, not tried again)
};
