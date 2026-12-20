// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// The log: what pkgman (apt on V\OS) and the downloads print while Power Depot
// installs, updates, uninstalls and refreshes, as it comes.
#pragma once

#include <string>

class BWindow;

// A window showing text, then each MSG_LOG's "text" it is sent, kept scrolled to the
// end. Closing it only closes it: the window that opened it keeps the log.
BWindow* NewLogWindow(BWindow* parent, const std::string& text);
