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
		BAboutWindow* about = new BAboutWindow("Power Depot", kSignature);
#ifdef APP_VOS
		about->AddDescription("Finds, installs and updates apps from VitruvianOS's "
			"repository and forge releases (GitHub, GitLab, Codeberg).");
#else
		about->AddDescription("Finds, installs and updates apps from the system's "
			"repositories, HaikuDepotServer and forge releases (GitHub, GitLab, Codeberg).");
#endif
		about->AddCopyright(2026, "the Power Depot authors");
		about->Show();
	}
};


int
main()
{
	App().Run();
	return 0;
}
