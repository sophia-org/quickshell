#include "layershell.hpp"

#include <qnamespace.h>
#include <qobject.h>

#include "../../../window/panelinterface.hpp"

namespace qs::sophia::compat {

namespace {
const char* const VALUES_NAME = "qs-sophia-layershell";
} // namespace

WlrLayershell* WlrLayershell::of(QObject* panel) {
	return panel->findChild<WlrLayershell*>(VALUES_NAME, Qt::FindDirectChildrenOnly);
}

WlrLayershell* WlrLayershell::qmlAttachedProperties(QObject* object) {
	if (qobject_cast<PanelWindowInterface*>(object) == nullptr) return nullptr;

	auto* values = WlrLayershell::of(object);
	if (values == nullptr) {
		values = new WlrLayershell(object);
		values->setObjectName(VALUES_NAME);
	}
	return values;
}

} // namespace qs::sophia::compat
