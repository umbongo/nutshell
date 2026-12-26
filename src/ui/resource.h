#ifndef NUTSHELL_RESOURCE_H
#define NUTSHELL_RESOURCE_H

#define APP_VERSION        "1.3.51"
#define APP_VERSION_BINARY  1,3,51,0

#define IDI_APPICON         100
#define IDD_SESSION_MANAGER 101
#define IDR_FONT_INTER      200
#define IDR_FONT_INTER_BOLD 201
#define IDR_ACORN_PNG       202

/* Menu bar command IDs */
#define IDM_FILE_NEW_SESSION  2001
#define IDM_FILE_CONNECT      2002
#define IDM_FILE_DISCONNECT   2003
#define IDM_FILE_LOG_START    2004
#define IDM_FILE_LOG_STOP     2005
#define IDM_FILE_SAVE_AI      2007
#define IDM_FILE_CLOSE_TAB    2008  /* File > Close Tab (Ctrl+Shift+W) */
#define IDM_FILE_EXIT         2006
#define IDM_EDIT_COPY         2010
#define IDM_EDIT_PASTE        2011
#define IDM_EDIT_SELECT_ALL   2012
#define IDM_EDIT_SETTINGS     2013
#define IDM_EDIT_RESET_MODES  2014  /* Edit > Reset Terminal Modes: the way out of a stuck mouse or full-screen state */
#define IDM_VIEW_AI_CHAT      2020
#define IDM_VIEW_FULLSCREEN   2021
#define IDM_VIEW_AI_UNDOCK    2022
#define IDM_VIEW_AI_LEVEL_BASE 2023 /* View > AI Approval: 2023..2026 = Read..Critical */
#define IDM_VIEW_AI_AUTO      2027  /* View > AI Approval > Auto-approve */
#define IDM_HELP_GUIDE        2029
#define IDM_ABOUT             2030
#define IDM_HELP_MARK_ISSUE   2031  /* Help > Mark Issue (Ctrl+Shift+M): snapshot + recorder dump */
#define IDM_HELP_LOG_FOLDER   2032  /* Help > Open Debug Log Folder */
#define IDM_HELP_SHORTCUTS    2033  /* Help > Keyboard Shortcuts... (the cheat sheet) */

/* Edit > Send Key: write a key the app or Windows keeps for itself straight
 * to the active session (special-keys spec, section 4A). F1..F12 are
 * consecutive: IDM_SENDKEY_F1 + n is F(n+1). */
#define IDM_SENDKEY_F1           2040  /* .. 2051 = F12 */
#define IDM_SENDKEY_F12          2051
#define IDM_SENDKEY_PGUP         2052
#define IDM_SENDKEY_PGDN         2053
#define IDM_SENDKEY_CTRL_V       2054
#define IDM_SENDKEY_SHIFT_INSERT 2055
#define IDM_SENDKEY_CTRL_EQUALS  2056
#define IDM_SENDKEY_CTRL_MINUS   2057
#define IDM_SENDKEY_RAW_NEXT     2058  /* one-shot: next key bypasses every shortcut */
#define IDM_SENDKEY_ALT_NEXT     2059  /* one-shot: next key gets the Alt (ESC) prefix */

/* Session list panel */
#define IDC_LIST_SESSIONS   1000
#define IDC_BTN_NEW         1001
#define IDC_BTN_EDIT        1002
#define IDC_BTN_DELETE      1003

/* Connection form */
#define IDC_EDIT_NAME       1010
#define IDC_EDIT_HOST       1011
#define IDC_EDIT_PORT       1012
#define IDC_EDIT_USER       1013
#define IDC_COMBO_AUTH      1014
#define IDC_EDIT_PASS       1015
#define IDC_STATIC_KEY      1016
#define IDC_EDIT_KEYPATH    1017
#define IDC_BTN_SAVE        1018
#define IDC_BTN_BROWSE_KEY  1019
#define IDC_EDIT_AI_NOTES   1020
#define IDC_COMBO_PLATFORM  1021
#define IDC_COMBO_KIND      1022  /* Session type: SSH / Telnet / Local shell */
#define IDC_STATIC_SHELL    1023
#define IDC_EDIT_SHELL      1024
#define IDC_STATIC_HOST     1025
#define IDC_STATIC_PORT     1026
#define IDC_STATIC_USER     1027
#define IDC_STATIC_AUTH     1028
#define IDC_STATIC_PASS     1029
#define IDC_STATIC_ANCHOR   1030  /* Resize: top-anchor mode (SSH only) */
#define IDC_COMBO_ANCHOR    1031
#define IDC_STATIC_RUN_AS   1032  /* Run as: Normal or Administrator (local shell only) */
#define IDC_RUN_NORMAL      1033
#define IDC_RUN_ADMIN       1034

