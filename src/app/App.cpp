#include <private/interface/AboutWindow.h>	// public only after R1/beta6
#include <Application.h>

#include "MainWindow.h"
#include "Work.h"

#include <unistd.h>

static const char* kSignature = "application/x-vnd.idumych-PowerDepot";


class App : public BApplication {
public:
	App() : BApplication(kSignature) {}

	void ReadyToRun() override
	{
		// here, not in main: only once this is the one copy running
		EmptyInstallDirectory();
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
	// never deleted, and _exit: worker threads still running mustn't find be_app and
	// the statics they use destroyed (settings are saved in QuitRequested)
	App* app = new App;
	app->Run();
	_exit(0);
}
