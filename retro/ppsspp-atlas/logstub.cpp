// MIT (see LICENSE.md). Stubs for the logging globals that PPSSPP's PNGLoad.cpp and ZIMSave.cpp reference; the atlas tool links no logger.
#include "Common/Log.h"
static bool g_dummy = false;
bool *g_bLogEnabledSetting = &g_dummy;
LogChannel g_log[(size_t)Log::NUMBER_OF_LOGS];
void GenericLog(Log, LogLevel, const char *, int, const char *, ...) {}
