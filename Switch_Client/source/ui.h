#pragma once

#define UI_TITLE "\x1b[2;5H\x1b[96mNXInput\x1b[0m   /   "
#define UI_RULE  "\x1b[3;5H\x1b[36m--------------------------------------------------------\x1b[0m"
#define UI_KEY(label) "\x1b[96m[" label "]\x1b[0m"
#define UI_EXIT "Hold " UI_KEY("+") " and " UI_KEY("-") " together to exit"
#define UI_WARN "\x1b[93m"
#define UI_OK   "\x1b[92m"
#define UI_END  "\x1b[0m"
