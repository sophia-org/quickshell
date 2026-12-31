#include <qlist.h>
#include <qqml.h>
#include <qstring.h>
#include <qtenvironmentvariables.h>

#include "../core/plugin.hpp"
#include "panel_window.hpp"

namespace {

class SophiaPlugin: public QsEnginePlugin {
	QList<QString> dependencies() override { return {"window"}; }

	// Sophia gives a shell component its socket in this variable.
	bool applies() override { return qEnvironmentVariableIsSet("SOPHIA_SHELL_9P_SOCKET"); }

	void registerTypes() override {
		qmlRegisterType<qs::sophia::SophiaPanelInterface>(
		    "Quickshell._SophiaOverlay",
		    1,
		    0,
		    "PanelWindow"
		);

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
