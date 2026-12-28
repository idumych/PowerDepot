// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT

#include "PlanWindow.h"

#include <Button.h>
#include <LayoutBuilder.h>
#include <Messenger.h>
#include <ScrollView.h>
#include <StringView.h>
#include <TextView.h>
#include <Window.h>

#include <algorithm>

#include "Common.h"

static bool
Chosen(const std::vector<std::string>& chosen, const std::string& package)
{
	return std::find(chosen.begin(), chosen.end(), package) != chosen.end();
}


std::vector<PkgmanChange>
PlanChanges(const BMessage& plan)
{
	std::vector<PkgmanChange> changes;
	int32 kind;
	for (int32 i = 0; plan.FindInt32("kind", i, &kind) == B_OK; i++) {
		PkgmanChange change;
		change.kind = (PkgmanChange::Kind)kind;
		change.package = plan.GetString("package", i, "");
		change.version = plan.GetString("version", i, "");
		change.newVersion = plan.GetString("newVersion", i, "");
		changes.push_back(change);
	}
	return changes;
}


class PlanWindow : public BWindow {
public:
	PlanWindow(BWindow* parent, const BMessage& plan)
		: BWindow(BRect(0, 0, 420, 300), "", B_TITLED_WINDOW_LOOK,
			B_MODAL_APP_WINDOW_FEEL, B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE
			| B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
		  fTarget(parent),
		  fPlan(plan)
	{
		std::string verb = plan.GetString("verb", "install");
		std::vector<std::string> chosen;
		const char* name;
		for (int32 i = 0; plan.FindString("name", i, &name) == B_OK; i++)
			chosen.push_back(name);
		std::vector<PkgmanChange> changes = PlanChanges(plan);

		std::vector<const PkgmanChange*> installs, upgrades, removals, others;
		for (const PkgmanChange& change : changes) {
			if (change.kind == PkgmanChange::Uninstall)
				(Chosen(chosen, change.package) ? removals : others).push_back(&change);
			else if (change.kind == PkgmanChange::Upgrade)
				upgrades.push_back(&change);
			else
				installs.push_back(&change);
		}

		std::string what = plan.GetString("title", "");
		std::string verbLabel = verb == "uninstall" ? "Uninstall"
			: verb == "update" ? "Update" : "Install";
		SetTitle(verbLabel.c_str());
		BStringView* title = new BStringView("title", (verbLabel + " " + what + "?").c_str());
		BFont bold(be_bold_font);
		bold.SetSize(be_bold_font->Size() * 1.2);
		title->SetFont(&bold);

		// the other packages an uninstall takes along, in the failure colour: they're
		// what the user didn't ask for
		BStringView* warning = nullptr;
		if (!others.empty()) {
			BString text;
			text.SetToFormat(others.size() == 1
				? "This also uninstalls %d other package:"
				: "This also uninstalls %d other packages:", (int)others.size());
			warning = new BStringView("warning", text.String());
			warning->SetFont(be_bold_font);
			warning->SetHighColor(Readable(ui_color(B_FAILURE_COLOR),
				ui_color(B_PANEL_BACKGROUND_COLOR)));
		}

		fList = new BTextView("changes");
		fList->MakeEditable(false);
		fList->SetStylable(true);
		fList->SetWordWrap(true);	// a line wider than the window wraps, not clips
		fList->SetInsets(6, 4, 6, 4);
		rgb_color text = ui_color(B_DOCUMENT_TEXT_COLOR);
		rgb_color bad = Readable(ui_color(B_FAILURE_COLOR), ui_color(B_DOCUMENT_BACKGROUND_COLOR));
		auto section = [&](const char* heading, const std::vector<const PkgmanChange*>& list,
				bool warn) {
			if (list.empty())
				return;
			if (fList->TextLength() > 0)
				Append("\n", text, false);
			Append(heading, warn ? bad : text, true);
			Append("\n", text, false);
			for (const PkgmanChange* change : list) {
				std::string line = "    " + change->package + "  " + change->version;
				if (!change->newVersion.empty())
					line += "  →  " + change->newVersion;
				Append((line + "\n").c_str(), warn ? bad : text, false);
			}
		};
		// why this needs a look (another vendor's package of the same name)
		if (const char* note = plan.GetString("note", nullptr))
			Append((std::string(note) + "\n").c_str(), bad, true);
		section("Uninstalls", removals, false);
		section("Also uninstalls", others, true);
		section("Installs", installs, false);
		section("Updates", upgrades, false);
		BScrollView* scroll = new BScrollView("scroll", fList, 0, false, true);
		font_height height;
		be_plain_font->GetHeight(&height);
		float line = ceilf(height.ascent + height.descent + height.leading);
		size_t lines = changes.size() + 4;
		// as wide as the longest line ("haiku  r1~beta5_hrev58000-1  →  …"), up to a limit
		float widest = 0;
		for (const PkgmanChange& change : changes)
			widest = std::max(widest, be_plain_font->StringWidth(("    " + change.package + "  "
				+ change.version + "  →  " + change.newVersion).c_str()));
		scroll->SetExplicitPreferredSize(BSize(std::min(std::max(Em(28), widest + 30), Em(60)),
			std::min<float>(lines, 18) * line + 10));
		scroll->SetExplicitMinSize(BSize(Em(20), std::min<float>(lines, 6) * line + 10));

		BString button(verbLabel.c_str());
		if (verb == "uninstall" && !others.empty())
			button.SetToFormat("Uninstall %d packages", (int)(removals.size() + others.size()));
		BButton* ok = new BButton("ok", button.String(), new BMessage(MSG_PLAN_CONFIRMED));
		BButton* cancel = new BButton("cancel", "Cancel", new BMessage(B_QUIT_REQUESTED));

		BLayoutBuilder::Group<> layout(this, B_VERTICAL);
		layout.SetInsets(B_USE_WINDOW_INSETS).Add(title);
		if (warning != nullptr)
			layout.Add(warning);
		layout.Add(scroll, 1)
			.AddGroup(B_HORIZONTAL)
				.AddGlue()
				.Add(cancel)
				.Add(ok)
			.End();
		// an uninstall that takes others along, or another vendor's package: Cancel is
		// the default, so a stray Enter doesn't go ahead
		(others.empty() && !plan.HasString("note") ? ok : cancel)->MakeDefault(true);
		ResizeToPreferred();
		CenterIn(parent->Frame());
	}

	void MessageReceived(BMessage* message) override
	{
		if (message->what == MSG_PLAN_CONFIRMED) {
			fConfirmed = true;
			BMessage confirmed(fPlan);
			confirmed.what = MSG_PLAN_CONFIRMED;
			fTarget.SendMessage(&confirmed);
			Quit();
			return;
		}
		BWindow::MessageReceived(message);
	}

	bool QuitRequested() override
	{
		if (!fConfirmed) {
			BMessage canceled(fPlan);
			canceled.what = MSG_PLAN_CANCELED;
			fTarget.SendMessage(&canceled);
		}
		return true;
	}

private:
	void Append(const char* text, rgb_color color, bool bold)
	{
		int32 start = fList->TextLength();
		fList->Insert(start, text, strlen(text));
		BFont font(bold ? be_bold_font : be_plain_font);
		fList->SetFontAndColor(start, fList->TextLength(), &font, B_FONT_ALL, &color);
	}

	BMessenger fTarget;
	BMessage fPlan;
	BTextView* fList;
	bool fConfirmed = false;
};


BWindow*
NewPlanWindow(BWindow* parent, const BMessage& plan)
{
	return new PlanWindow(parent, plan);
}