/* Inline command approval buttons (in chat_listview → WM_COMMAND to chat panel) */
#define IDC_CMD_APPROVE_BASE 3000  /* 3000..3015 for up to 16 commands */
#define IDC_CMD_DENY_BASE    3020  /* 3020..3035 for up to 16 commands */
#define IDC_CMD_APPROVE_ALL  3040
#define IDC_AUTO_APPROVE     3041
#define IDC_ACTIVITY_RETRY   3042  /* Retry link in activity indicator */
#define IDC_CHATLIST_PASTE   3043  /* Right-click paste from chat listview */
#define IDC_CMD_EXPAND_ALL   3044  /* Expand collapsed command list */
#define IDC_CMD_APPROVE_SEL  3045  /* Approve selected (ticked) commands */
#define IDC_CMD_CANCEL_ALL   3046  /* Cancel (deny) all pending commands */
#define IDC_CMD_DETAIL       3047  /* Open the command details popup; lParam = ChatMsgItem id */
#define IDC_CMD_SETTINGS_UNDO 3048 /* Undo click on a "Settings changed" row; lParam = ChatMsgItem id */
#define IDC_CMD_TOGGLE_BASE  3050  /* 3050..3059 for up to 10 command tickboxes */
#define IDC_AI_SEARCH_COMBO  3061  /* Settings: search engine dropdown */
#define IDC_AI_SEARCH_URL    3062  /* Settings: custom search URL edit */
#define IDC_AI_MAX_RESULTS   3063  /* Settings: max search results */
#define IDC_AI_WEB_FETCH     3064  /* Settings: permit web fetch checkbox */
#define IDC_AI_MD_RENDER     3066  /* Settings: render AI markdown checkbox */
#define IDC_AUTOCONNECT_CHECK 3067 /* Settings: auto-connect at startup checkbox */
#define IDC_AUTOCONNECT_COMBO 3068 /* Settings: auto-connect session dropdown */
#define IDC_SETTINGS_NAV       3069 /* Settings: category nav listbox */
#define IDC_AI_CONTEXT_LINES   3070 /* Settings: max terminal lines sent to AI */
#define IDC_PASTE_CONFIRM      3071 /* Settings: confirm before pasting checkbox */
#define IDC_SESSION_MGR_STARTUP 3072 /* Settings: open Session Manager at startup checkbox */
#define IDC_AI_POLICY_ALLOWED    3073 /* Settings: policy ceiling for new sessions */
#define IDC_AI_POLICY_AUTO       3076 /* Settings: "Auto-approve by default" tickbox */
#define IDC_AI_TOOL_TIMEOUT      3077 /* Settings: tool approval card timeout, seconds */
#define IDC_AI_TOOL_ROUNDS       3078 /* Settings: automatic tool rounds before a tool call asks */
#define IDC_AI_RUNCMD_MODE       3079 /* Settings: "Commands as tool calls" combo (Automatic, On, Off) */
#define IDC_CHAT_THINKING_MODE 3074 /* a click cycled the Thinking display; lParam = the new ThinkPref (chat_listview -> chat panel) */

/* The chat panel's own id block (4xxx, with ai_chat_internal.h's IDC_CHAT_*): */
#define IDC_CHAT_HELD_VIEW     4050 /* SendMessage, list -> panel, before a held tip: lParam = ClvHeldQuery*; the panel fills in how its strip looks */
#define IDC_CHAT_HELD_CLEAR    4051 /* the list hid the held tip (posted): the panel clears the key's halo */
#define IDC_CHAT_HELD_TICK     4052 /* a click on a held command's tickbox; lParam = its level (chat_listview -> chat panel pulses that key) */

