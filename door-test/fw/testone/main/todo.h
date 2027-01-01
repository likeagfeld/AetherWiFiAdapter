enum { NO_CONFIRM = 1, UPDATE = 2, SCAN = 4, ERASE = 8, NET = 16, BUTTON = 32, BAD_TABLE = 64, BLIND = 128, ONLINE = 256, PASSWORD = 512,
    NEVER_HOME = 1024, CRASH_15 = 2048, CALL_TO_18 = 4096, SAT_BACK = 8192, NO_CHECK = 16384 };    /* the WiFi never joins, so aw_upd.c never notes the start; crashes 15 s after each start; a call from the start to 18 s */
extern unsigned long todo;
