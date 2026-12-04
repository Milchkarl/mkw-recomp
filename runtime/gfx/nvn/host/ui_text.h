// Text the host shows the player (runtime/ui_text.c): one catalog, keyed by stable ids. The software keyboard reads it
// in the game's language (ui_text); the menu and the performance overlay read it in the menu language (menu_text).
#pragma once

typedef enum {
    // Software keyboard
    UI_SWKBD_DEFAULT_NAME,   // text the entry starts with when the game gives none, so a controller can confirm it
    // The on-screen number pad of a digits-only request (ui/menu/text_entry.cpp), in the menu language
    UI_KEYPAD_OK, UI_KEYPAD_CANCEL, UI_KEYPAD_DELETE,

    // Menu: window, tabs, bottom row. UI_MENU_FIRST..UI_MENU_LAST_ID carry English and Russian texts.
    UI_MENU_FIRST,
    UI_MENU_TITLE = UI_MENU_FIRST,
    UI_MENU_TAB_SCREEN, UI_MENU_TAB_SOUND, UI_MENU_TAB_CONTROLS, UI_MENU_TAB_GENERAL,
    UI_MENU_TAB_ADVANCED, UI_MENU_TAB_GRAPHICS,
    UI_MENU_CONTINUE, UI_MENU_QUIT,
    UI_MENU_RESTART,          // Restart game: the game ends as with Quit game and starts again (both menus)
    UI_MENU_ON, UI_MENU_OFF, UI_MENU_AUTO, UI_MENU_DEFAULT_MARK,      // "default" beside the default value
    UI_MENU_AFTER_RESTART,    // note on a setting that is read at start
    UI_MENU_SET_BY_ENV,       // note on a setting an environment variable fixes
    UI_MENU_SAVE_FAILED,
    UI_MENU_VERSION,          // "MKW Recomp %s, game %s": the port version and the game update, beside the title

    // Screen
    UI_MENU_FULLSCREEN, UI_MENU_FULLSCREEN_DESC,
    UI_MENU_WINDOW_SIZE, UI_MENU_WINDOW_SIZE_DESC,
    UI_MENU_RESOLUTION, UI_MENU_RESOLUTION_DESC, UI_MENU_RESOLUTION_ORIGINAL,
    UI_MENU_ASPECT, UI_MENU_ASPECT_DESC, UI_MENU_ASPECT_WINDOW,
    UI_MENU_HUD_POSITION, UI_MENU_HUD_POSITION_DESC, UI_MENU_HUD_POSITION_16X9, UI_MENU_HUD_POSITION_EDGES,
    UI_MENU_QUALITY, UI_MENU_QUALITY_DESC, UI_MENU_QUALITY_CUSTOM,
    UI_MENU_PRESENT, UI_MENU_PRESENT_DESC, UI_MENU_PRESENT_MAILBOX, UI_MENU_PRESENT_VSYNC, UI_MENU_PRESENT_IMMEDIATE,
    UI_MENU_PRESENT_IN_USE,   // "in use: %s" under the value when the swapchain got another mode than the setting
    UI_MENU_GPU, UI_MENU_GPU_DESC, UI_MENU_GPU_AUTO,
    UI_MENU_PERF_OVERLAY, UI_MENU_PERF_OVERLAY_DESC, UI_MENU_PERF_OFF, UI_MENU_PERF_FPS, UI_MENU_PERF_FULL,
    UI_PERF_LINE_FPS,
    UI_PERF_LINE_FPS_FG,   // the same with frame generation on: game frames / frames shown
    UI_MENU_FPS, UI_MENU_FPS_DESC, UI_MENU_FPS_AUTO,
    UI_MENU_FPS_LOCKED,   // the Frame rate row greyed out while a plugin locks the hacks (game.c fps_setting)
    UI_MENU_LOGIC_HZ, UI_MENU_LOGIC_HZ_DESC,   // values: 60 Hz..240 Hz
    UI_MENU_FRAMEGEN, UI_MENU_FRAMEGEN_DESC,   // values: UI_MENU_PERF_OFF, UI_MENU_FPS_AUTO, 2x..4x
    UI_MENU_FRAMEGEN_UNEVEN, UI_MENU_VRR, UI_MENU_VRR_DESC,
    UI_MENU_LOW_LATENCY, UI_MENU_LOW_LATENCY_DESC,
    UI_MENU_POWER_PROFILE, UI_MENU_POWER_PROFILE_DESC,
    UI_MENU_FG_ENGINE, UI_MENU_FG_ENGINE_DESC,   // values: the port's own, DLSS Frame Generation, FSR 3.1
    UI_MENU_REFLEX, UI_MENU_REFLEX_DESC,         // values: off, on, on + boost
    UI_MENU_REFLEX_BOOST,
    UI_MENU_TEMPORAL, UI_MENU_TEMPORAL_DESC,     // values: off (the game's own), DLSS, FSR 3.1
    UI_MENU_NOT_AVAILABLE,                       // note under the upscaler, frame generation engine and Reflex rows
    UI_MENU_VRAM_FULL,                           // note under the internal resolution: the GPU's memory is full
    UI_MENU_LIB_FETCHING,                        // the same rows while their library downloads: %s name, %d percent
    UI_MENU_LIB_FAILED,                          // the download failed: %s name, %s libs.py's message
    UI_MENU_LIB_READY,                           // downloaded by this run: %s name
    UI_MENU_TEMPORAL_QUALITY, UI_MENU_TEMPORAL_QUALITY_DESC,
    UI_MENU_TQ_NATIVE, UI_MENU_TQ_QUALITY, UI_MENU_TQ_BALANCED, UI_MENU_TQ_PERFORMANCE, UI_MENU_TQ_ULTRA,
    UI_MENU_DLSS_PRESET, UI_MENU_DLSS_PRESET_DESC, UI_MENU_DLSS_PRESET_DEFAULT,
    UI_MENU_CAS, UI_MENU_CAS_DESC,               // values: off, on
    UI_MENU_CAS_SHARPNESS, UI_MENU_CAS_SHARPNESS_DESC,
    UI_MENU_GRAPHICS,         // group heading over the picture rows
    UI_MENU_UPSCALER, UI_MENU_UPSCALER_DESC, UI_MENU_UPSCALER_FSR, UI_MENU_UPSCALER_BILINEAR,
    UI_MENU_PICTURE_FIT, UI_MENU_PICTURE_FIT_DESC, UI_MENU_PICTURE_FIT_KEEP, UI_MENU_PICTURE_FIT_STRETCH,
    UI_MENU_HDR, UI_MENU_HDR_DESC,   // values: UI_MENU_FPS_AUTO, UI_MENU_PERF_OFF
    UI_MENU_HDR_TONEMAP, UI_MENU_HDR_TONEMAP_DESC, UI_MENU_HDR_TONEMAP_VANILLA, UI_MENU_HDR_TONEMAP_PSYCHOV,
    UI_MENU_HDR_TONEMAP_MISSING,   // under it when renodx.py has not run
    UI_MENU_HDR_NEEDS_PSYCHOV,     // under peak and paper white while the tone mapper is the game's
    UI_MENU_HDR_PEAK, UI_MENU_HDR_PEAK_DESC, UI_MENU_HDR_WHITE, UI_MENU_HDR_WHITE_DESC,
    UI_MENU_HDR_NITS,   // a value of the two rows above: "%s nits"
    UI_MENU_SHARPNESS, UI_MENU_SHARPNESS_DESC,
    UI_MENU_SHARPNESS_FSR_ONLY,   // under Sharpness when the upscaler is not AMD FSR 1
    UI_MENU_GROUP_RESOLUTION, UI_MENU_GROUP_PERFORMANCE,   // the Graphics tab's group headings
    UI_MENU_AUTOSET, UI_MENU_AUTOSET_DESC, UI_MENU_AUTOSET_UNDO, UI_MENU_AUTOSET_UNDO_DESC,

    // Graphics
    UI_MENU_ANISO, UI_MENU_ANISO_DESC, UI_MENU_ANISO_GAME,
    UI_MENU_TEX_QUALITY, UI_MENU_TEX_QUALITY_DESC, UI_MENU_TEX_QUALITY_FULL, UI_MENU_TEX_QUALITY_HALF,
    UI_MENU_TEX_QUALITY_QUARTER,
    UI_MENU_DETAIL, UI_MENU_DETAIL_DESC, UI_MENU_DETAIL_LOW, UI_MENU_DETAIL_MEDIUM, UI_MENU_DETAIL_CONSOLE,
    UI_MENU_DETAIL_HIGH, UI_MENU_DETAIL_ULTRA,
    UI_MENU_SHADOW, UI_MENU_SHADOW_DESC,

    // Hacks
    UI_MENU_TAB_HACKS, UI_MENU_HACKS_WARNING,
    UI_MENU_HACKS_LOCKED,                        // a Hacks row greyed out while a plugin locks them (lock.c)
    UI_MENU_TURBO, UI_MENU_TURBO_DESC, UI_MENU_TURBO_HOLD, UI_MENU_TURBO_TOGGLE, UI_MENU_TURBO_SPEED,
    UI_MENU_TURBO_SPEED_DESC, UI_MENU_SKIP_MOVIES, UI_MENU_SKIP_MOVIES_DESC, UI_MENU_SEED, UI_MENU_SEED_DESC,
    UI_MENU_UNLOCK_ALL, UI_MENU_UNLOCK_ALL_DESC, UI_MENU_QUICK_RACE, UI_MENU_QUICK_RACE_DESC, UI_MENU_QUICK_RACE_TT,
    UI_MENU_QUICK_RACE_GP, UI_MENU_QUICK_RACE_FREE, UI_MENU_FREEZE_KEYS, UI_MENU_FREEZE_KEYS_DESC,
    UI_MENU_HACK_PAD, UI_MENU_HACK_PAD_DESC, UI_MENU_HACK_PAD_MINUS, UI_MENU_HACK_PAD_LSTICK,
    UI_MENU_CLASSIC_GP, UI_MENU_CLASSIC_GP_DESC, UI_MENU_CLASSIC_VS, UI_MENU_CLASSIC_VS_DESC,

    // Game
    UI_MENU_GAME_LANG, UI_MENU_GAME_LANG_DESC, UI_MENU_GAME_LANG_AUTO,
    UI_MENU_OPERATION_MODE, UI_MENU_OPERATION_MODE_DESC, UI_MENU_MODE_DOCKED, UI_MENU_MODE_HANDHELD,
    UI_MENU_LAN, UI_MENU_LAN_DESC, UI_MENU_LAN_NET, UI_MENU_LAN_NET_DESC,

    // Sound
    UI_MENU_VOLUME, UI_MENU_VOLUME_DESC,
    UI_MENU_SPEAKERS, UI_MENU_SPEAKERS_DESC, UI_MENU_SPEAKERS_STEREO, UI_MENU_SPEAKERS_51,   // and UI_MENU_FPS_AUTO
    UI_MENU_BACKGROUND_MUTE, UI_MENU_BACKGROUND_MUTE_DESC, UI_MENU_MUTE, UI_MENU_MUTE_DESC,

    // Controls
    UI_MENU_MOTION, UI_MENU_MOTION_DESC,
    UI_MENU_RUMBLE_STRENGTH, UI_MENU_RUMBLE_STRENGTH_DESC,
    UI_MENU_RUMBLE_CURVE, UI_MENU_RUMBLE_CURVE_DESC,
    UI_MENU_RUMBLE_TRIGGERS, UI_MENU_RUMBLE_TRIGGERS_DESC,
    UI_MENU_RENHDRUM, UI_MENU_RENHDRUM_DESC,     // MKW_RENHDRUM (input/renhdrum_host_win.c), Windows only
    UI_MENU_PAD_LAYOUT, UI_MENU_PAD_LAYOUT_DESC, UI_MENU_PAD_LAYOUT_AUTO, UI_MENU_PAD_LAYOUT_NINTENDO,
    UI_MENU_PAD_LAYOUT_XBOX, UI_MENU_PAD_LAYOUT_IN_USE,
    UI_MENU_KEYBOARD_MOUSE, UI_MENU_KEYBOARD_MOUSE_DESC,
    UI_MENU_MOUSE_SENS, UI_MENU_MOUSE_SENS_DESC,
    UI_MENU_STICK_DEADZONE, UI_MENU_STICK_DEADZONE_DESC,
    UI_MENU_SWITCH2, UI_MENU_SWITCH2_DESC,
    UI_MENU_DSU, UI_MENU_DSU_DESC,   // Cemuhook / DSU motion (input/dsu.c)
    UI_MENU_JOYCON_COMBINE, UI_MENU_JOYCON_COMBINE_DESC,   // MKW_JOYCON_COMBINE (gfx_window_sdl.c), at the next start
    UI_MENU_PAD_P2, UI_MENU_PAD_P2_DESC,   // MKW_PAD_P2 (input.c), live
    UI_MENU_BUTTON_ICONS, UI_MENU_BUTTON_ICONS_DESC, UI_MENU_ICONS_NINTENDO, UI_MENU_ICONS_XBOX,
    UI_MENU_ICONS_PLAYSTATION, UI_MENU_ICONS_KEYBOARD, UI_MENU_ICONS_IN_USE,   // "in use: %s"
    UI_MENU_MENU_SHORTCUT, UI_MENU_MENU_SHORTCUT_DESC, UI_MENU_SHORTCUT_MINUS_PLUS, UI_MENU_SHORTCUT_GUIDE,
    UI_MENU_SHORTCUT_STEAM_NOTE, UI_MENU_MENU_TOUCHPAD, UI_MENU_MENU_TOUCHPAD_DESC,
    // Controls tab: racing wheels (ui/menu/wheel_page.cpp, input/wheel.c)
    UI_MENU_WHEEL, UI_MENU_WHEEL_DEVICE_DESC, UI_MENU_WHEEL_LIVE, UI_MENU_WHEEL_PEDALS_LIVE, UI_MENU_WHEEL_NOT_SET,
    UI_MENU_WHEEL_FFB_YES, UI_MENU_WHEEL_FFB_NO, UI_MENU_WHEEL_NO_FFB, UI_MENU_WHEEL_ON, UI_MENU_WHEEL_ON_DESC,
    UI_MENU_WHEEL_CALIBRATE,
    UI_MENU_WHEEL_CALIBRATE_DESC, UI_MENU_WHEEL_CAL_REST, UI_MENU_WHEEL_CAL_THROTTLE, UI_MENU_WHEEL_CAL_BRAKE,
    UI_MENU_WHEEL_CAL_CLUTCH, UI_MENU_WHEEL_CAL_PADDLE_R, UI_MENU_WHEEL_CAL_PADDLE_L, UI_MENU_WHEEL_CAL_BTN_A,
    UI_MENU_WHEEL_CAL_BTN_B, UI_MENU_WHEEL_CAL_BTN_PLUS, UI_MENU_WHEEL_BUTTONS_HELD,
    UI_MENU_WHEEL_BUTTONS_HELD_DESC, UI_MENU_WHEEL_AXES, UI_MENU_WHEEL_AXES_DESC, UI_MENU_WHEEL_USES,
    UI_MENU_WHEEL_CAL_DONE,
    UI_MENU_WHEEL_CAL_NONE, UI_MENU_WHEEL_CAL_AXIS, UI_MENU_WHEEL_CAL_BUTTON, UI_MENU_WHEEL_NEXT,
    UI_MENU_WHEEL_SKIP, UI_MENU_WHEEL_CANCEL, UI_MENU_WHEEL_STEERING, UI_MENU_WHEEL_RANGE, UI_MENU_WHEEL_RANGE_DESC,
    UI_MENU_WHEEL_LOCK, UI_MENU_WHEEL_LOCK_DESC, UI_MENU_WHEEL_DZ_IN, UI_MENU_WHEEL_DZ_IN_DESC, UI_MENU_WHEEL_LINEARITY,
    UI_MENU_WHEEL_LINEARITY_DESC, UI_MENU_WHEEL_INVERT, UI_MENU_WHEEL_INVERT_DESC, UI_MENU_WHEEL_PEDALS,
    UI_MENU_WHEEL_THROTTLE_ON, UI_MENU_WHEEL_THROTTLE_ON_DESC, UI_MENU_WHEEL_THROTTLE_PULSE,
    UI_MENU_WHEEL_THROTTLE_PULSE_DESC, UI_MENU_WHEEL_BRAKE_ON, UI_MENU_WHEEL_BRAKE_ON_DESC, UI_MENU_WHEEL_CLUTCH,
    UI_MENU_WHEEL_CLUTCH_DESC, UI_MENU_WHEEL_PADDLE_RIGHT, UI_MENU_WHEEL_PADDLE_LEFT, UI_MENU_WHEEL_PADDLE_DESC,
    UI_MENU_WHEEL_ACT_NONE, UI_MENU_WHEEL_ACT_DRIFT, UI_MENU_WHEEL_ACT_ITEM, UI_MENU_WHEEL_ACT_BRAKE,
    UI_MENU_WHEEL_ACT_ACCEL, UI_MENU_WHEEL_FFB_GROUP, UI_MENU_WHEEL_FFB_ON, UI_MENU_WHEEL_FFB_ON_DESC,
    UI_MENU_WHEEL_FFB, UI_MENU_WHEEL_FFB_DESC, UI_MENU_WHEEL_FFB_SPRING, UI_MENU_WHEEL_FFB_SPRING_DESC,
    UI_MENU_WHEEL_FFB_ROAD, UI_MENU_WHEEL_FFB_ROAD_DESC, UI_MENU_WHEEL_FFB_BUMPS, UI_MENU_WHEEL_FFB_BUMPS_DESC,
    UI_MENU_WHEEL_FFB_RUMBLE, UI_MENU_WHEEL_FFB_RUMBLE_DESC, UI_MENU_WHEEL_FFB_SOFTLOCK,
    UI_MENU_WHEEL_FFB_SOFTLOCK_DESC, UI_MENU_WHEEL_FFB_INVERT, UI_MENU_WHEEL_FFB_INVERT_DESC,

    // Controls tab: the remapping rows (ui/menu/binds_page.cpp)
    UI_BINDS_HELP, UI_BINDS_COL_KEY1, UI_BINDS_COL_KEY2, UI_BINDS_COL_PAD,
    UI_BINDS_GROUP_BUTTONS, UI_BINDS_GROUP_MOVE, UI_BINDS_GROUP_CAMERA,
    UI_BINDS_PRESS_KEY,       // "Press a key or mouse button for %s"
    UI_BINDS_PRESS_PAD,       // "Press a controller button for %s"
    UI_BINDS_CANCEL_HINT,     // "Esc cancels, or wait %d s"
    UI_BINDS_TAKEN,           // "%s was taken from %s": the key, the action that lost it
    UI_BINDS_SWAPPED,         // "%s swapped with %s": the two actions
    UI_NOTICE_PADS_MISSING,   // "%d players need a controller each: %d connected" (ov_input.c, controller applet)
    // Controller batteries (input/input_power.c): the Controls tab's rows, the start screen and the low battery notice
    UI_MENU_PADS,             // group heading over the players' rows
    UI_MENU_PAD_PLAYER,       // "Player %d: %s": the player and the controller's name
    UI_MENU_PAD_BATTERY_DESC, UI_MENU_PADS_NONE,
    UI_MENU_PAD_MOVE_DESC,    // a controller's row that can trade places with the player before
    UI_POWER_LOW, UI_POWER_MEDIUM, UI_POWER_HIGH,   // a coarse band: a Switch 2 controller's voltage over Bluetooth, an Xbox pad's sysfs level on xone
    UI_POWER_CHARGING, UI_POWER_CHARGED, UI_POWER_WIRED, UI_POWER_UNKNOWN,
    UI_NOTICE_BATTERY_LOW,    // "Player %d's controller is running out of battery (%s)"
    UI_BINDS_RESET, UI_BINDS_RESET_DESC,
    // the actions, in action order (input_map.h B_A .. B_SR_DOWN)
    UI_BIND_A, UI_BIND_B, UI_BIND_X, UI_BIND_Y, UI_BIND_LCLICK, UI_BIND_RCLICK, UI_BIND_L, UI_BIND_R, UI_BIND_ZL,
    UI_BIND_ZR, UI_BIND_PLUS, UI_BIND_MINUS, UI_BIND_LEFT, UI_BIND_UP, UI_BIND_RIGHT, UI_BIND_DOWN,
    UI_BIND_LSTICK_LEFT, UI_BIND_LSTICK_UP, UI_BIND_LSTICK_RIGHT, UI_BIND_LSTICK_DOWN,
    UI_BIND_RSTICK_LEFT, UI_BIND_RSTICK_UP, UI_BIND_RSTICK_RIGHT, UI_BIND_RSTICK_DOWN, UI_BIND_MUTE,
    // what an action does in the world, in action order up to Minus
    UI_BIND_DESC_A, UI_BIND_DESC_B, UI_BIND_DESC_X, UI_BIND_DESC_Y, UI_BIND_DESC_LCLICK, UI_BIND_DESC_RCLICK,
    UI_BIND_DESC_L, UI_BIND_DESC_R, UI_BIND_DESC_ZL, UI_BIND_DESC_ZR, UI_BIND_DESC_PLUS, UI_BIND_DESC_MINUS,
    UI_BIND_DESC_DPAD, UI_BIND_DESC_MOVE, UI_BIND_DESC_CAMERA, UI_BIND_DESC_MUTE,
    // key names, in key id order KEY_SPACE .. KEY_PAGEDOWN (letters, digits, F keys and punctuation show as themselves)
    UI_KEY_SPACE, UI_KEY_TAB, UI_KEY_LSHIFT, UI_KEY_LCTRL, UI_KEY_UP, UI_KEY_DOWN, UI_KEY_LEFT, UI_KEY_RIGHT,
    UI_KEY_MOUSE_L, UI_KEY_MOUSE_R, UI_KEY_MOUSE_M, UI_KEY_MOUSE_X1, UI_KEY_MOUSE_X2,
    UI_KEY_ENTER, UI_KEY_BACKSPACE, UI_KEY_RSHIFT, UI_KEY_RCTRL, UI_KEY_LALT, UI_KEY_CAPSLOCK, UI_KEY_INSERT,
    UI_KEY_DELETE, UI_KEY_HOME, UI_KEY_END, UI_KEY_PAGEUP, UI_KEY_PAGEDOWN,
    UI_KEY_NUM_FMT,           // "Num %s": a numpad key
    // gamepad buttons, in pad id order PAD_SOUTH .. PAD_ZR, then the PlayStation face labels
    UI_PAD_SOUTH, UI_PAD_EAST, UI_PAD_WEST, UI_PAD_NORTH, UI_PAD_LSTICK, UI_PAD_RSTICK, UI_PAD_L, UI_PAD_R,
    UI_PAD_START, UI_PAD_BACK, UI_PAD_DPAD_LEFT, UI_PAD_DPAD_UP, UI_PAD_DPAD_RIGHT, UI_PAD_DPAD_DOWN, UI_PAD_ZL,
    UI_PAD_ZR,
    UI_PAD_CROSS, UI_PAD_CIRCLE, UI_PAD_SQUARE, UI_PAD_TRIANGLE,

    // Menu tab
    UI_MENU_MENU_LANG, UI_MENU_MENU_LANG_DESC, UI_MENU_MENU_LANG_AUTO,

    // Language names, each in its own language and the same in every row (game language and menu language lists)
    UI_MENU_LANGNAME_EN, UI_MENU_LANGNAME_JA, UI_MENU_LANGNAME_FR, UI_MENU_LANGNAME_DE, UI_MENU_LANGNAME_IT,
    UI_MENU_LANGNAME_ES, UI_MENU_LANGNAME_NL, UI_MENU_LANGNAME_PT, UI_MENU_LANGNAME_PT_BR, UI_MENU_LANGNAME_RU,
    UI_MENU_LANGNAME_ZH_HANS, UI_MENU_LANGNAME_ZH_HANT, UI_MENU_LANGNAME_KO,
    // menu languages the game does not ship (its texts then in es for ca, gl, eu; rebuilt in tr; in English for pl, uk)
    UI_MENU_LANGNAME_ES_419, UI_MENU_LANGNAME_CA, UI_MENU_LANGNAME_GL, UI_MENU_LANGNAME_EU, UI_MENU_LANGNAME_PL,
    UI_MENU_LANGNAME_TR, UI_MENU_LANGNAME_UK,
    // game language added by update 1.7.0 (Polish came in 1.5.0): offered when the RomFS ships its Mals folder
    UI_MENU_LANGNAME_TH,
    // menu languages the game does not ship (its texts rebuilt over the English)
    UI_MENU_LANGNAME_VI, UI_MENU_LANGNAME_ID, UI_MENU_LANGNAME_AR, UI_MENU_LANGNAME_HI,
    UI_MENU_LANGNAME_LAST = UI_MENU_LANGNAME_HI,

    // Advanced
    UI_MENU_ADV_WARNING,
    UI_MENU_GROUP_SCHED, UI_MENU_GROUP_SHADERS, UI_MENU_GROUP_TEXMEM, UI_MENU_GROUP_FIXES, UI_MENU_GROUP_VULKAN,
    UI_MENU_GROUP_DIAG,
    UI_MENU_ASYNC_PREEMPT, UI_MENU_ASYNC_PREEMPT_DESC, UI_MENU_PREEMPT_OFF, UI_MENU_PREEMPT_ON,
    UI_MENU_PREEMPT_INHERIT,
    UI_MENU_REPLAY_ASYNC, UI_MENU_REPLAY_ASYNC_DESC,
    UI_MENU_FREE_CORES, UI_MENU_FREE_CORES_DESC,
    UI_MENU_TIMER_1MS, UI_MENU_TIMER_1MS_DESC,
    UI_MENU_PIPE_WAIT, UI_MENU_PIPE_WAIT_DESC, UI_MENU_PIPE_WAIT_DEFAULT, UI_MENU_PIPE_WAIT_DRAW,
    UI_MENU_PIPE_SKIP, UI_MENU_PIPE_SKIP_DESC, UI_MENU_PIPE_SKIP_STRICT, UI_MENU_PIPE_SKIP_ANY,
    UI_MENU_PIPE_SKIP_FULLSCREEN,
    UI_MENU_PIPE_PREBUILD, UI_MENU_PIPE_PREBUILD_DESC,
    UI_MENU_GPL, UI_MENU_GPL_DESC,
    UI_MENU_ASTC, UI_MENU_ASTC_DESC, UI_MENU_ASTC_AUTO, UI_MENU_ASTC_GPU, UI_MENU_ASTC_NATIVE, UI_MENU_ASTC_CPU,
    UI_MENU_MEMORY, UI_MENU_MEMORY_DESC, UI_MENU_MEMORY_AUTO, UI_MENU_MEMORY_IMPORT, UI_MENU_MEMORY_MIRROR,
    UI_MENU_MEMORY_VERIFY,
    UI_MENU_TEX_ALIAS, UI_MENU_TEX_ALIAS_DESC,
    UI_MENU_FIX_C0, UI_MENU_FIX_C0_DESC,
    UI_MENU_FIX_ZERO, UI_MENU_FIX_ZERO_DESC,
    UI_MENU_BIND_SKIP, UI_MENU_BIND_SKIP_DESC,
    UI_MENU_SHADER_MEMO, UI_MENU_SHADER_MEMO_DESC,
    UI_MENU_PIPE_MEMO, UI_MENU_PIPE_MEMO_DESC,
    UI_MENU_TEX_MEMO, UI_MENU_TEX_MEMO_DESC,
    UI_MENU_DESC_TEMPLATE, UI_MENU_DESC_TEMPLATE_DESC,
    UI_MENU_PUSH_SKIP, UI_MENU_PUSH_SKIP_DESC,
    UI_MENU_SPLIT_DRAWS, UI_MENU_SPLIT_DRAWS_DESC,
    UI_MENU_VK_VALIDATION, UI_MENU_VK_VALIDATION_DESC, UI_MENU_VK_VALIDATION_MISSING,
    UI_MENU_VK_DYN_VERTEX, UI_MENU_VK_DYN_VERTEX_DESC,
    UI_MENU_VK_SUBGROUP_PIN, UI_MENU_VK_SUBGROUP_PIN_DESC,
    UI_MENU_TRACE, UI_MENU_TRACE_DESC,
    UI_MENU_FLIGHT, UI_MENU_FLIGHT_DESC,
    UI_MENU_FLIGHT_SPIKE_MS, UI_MENU_FLIGHT_SPIKE_MS_DESC,
    UI_MENU_INPUT_RECORD, UI_MENU_INPUT_RECORD_DESC,
    UI_MENU_OPEN_LOG, UI_MENU_OPEN_LOG_DESC,
    UI_MENU_COPY_INFO, UI_MENU_COPY_INFO_DESC, UI_MENU_COPY_INFO_DONE,
    UI_MENU_ACTION_FAILED,    // beside a button whose action did not work (no clipboard, no folder)
    UI_MENU_RESET, UI_MENU_RESET_DESC, UI_MENU_RESET_CONFIRM, UI_MENU_RESET_YES, UI_MENU_RESET_NO,

    // Performance overlay
    UI_MENU_OV_FPS, UI_MENU_OV_FRAME_MS, UI_MENU_OV_GAME_PCT, UI_MENU_OV_MAX_MS,
    UI_MENU_OV_GPU, UI_MENU_OV_CPU, UI_MENU_OV_RAM, UI_MENU_OV_VRAM, UI_MENU_OV_NONE,
    UI_MENU_OV_REPLAY, UI_MENU_OV_GPU_TIME, UI_MENU_OV_PIPE_WAIT, UI_MENU_OV_TEX_UPLOADS,
    UI_MENU_OV_MAIN_CPU, UI_MENU_OV_RENDER_CPU, UI_MENU_OV_SLOW, UI_MENU_OV_PER_MIN,
    // number formats of the overlay's cells (printf, one number each)
    UI_MENU_OV_FMT_PCT, UI_MENU_OV_FMT_TEMP, UI_MENU_OV_FMT_POWER, UI_MENU_OV_FMT_MHZ, UI_MENU_OV_FMT_GB,
    UI_MENU_OV_FMT_GB_OF, UI_MENU_OV_GAME_GB, UI_MENU_OV_FMT_MS, UI_MENU_OV_PER_FRAME,
    // the picture lines: window and game image sizes, the scaling to the window and presentation
    UI_MENU_OV_WINDOW, UI_MENU_OV_OUTPUT, UI_MENU_OV_INTERNAL, UI_MENU_OV_SCALING, UI_MENU_OV_PRESENT,
    UI_MENU_OV_FMT_SIZE,      // "%ux%u"
    UI_MENU_OV_FMT_FSR,       // "AMD FSR 1, sharpness %d%%"
    UI_MENU_OV_SCALE_NONE, UI_MENU_OV_SCALE_BILINEAR,
    UI_MENU_OV_UPSCALER,      // the overlay's row of the AI upscaler (DLSS, FSR 3.1)
    UI_MENU_OV_FMT_UPSCALE,   // "%s %ux%u -> %ux%u": engine, the 3D size it took, its picture
    UI_MENU_OV_FMT_3D_PCT,    // "3D %.0f%%": over the graph of the 3D height as a share of the picture's
    UI_MENU_OV_DEFAULT,       // "default": after the DLSS model NVIDIA's default picks
    UI_MENU_OV_REQUESTED,     // "requested": after the DLSS model the game asks for (a driver override may differ)

    // Start screen (ui/launcher/launcher.cpp)
    UI_LAUNCH_SUBTITLE, UI_LAUNCH_PLAY, UI_LAUNCH_SETTINGS, UI_LAUNCH_FILES, UI_LAUNCH_QUIT, UI_LAUNCH_BACK,
    UI_LAUNCH_FILES_READY, UI_LAUNCH_FILES_MISSING, UI_LAUNCH_FILES_FOLDER, UI_LAUNCH_FILES_HELP,
    UI_LAUNCH_PICK_GAME_DIR, UI_LAUNCH_GAME_DIR_HELP, UI_LAUNCH_GAME_DIR_INVALID, UI_LAUNCH_GAME_DIR_INVALID_WIN32,
    UI_LAUNCH_NO_TOOLS, UI_LAUNCH_SOURCE, UI_LAUNCH_PICK, UI_LAUNCH_PICK_NUP, UI_LAUNCH_ROMFS_MODE, UI_LAUNCH_ROMFS_COPY,
    UI_LAUNCH_ROMFS_LINK, UI_LAUNCH_SETUP, UI_LAUNCH_SETUP_AGAIN, UI_LAUNCH_CANCEL, UI_LAUNCH_SETUP_DONE,
    UI_LAUNCH_SETUP_FAILED,   // "Set up failed: %s"
    // why it failed, by prepare.py's "error <code> <detail>" code (launcher_setup.cpp): "%s" is the detail (a folder,
    // a build id, a file count or the failing tool's English message); STOPPED, CANCELLED and NO_SETUP have none
    UI_SETUP_ERR_SOURCE, UI_SETUP_ERR_NOGAME, UI_SETUP_ERR_ENCRYPTED, UI_SETUP_ERR_VERSION, UI_SETUP_ERR_ROMFS,
    UI_SETUP_ERR_FAILED, UI_SETUP_ERR_IO, UI_SETUP_ERR_STOPPED, UI_SETUP_ERR_CANCELLED, UI_SETUP_ERR_NO_SETUP,
    UI_SETUP_ERR_MOVED,   // "... %s": the last setup's game files folder, no longer there (#188)
    UI_SETUP_ERR_MISMATCH,   // "... %s": which version the RomFS and exefs/main are (#315)
    // the setup's steps (tools/prepare/prepare.py STEPS), and the mark of one an earlier setup already did
    UI_LAUNCH_STEP_CHECK, UI_LAUNCH_STEP_EXEFS, UI_LAUNCH_STEP_ROMFS, UI_LAUNCH_STEP_GENERATE, UI_LAUNCH_STEP_COMPILE,
    UI_LAUNCH_STEP_SHADERS, UI_LAUNCH_STEP_WARM, UI_LAUNCH_STEP_CLEANUP, UI_LAUNCH_STEP_KEPT,
    UI_LAUNCH_SHORTCUT, UI_LAUNCH_SHORTCUT_DONE, UI_LAUNCH_SHORTCUT_FAILED,   // DONE: "... %s" (the shortcut's path)
    // the Mods page (ui/launcher/mods.cpp): CONFIRM and CODE_BUILD take %s (the mod's name, the build id)
    UI_LAUNCH_MODS, UI_LAUNCH_MODS_EMPTY, UI_MOD_IMPORT_ZIP, UI_MOD_IMPORT_FOLDER, UI_MOD_NAME, UI_MOD_IMPORT,
    UI_MOD_DELETE, UI_MOD_CONFIRM, UI_MOD_ROMFS, UI_MOD_ROMFS_1, UI_MOD_CODE_BUILD,
    UI_MOD_CODE_PORT, UI_MOD_CODE_SWITCHES, UI_MOD_CODE_SWITCH_1, UI_MOD_MERGING, UI_MOD_CONFLICTS, UI_MOD_VANILLA, UI_MOD_IMPORTED, UI_MOD_RESOLVE, UI_MOD_OK,
    UI_MOD_ERR_LAYOUT, UI_MOD_ERR_NAME, UI_MOD_ERR_IO, UI_MOD_ERR_NOPORT, UI_MOD_ERR_NOGAME,
    UI_MOD_VARIANTS, UI_MOD_ERR_BIG, UI_MOD_ERR_UNPACK,
    // the GameBanana tab (ui/launcher/mods_browse.cpp): BY "%s" (author), LICENSE "%s", INSTALL "%s" (file name),
    // CONFIRM "%s ... %s" (file, author), PAGE "%d ... %d", ERROR "%s" (what failed), RATED "%s" (content ratings)
    UI_MOD_TAB_INSTALLED, UI_MOD_TAB_FIND, UI_GB_NOTE, UI_GB_SEARCH, UI_GB_SORT_DOWNLOADS, UI_GB_SORT_NEW,
    UI_GB_SORT_LIKES, UI_GB_LOADING, UI_GB_NONE, UI_GB_BY, UI_GB_LICENSE, UI_GB_OPEN, UI_GB_INSTALL, UI_GB_CONFIRM,
    UI_GB_UNSAFE, UI_GB_PAGE, UI_GB_ERROR, UI_GB_RATED, UI_GB_MATURE, UI_GB_MATURE_OBFUSCATE,
    UI_GB_MATURE_SHOW, UI_MOD_WARN_GRAPHICS, UI_MOD_WARN_SHADERS, UI_MOD_PLUGIN, UI_MOD_OPTIONS, UI_MOD_NO_OPTIONS,
    UI_MOD_CODE_REBUILD, UI_MOD_RISK, UI_MOD_RISK_ACK,
    // the update (ui/launcher/launcher_update.cpp): UPDATE "... %s ... %d MB" (tag, size), FETCHING "... %s" (tag),
    // FAILED "... %s" (why), UPDATED "... %s" (tag); the Menu tab's switch
    UI_LAUNCH_UPDATE_FETCHING, UI_LAUNCH_UPDATE_FAILED, UI_LAUNCH_UPDATED,
    // the update card (TITLE: the release; DETAIL: the version in use and the download's MB) and the main page's rows
    UI_LAUNCH_UPDATE_TITLE, UI_LAUNCH_UPDATE_DETAIL, UI_LAUNCH_UPDATE_NOW, UI_LAUNCH_WHATS_NEW, UI_LAUNCH_RETRY,
    // the update set up beside the version played: PREPARING "... %s ..." (tag), PREPARED "%s ..." (tag), RESTART the
    // button, PREPARE_FAILED "... %s ..." (why; the new version's start sets it up instead)
    UI_LAUNCH_UPDATE_PREPARING, UI_LAUNCH_UPDATE_PREPARED, UI_LAUNCH_UPDATE_RESTART, UI_LAUNCH_UPDATE_PREPARE_FAILED,
    UI_LAUNCH_FILES_READY_AS, UI_LAUNCH_PAD, UI_LAUNCH_PAD_NONE, UI_LAUNCH_CONFIGURE, UI_LAUNCH_SHORTCUT_ASK,
    UI_LAUNCH_SHORTCUT_MAKE, UI_LAUNCH_NOT_NOW, UI_LAUNCH_KEYS,
    UI_LAUNCH_SETTINGS_NOTE,   // beside the Settings title: changes save at once and apply when the game starts
    // the Game files page: the setup's steps (INSTALLS_TO: "... %s", the game folder) and what a setup installed
    UI_LAUNCH_NO_SOURCE, UI_LAUNCH_ROMFS_COPY_NOTE, UI_LAUNCH_ROMFS_LINK_NOTE, UI_LAUNCH_INSTALLS_TO,
    UI_LAUNCH_INFO_VERSION, UI_LAUNCH_INFO_PORT, UI_LAUNCH_INFO_ROMFS, UI_LAUNCH_ROMFS_COPIED, UI_LAUNCH_ROMFS_LINKED,
    UI_LAUNCH_OPEN_FOLDER, UI_LAUNCH_SETUP_AGAIN_HINT,
    // the Tools page (BACKUP_NOTE: the player's name; BACKUP_DONE: the zip; VERSION, UNDO_ROW, UNDO_ASK: a version;
    // FAILED: why)
    UI_LAUNCH_TOOLS, UI_TOOLS_SAVES, UI_TOOLS_BACKUP, UI_TOOLS_BACKUP_NOTE, UI_TOOLS_BACKUP_DONE, UI_TOOLS_BACKUP_BUTTON,
    UI_TOOLS_SAVES_FOLDERS, UI_TOOLS_OPEN_SAVES, UI_TOOLS_OPEN_BACKUPS, UI_TOOLS_SHORTCUTS, UI_TOOLS_STEAM,
    UI_TOOLS_STEAM_NOTE, UI_TOOLS_ADD, UI_TOOLS_STEAM_DONE, UI_TOOLS_STEAM_RESTART,
    UI_TOOLS_STEAM_PARTIAL, UI_TOOLS_STEAM_PARTIAL_RESTART, UI_TOOLS_STEAM_NONE, UI_TOOLS_UPDATES,
    UI_TOOLS_VERSION, UI_TOOLS_CHECK, UI_TOOLS_CHECKING, UI_TOOLS_UPDATE_CURRENT, UI_TOOLS_UNDO_ROW, UI_TOOLS_UNDO_NOTE,
    UI_TOOLS_UNDO,
    UI_TOOLS_UNDO_ASK, UI_TOOLS_PROBLEMS, UI_TOOLS_REPORT, UI_TOOLS_REPORT_NOTE, UI_TOOLS_REPORT_BUTTON,
    UI_TOOLS_REPORT_COPIED, UI_TOOLS_LOGS, UI_TOOLS_FAILED,
    UI_LAUNCH_NO_GAME_DATA,   // the start screen's lower right: the player brings the game, the port ships none
    // the last run's end (ui/launcher/launcher_lastrun.cpp): KNOWN "... #%d ..." (issue), FIXED "... %s ..." (tag),
    // OPEN "... #%d" (issue): the buttons open the issue or the bug form
    UI_LAUNCH_LASTRUN_KNOWN, UI_LAUNCH_LASTRUN_FIXED, UI_LAUNCH_LASTRUN_CRASH, UI_LAUNCH_LASTRUN_OPEN,
    UI_LAUNCH_LASTRUN_REPORT, UI_LAUNCH_LASTRUN_DISMISS,
    UI_MENU_UPDATE_CHECK, UI_MENU_UPDATE_CHECK_DESC,
    UI_MENU_DISCORD, UI_MENU_DISCORD_DESC,   // Discord Rich Presence (core/presence/presence.c)
    // the Profiles page (ui/launcher/launcher_players.cpp): PLAYER "...: %s" (the main page's row, the name),
    // CONFIRM "... %s ..." (the name)
    UI_LAUNCH_PLAYERS, UI_PLAYER_NOTE, UI_PLAYER_NAME_HINT, UI_PLAYER_CHOOSE, UI_PLAYER_CHOSEN,
    UI_PLAYER_NEW, UI_PLAYER_REMOVE, UI_PLAYER_CONFIRM, UI_PLAYER_FAILED,
    UI_SETUP_ERR_SPACE,   // "... %s ...": what the setup needs and what is free, where (tools/prepare/gamecopy.py)
    // General tab: the start screen at start (launcher.cpp console_start), its choices after Automatic
    UI_MENU_START_SCREEN, UI_MENU_START_SCREEN_DESC, UI_MENU_START_ALWAYS, UI_MENU_START_SKIP,
    // the game files the setup left are not where it left them (launcher.cpp files_gone): the state line, and under it
    // HELP "... %s ..." (where they were)
    UI_LAUNCH_FILES_GONE, UI_LAUNCH_FILES_GONE_HELP,
    // the setup's copies found in the usual places (launcher.cpp found_copies): the list's title, the line while it
    // looks, and the kind of a loose copy
    UI_LAUNCH_FOUND, UI_LAUNCH_FOUND_SEARCHING, UI_LAUNCH_FOUND_FOLDER,
    // no GPU here can run the game (launcher.cpp gpu_bad, vk_gpu_check.h): the warning, then one line per GPU: OLD "%s:
    // ... %s ..." (name, what its driver offers), EXT "%s ... %s ... %s" (name, what it offers, the missing extension),
    // QUEUE and SKIPPED "%s" (name), SOFTWARE "... %s ..." (the CPU renderer's name); NO_DRIVER with no Vulkan at all;
    // HELP what to install (HELP_WIN on Windows, where Mesa and the Linux releases mean nothing)
    UI_LAUNCH_GPU_NONE, UI_LAUNCH_GPU_OLD, UI_LAUNCH_GPU_EXT, UI_LAUNCH_GPU_QUEUE, UI_LAUNCH_GPU_SKIPPED,
    UI_LAUNCH_GPU_SOFTWARE, UI_LAUNCH_GPU_NO_DRIVER, UI_LAUNCH_GPU_HELP, UI_LAUNCH_GPU_HELP_WIN,
    // the start screen's own file browser (launcher_browse.cpp): pick the folder shown, a folder with nothing to show,
    // one that cannot be listed
    UI_BROWSE_USE, UI_BROWSE_EMPTY, UI_BROWSE_UNREADABLE,
    // the native start screen's smaller pages (ui/pages: setup, update, profiles, whats_new, about, tools): their
    // header titles, the welcome of a first run, Rename, and the About and What's new pages' own lines (What's new: the
    // link to every release, a release card's marks, the line while the releases are asked for and when none is known);
    // CREDIT_* name who made what
    UI_PAGE_ABOUT, UI_PAGE_DONE, UI_SETUP_WELCOME, UI_PLAYER_RENAME,
    UI_ABOUT_NOT_AFFILIATED, UI_ABOUT_LICENCES, UI_ABOUT_LICENCE_FILES, UI_ABOUT_CREDITS, UI_ABOUT_CREDIT_RECOMP,
    UI_ABOUT_CREDIT_UI,
    UI_WHATS_NEW_ALL, UI_WHATS_NEW_THIS, UI_WHATS_NEW_UNRELEASED, UI_WHATS_NEW_PRERELEASE, UI_WHATS_NEW_LOADING,
    UI_WHATS_NEW_EMPTY,
    // the native start screen's home (ui/pages/home/home.cpp): the Get Mods tile, a tile's Ready and Needs attention marks,
    // the update tile's New, the dock's Window (out of fullscreen); and the shell's toast when a mod's pages faulted
    UI_HOME_GET_MODS, UI_HOME_READY, UI_HOME_ATTENTION, UI_HOME_NEW, UI_HOME_WINDOW, UI_SHELL_MOD_FAULT,
    // the native Mods page (ui/pages/mods/mods_view.cpp): its filters, a line's Update button and Code mark, its
    // hints, and a mod's details
    UI_MODS_FILTER_ALL, UI_MODS_FILTER_UPDATES, UI_MODS_FILTER_NONE, UI_MODS_RESTART, UI_MODS_UPDATE, UI_MODS_CODE,
    UI_MODS_THEME, UI_MODS_THEME_NOW,
    UI_MODS_HINT_TOGGLE, UI_MODS_ALL_OFF, UI_MODS_ALL_ON, UI_MODS_ENABLED, UI_MODS_ABOUT, UI_MODS_CONTENTS,
    // the native Get Mods page (ui/pages/get_mods/get_mods_view.cpp): a mod's sections, the pager's buttons, the blurred
    // pictures' note, the order's label, and the install's card and result (the rest are the older tab's UI_GB_*)
    UI_GB_FILES, UI_GB_DESCRIPTION, UI_GB_PREV, UI_GB_NEXT, UI_GB_BLURRED, UI_GB_SORT, UI_GB_DOWNLOADING,
    UI_GB_INSTALLING, UI_GB_INSTALLED, UI_GB_FAILED,
    // the native in-game overlay (ui/overlay/overlay_view.cpp): its Game tab, the tile that goes back to the game and
    // the tile's mark, the line under the question before Quit game, and the note over the Mods tab's list
    UI_OVERLAY_GAME, UI_OVERLAY_BACK_TO_GAME, UI_OVERLAY_IN_GAME, UI_OVERLAY_QUIT_BODY, UI_OVERLAY_MODS_NOTE,
    // the two answers of that question when a start screen started the game: the game alone ends and the start
    // screen comes back, or everything ends
    UI_OVERLAY_CLOSE_GAME, UI_OVERLAY_QUIT_APP,
    // the line under the question before Restart game
    UI_OVERLAY_RESTART_BODY,
    // an address a mod asked to open in the browser and the system could not (ui/shell/view/shell_feed.cpp): the card's
    // title over the address, and its button that puts the address on the clipboard
    UI_SHELL_URL_TITLE, UI_SHELL_URL_COPY,
    // the native UI's file explorer (ui/pages/explorer/explorer.cpp): the path row, the columns, the footer's button that opens
    // the folder in the system's file manager, why a list is empty, the places, the hints, and what each pick asks for
    UI_EXPL_UP, UI_EXPL_GO, UI_EXPL_PATH_TITLE, UI_EXPL_PLACES, UI_EXPL_COL_NAME, UI_EXPL_COL_MODIFIED, UI_EXPL_COL_SIZE,
    UI_EXPL_OPEN_SYSTEM, UI_EXPL_EMPTY_FOLDER, UI_EXPL_EMPTY_HIDDEN, UI_EXPL_DENIED, UI_EXPL_MISSING, UI_EXPL_NOT_FOUND,
    UI_EXPL_TRUNCATED, UI_EXPL_FOLDER_ONLY, UI_EXPL_HOME, UI_EXPL_DOWNLOADS, UI_EXPL_DESKTOP, UI_EXPL_DOCUMENTS, UI_EXPL_STEAM,
    UI_EXPL_ROOT, UI_EXPL_COMPUTER, UI_EXPL_DRIVE, UI_EXPL_REMOVABLE, UI_EXPL_NETWORK, UI_EXPL_FREE, UI_EXPL_HINT_PLACES,
    UI_EXPL_HINT_LIST, UI_EXPL_HINT_ALL, UI_EXPL_HINT_FEWER, UI_EXPL_HINT_USE, UI_EXPL_HINT_SYSTEM, UI_EXPL_NOTE_ZIP,
    UI_EXPL_NOTE_FOLDER, UI_EXPL_NOTE_GAME, UI_EXPL_NOTE_CONTENT,
    // a mod's details (ui/pages/mods/mods_view.cpp) from what GameBanana said of it when it was installed
    UI_MODS_VERSION, UI_MODS_CATEGORY, UI_MODS_INSTALLED_FILE, UI_MODS_INSTALLED_ON, UI_MODS_LIKES, UI_MODS_DOWNLOADS,
    UI_MODS_VIEWS,
    // which start screen and menu (settings_tabs.cpp tab_general, mkw.ini [ui] shell: the classic one or the new one),
    // the new one's theme and contrast, and the classic start screen's card that offers the new one (launcher.cpp)
    UI_MENU_SHELL, UI_MENU_SHELL_DESC, UI_MENU_SHELL_CLASSIC, UI_MENU_SHELL_NATIVE, UI_MENU_UI_THEME,
    UI_MENU_UI_THEME_DESC, UI_MENU_THEME_LIGHT, UI_MENU_THEME_DARK, UI_MENU_UI_CONTRAST, UI_MENU_UI_CONTRAST_DESC,
    UI_MENU_CONTRAST_LOW, UI_MENU_CONTRAST_NORMAL, UI_MENU_CONTRAST_HIGH, UI_MENU_CONTRAST_HIGHER,
    UI_LAUNCH_NEWUI_TITLE, UI_LAUNCH_NEWUI_BODY, UI_LAUNCH_NEWUI_TRY,
    UI_MENU_LAST_ID = UI_LAUNCH_NEWUI_TRY,
    UI_TEXT_COUNT
} UiTextId;

// UTF-8 text for id in the language of ov_language(); English when the catalog has no row for that language.
const char *ui_text(UiTextId id);
// The same for an explicit catalog language ("en", "ja", "fr", "de", "it", "es", "nl", "pt", "pt-BR", "ru",
// "zh-Hans", "zh-Hant", "ko", "es-419", "ca", "gl", "eu", "pl", "tr", "uk", "th", "vi", "id", "ar",
// "hi"); an empty entry gives the English text.
const char *ui_text_in(const char *lang, UiTextId id);
// 1 when the row of lang has its own text for id (no fallback to English), for the probe.
int ui_text_defined(const char *lang, UiTextId id);
// The catalog language for a Switch language code ("en-GB" -> "en", "zh-CN" -> "zh-Hans", ...).
const char *ui_text_lang(const char *switch_code);

// Menu text: ui_text_in(menu_lang(), id). The menu language is MKW_MENU_LANG (a catalog language); unset, the system
// UI language when the catalog has it, else English. Follows a live change of the setting.
const char *menu_text(UiTextId id);
const char *menu_lang(void);
