#include "workspaces.hpp"

#include <qlist.h>
#include <qobject.h>
#include <qvariant.h>

namespace qs::sophia::services {

WorkspaceFeed* WorkspaceFeed::instance() {
	static auto* instance = new WorkspaceFeed(); // NOLINT: lives as long as the process
	return instance;
}

bool WorkspaceFeed::set(const QList<SophiaWorkspace>& next) {
	if (next == this->list) return false;
	this->list = next;
	emit this->changed();
	return true;
}

SophiaWorkspaces::SophiaWorkspaces(QObject* parent): QObject(parent) {
	QObject::connect(
	    WorkspaceFeed::instance(),
	    &WorkspaceFeed::changed,
	    this,
	    &SophiaWorkspaces::changed
	);
}

QVariantList SophiaWorkspaces::workspaces() {
	auto out = QVariantList();
	for (const auto& workspace: WorkspaceFeed::instance()->list) {
		out.append(QVariant::fromValue(workspace));
	}
	return out;
}

} // namespace qs::sophia::services