/* Settings > Debugging (spec 2026-10-17-debug-logging-design.md section 9) */
#define IDC_DBG_ENABLE           3080 /* "Enable debugging" tickbox */
#define IDC_DBG_LEVEL_BASE       3081 /* 3081..3086: one level combo per category, DlogCat order */
#define IDC_DBG_RECORDER         3087 /* "Keep detail for issue marks, at" tickbox */
#define IDC_DBG_RECORDER_LEVEL   3088 /* the recorder's level combo */
#define IDC_DBG_SCREENSHOT       3089 /* "Save a screenshot with each issue mark" tickbox */
#define IDC_DBG_CONTENT          3090 /* "Include terminal content" tickbox */
#define IDC_DBG_FOLDER           3091 /* log folder edit */
#define IDC_DBG_BROWSE           3092 /* folder picker button */
#define IDC_DBG_OPEN             3093 /* open the folder in Explorer */
#define IDC_DBG_MAX_FILE         3094 /* Max file size (MB) */
#define IDC_DBG_MAX_TOTAL        3095 /* Keep at most (MB) */
#define IDC_DBG_CURRENT          3096 /* Current log file (read-only) */
#define IDC_AI_ENABLE            3098 /* Settings > Provider: "Enable AI assistant" tickbox */
#define IDC_AI_THINKING_MODE     3097 /* Settings: "Thinking display" combo (Automatic, Always collapsed, Always compact, Always open) */
#define IDC_VOICE_ENABLE         3099 /* Settings > Voice: "Enable voice" tickbox */
#define IDC_VOICE_USE_AI         3100 /* "Use current AI assistant to convert speech to text" tickbox */
#define IDC_VOICE_PROVIDER       3101 /* speech-to-text provider combo */
#define IDC_VOICE_KEY            3102 /* speech-to-text API key edit */
#define IDC_VOICE_URL            3103 /* custom speech-to-text base URL edit */
#define IDC_VOICE_MODEL          3104 /* speech-to-text model (editable combo) */
#define IDC_VOICE_LANG           3105 /* language drop-down (speech-to-text) */
#define IDC_VOICE_DEVICE         3106 /* input device combo */
#define IDC_VOICE_TEST           3107 /* "Test" button beside the device combo */
#define IDC_VOICE_METER          3108 /* the owner-drawn level meter row */
#define IDC_VOICE_PTT_KEY        3109 /* push-to-talk key combo */
#define IDC_VOICE_PTT_MODE       3110 /* Toggle / Hold to talk combo */
#define IDC_VOICE_MIC_DELAY      3111 /* mic start delay (ms) edit */
#define IDC_VOICE_AUTO_SEND      3112 /* "Send automatically when I finish speaking" tickbox */
#define IDC_VOICE_GAIN           3113 /* Settings > Voice: microphone gain slider (ns_slider) */
#define IDC_VOICE_GAIN_VALUE     3114 /* its value label ("+12 dB") */
#define IDC_VOICE_LIVE_MODEL     3116 /* Settings > Voice: live speech-to-text model (editable combo, OpenAI/Mistral) */
#define IDC_VOICE_LANG_OTHER     3115 /* the Other language box, shown while "Other..." is picked */
#define IDC_VOICE_MODE           3117 /* Settings > Voice: Mode combo (Dictation / Conversation) */
#define IDC_VOICE_PAUSE          3118 /* Conversation: "Pause before sending" edit (seconds, one decimal) */
#define IDC_VOICE_WIN_VOICE      3119 /* Conversation: Windows voice combo (Automatic first) */
#define IDC_VOICE_PLAY_SAMPLE    3120 /* Conversation: "Play sample" button */
#define IDC_VOICE_SPEECH         3121 /* Conversation: Speech combo (Windows speech / AI speech) */
#define IDC_VOICE_TTS_PROVIDER   3122 /* AI speech: provider combo (one entry per speech provider) */
#define IDC_VOICE_TTS_URL        3123 /* AI speech: Custom base URL edit */
#define IDC_VOICE_TTS_KEY        3124 /* AI speech: API key edit */
#define IDC_VOICE_AI_VOICE       3125 /* AI speech: voice (editable combo) */
#define IDC_VOICE_AI_MODEL       3126 /* AI speech: model (editable combo) */
#define IDC_VOICE_AI_STYLE       3127 /* AI speech: accent and style (multi-line edit) */
#define IDC_VOICE_PTT_KEY_OTHER  3129 /* the Other push-to-talk key box, shown while "Other..." is picked */
#define IDC_VOICE_MUTE_SPEAKING  3128 /* Conversation: "Mute the microphone while a reply is spoken" tickbox */
#define IDC_CLEAR_SCROLLBACK     3131 /* Settings: let clear erase the scrollback checkbox */
#define IDC_AI_FULLSCREEN_TYPING 3132 /* Settings: "Let the AI type at a prompt in full-screen programs" tickbox */
#define IDC_VOICE_TTS_BASE       3134 /* AI speech: a built-in provider's base URL edit */
#define IDC_VOICE_AI_MODEL_REFRESH 3135 /* AI speech: refresh the speech model list (the key check too) */
#define IDC_VOICE_AI_VOICE_REFRESH 3136 /* AI speech: refresh the voice list */
#define IDC_VOICE_MODEL_REFRESH  3137 /* speech-to-text: refresh the model list (the key check too) */
#define IDC_VOICE_LIVE_REFRESH   3138 /* speech-to-text: refresh the live model list */
#define IDC_AI_SAVE_REASONING    3130 /* Settings: "Thinking in saved chats" combo (Ask each time, Yes, No) */
#define IDC_AI_SETTINGS_TOOL     3139 /* Settings: "Let the AI change settings" tickbox */
#define IDC_ALT_WHEEL            3133 /* Settings: "Wheel in full-screen apps" combo (Do nothing, Send arrow keys) */
#define IDC_RCLICK_PASTE         3140 /* Settings: "Right-click paste" combo (Off, Immediately, Hold 250 ms, Hold 500 ms, Hold 1 second) */

#endif
