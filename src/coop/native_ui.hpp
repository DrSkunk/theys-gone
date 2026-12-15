#pragma once
#include "session.hpp"
#include "ue.hpp"

#include <string>
#include <vector>

namespace coop::ui {

struct Command {
    session::Action action;
    size_t index = 0;
};

// Native Days Gone menus: a CO-OP row on the title menu, a CO-OP category in the pause menu, the session
// pages rendered into the game's own widgets, and HUD notifications for session events.
void Configure(bool trace);
bool ProbeRuntimeUi();
// Invoke the game's Continue action only when the title menu visibly offers it as the first row.
bool ContinueTitle();
// Closes an open title CO-OP menu and continues the latest save, as START GAME does.
bool StartFromTitle();
// Before the original ProcessEvent; true swallows the event (the game never sees it).
bool BeforeEvent(ue::UObject* obj, ue::UObject* fn, void* parms);
// After the original ProcessEvent.
void AfterEvent(ue::UObject* obj, ue::UObject* fn);
// Once per mod tick on the game thread.
void Update(double now, const session::View& view, const session::EventLog& log);
std::vector<Command> TakeCommands();
// The page the open CO-OP menu shows (Root when closed).
session::Page CurrentPage();
bool MenuOpen();
// The title menu's main page is showing (no world is in play).
bool TitleMenuShown();
// Whether the warning widget reports visible; this does not detect an overlay covering it.
bool TitleWarningWidgetVisible();
// A host save was adopted: an already built title menu gets the game's CONTINUE / LOAD GAME rows back.
void TitleSavesChanged();
// While held, the title menu ignores every row but CO-OP (a former guest's sandbox is about to release).
void HoldTitleMenu(bool hold);
// Shows a native HUD notification; false when no HUD is available (title menu, loading).
bool Notify(const std::string& title, const std::string& body);
// Shows an objective through the game's own HUD: its objective tracker, else the "new objective" callout.
// Returns which one was used, or null when neither is available.
const char* ShowObjective(ue::UObject* context, const std::string& title, const std::string& text);
// Writes the texts of the last ShowObjective back into the tracker; the game otherwise restores its own.
bool KeepObjective(std::string* state = nullptr);
// Hides the HUD objective tracker's current objective.
bool HideObjective();
// Calls a function that returns only a text value and converts it (the engine's string buffer is leaked,
// so call it on changes, not every tick). Empty on failure.
std::string CallText(ue::UObject* object, const char* function);
// A centred HUD caption above the native interact prompt; empty hides it.
void Hint(const std::string& text);

} // namespace coop::ui
