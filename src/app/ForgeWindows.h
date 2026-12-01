// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// PowerUp's windows for apps from forge releases: "Add app from a forge" (one
// project address) and "Find apps on forges" (searches GitHub, GitLab, Codeberg).
// Both post MSG_ADD ("address", "install") to the main window.
#pragma once

#include <Window.h>

class BWindow;

BWindow* NewAddWindow(BWindow* target);
BWindow* NewFindWindow(BWindow* target);
