#pragma once

// The one place the version lives: the resource script, the updater and the
// installer (through the exe's version resource) all read it from here.
// Keep the numbers and the two texts in step. Release tags are "v" + text.
#ifndef OG_VERSION_MAJOR
#define OG_VERSION_MAJOR 1
#endif
#ifndef OG_VERSION_MINOR
#define OG_VERSION_MINOR 1
#endif
#ifndef OG_VERSION_PATCH
#define OG_VERSION_PATCH 0
#endif
#define OG_VERSION_TEXT  "1.1.0"
#define OG_VERSION_TEXT4 "1.1.0.0"
