#pragma once

// Firmware version reported to the companion in the protocol v2 HELLO reply
// and printed on the console banner: the short git commit hash the image was
// built from, with "-dirty" appended when the firmware tree had uncommitted
// changes. tools/git_version.py generates watch_build_version.h before each
// PlatformIO build; builds that do not run it (the host tests) fall back to
// "unknown".
#if __has_include("watch_build_version.h")
#include "watch_build_version.h"
#endif

#ifndef WATCH_FIRMWARE_VERSION
#define WATCH_FIRMWARE_VERSION "unknown"
#endif
