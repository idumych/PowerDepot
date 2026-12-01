#include <private/interface/AboutWindow.h>	// public only after R1/beta6
#include <Application.h>

#include "MainWindow.h"

static const char* kSignature = "application/x-vnd.idumych-PowerDepot";


class App : public BApplication {
public:
	App() : BApplication(kSignature) {}

	void ReadyToRun() override
	{
		(new MainWindow())->Show();
	}

	void AboutRequested() override
	{
		BAboutWindow* about = new BAboutWindow("PowerDepot", kSignature);
		about->AddDescription("Installs apps from their GitHub, GitLab and Codeberg "
			"releases and keeps them up to date.");
		about->AddCopyright(2026, "the PowerDepot authors");
		about->Show();
	}
};


int
main()
{
	App().Run();
	return 0;
}
