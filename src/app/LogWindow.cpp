// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT

#include "LogWindow.h"

#include <LayoutBuilder.h>
#include <ScrollView.h>
#include <TextView.h>
#include <Window.h>

#include <string.h>

#include "Common.h"


class LogWindow : public BWindow {
public:
	LogWindow(BWindow* parent, const std::string& text)
		: BWindow(BRect(0, 0, 640, 400), "Power Depot log", B_DOCUMENT_WINDOW,
			B_AUTO_UPDATE_SIZE_LIMITS)
	{
		fText = new BTextView("log");
		fText->MakeEditable(false);
		fText->SetStylable(false);
		fText->SetFontAndColor(be_fixed_font);
		BScrollView* scroll = new BScrollView("scroll", fText, 0, true, true, B_NO_BORDER);
		BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
			.Add(scroll);
		Append(text);
		CenterIn(parent->Frame());
	}

	void MessageReceived(BMessage* message) override
	{
		if (message->what == MSG_LOG)
			Append(message->GetString("text", ""));
		else if (message->what == MSG_SHOW_LOG)
			Activate();
		else
			BWindow::MessageReceived(message);
	}

private:
	void Append(const std::string& text)
	{
		fText->Insert(fText->TextLength(), text.c_str(), text.size());
		// a big update prints megabytes: keep the last 256 KB, from a line's start
		const int32 kMax = 256 * 1024;
		int32 length = fText->TextLength();
		if (length > kMax) {
			const char* all = fText->Text();
			const char* cut = strchr(all + length - kMax, '\n');
			if (cut != nullptr)
				cut++;
			else {
				// one long line (progress output): cut at a character's start
				cut = all + length - kMax;
				while ((*cut & 0xc0) == 0x80)
					cut++;
			}
			fText->Delete(0, cut - all);
		}
		fText->ScrollToOffset(fText->TextLength());
	}

	BTextView* fText;
};


BWindow*
NewLogWindow(BWindow* parent, const std::string& text)
{
	return new LogWindow(parent, text);
}
