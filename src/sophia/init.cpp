#include <qlist.h>
#include <qqml.h>
#include <qstring.h>
#include <qthreadpool.h>
#include <qtenvironmentvariables.h>

#include "../core/plugin.hpp"
#include "connection.hpp"
#ifdef SOPHIA_LAUNCHER_PULL
#include "launcher_window.hpp"
#endif
#include "panel_window.hpp"
#include "popup_window.hpp"

namespace {

class SophiaPlugin: public QsEnginePlugin {
	QList<QString> dependencies() override { return {"window"}; }

	// Sophia gives a shell component its socket in this variable.
	bool applies() override { return qEnvironmentVariableIsSet("SOPHIA_SHELL_9P_SOCKET"); }

	// Sophia starts a component with a small task limit, and Qt's pool would
	// otherwise grow with the number of processors.
	void init() override {
		QThreadPool::globalInstance()->setMaxThreadCount(2);
		qs::sophia::SophiaConnection::prepare();
	}

	void registerTypes() override {
		qmlRegisterType<qs::sophia::SophiaPanelInterface>(
		    "Quickshell._SophiaOverlay",
		    1,
		    0,
		    "PanelWindow"
		);

		qmlRegisterType<qs::sophia::SophiaPopupWindow>(
		    "Quickshell._SophiaOverlay",
		    1,
		    0,
		    "PopupWindow"
		);

#ifdef SOPHIA_LAUNCHER_PULL
		qmlRegisterType<qs::sophia::SophiaLauncherWindow>(
		    "Quickshell._SophiaOverlay",
		    1,
		    0,
		    "SophiaLauncherWindow"
		);
#endif

		qmlRegisterModuleImport(
		    "Quickshell",
		    QQmlModuleImportModuleAny,
		    "Quickshell._SophiaOverlay",
		    QQmlModuleImportLatest
		);
	}
};

QS_REGISTER_PLUGIN(SophiaPlugin);

} // namespace
