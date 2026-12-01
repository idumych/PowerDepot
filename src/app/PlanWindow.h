// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// What pkgman is about to do, before it does it: the packages a change installs,
// updates and uninstalls, read from pkgman's plan, for the user to confirm.
#pragma once

#include <Message.h>

#include <string>
#include <vector>

#include "Run.h"

class BWindow;

// Whether a plan needs the user's yes: always to uninstall; to install or update,
// when it uninstalls anything or brings more than a few other packages along.
// chosen: the packages the user asked for.
bool PlanNeedsConfirmation(const std::string& verb, const std::vector<PkgmanChange>& changes,
	const std::vector<std::string>& chosen);

// The plan from a MSG_PLAN answer (Work.h).
std::vector<PkgmanChange> PlanChanges(const BMessage& plan);

// A window listing plan's changes. Confirming sends plan to target as
// MSG_PLAN_CONFIRMED, anything else (Cancel, Escape, closing) as MSG_PLAN_CANCELED.
BWindow* NewPlanWindow(BWindow* parent, const BMessage& plan);
