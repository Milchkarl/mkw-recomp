// The start screen's decisions that are not drawing (shell_launch.cpp): what Play does before the game starts, and
// what the start does before and after the window opens. One copy of what the classic ui/launcher/launcher.cpp has
// three times inline (its main page's Play, console_start's skip and the main loop's play-after-setup) with the same
// checks in the same order; that file stays as it was.
#pragma once

namespace shell {

enum class Play : unsigned char {
    NotReady, // the game files are not set up, or not where the setup left them: nothing was done
    Setup,    // a code mod changed: the setup builds the game code first and LaunchTick says when to start
    Start,    // the mods are merged and the player's save is copied when the mods changed: start the game
};

// Once, first: the executable's folder, whether the previous run installed an update (its files are removed in the
// background) and whether the game files were set up by another version. shot: a screenshot run
// (MKW_LAUNCHER_SHOT): no start skipped, no update check, no last run, as in the classic one.
void LaunchInit(bool shot);
const char *LaunchExeDir();
bool LaunchTools();              // the setup's tools are beside the executable
const char *LaunchUpdatedTag();  // the release the previous run installed, "" when none

void LaunchSetRomfs(const char *romfs);
void LaunchSetExefs(const char *exefs);
// The game files the setup left that are not there now, or nullptr (checked at most once a second; logged when it
// changes).
const char *LaunchFilesGone();
bool LaunchReady(); // set up and where the setup left them: Play can go

// Before the window: MKW_START_SCREEN says to skip the start screen (always, or started by Steam's Big Picture or
// Gaming Mode) and nothing needs the player (files missing or gone, a setup to run again, a code mod to build, the
// last run's fatal error, View / Select held): Play's work is done here and true means "start the game".
// wants_page: something asked for a page at start (a 1-Click link): never skipped.
bool LaunchConsoleStart(bool wants_page);
// The window could not open: true when the game can start anyway (SDL's video started and the files are there).
bool LaunchWithoutWindow();

// After the window opened: registers the mkw-recomp: links, starts the setup again after an update (true: show the
// setup page) or else the update check, the last run's reading and the search for copies.
bool LaunchStartWork();
// The page to show first instead of the home, or nullptr: "setup" when the game files are missing or gone.
const char *LaunchFirstPage();

// The one Play sequence.
Play LaunchPlay();
// Every frame: the paths a finished setup wrote are read again, and the setup Play started is followed. True once,
// when it ended well: the game code is built, the mods are merged, start the game.
bool LaunchTick();

} // namespace shell
