#include "hyprland.hpp"

#include <qobject.h>

#include "../../../window/proxywindow.hpp"

namespace qs::sophia::compat {

HyprlandFocusGrab::HyprlandFocusGrab(QObject* parent): QObject(parent) {
	QObject::connect(
	    this,
	    &HyprlandFocusGrab::windowsChanged,
	    this,
	    &HyprlandFocusGrab::watchWindows
	);
}

void HyprlandFocusGrab::watchWindows() {
	for (const auto& window: this->watched) {
		if (window != nullptr) QObject::disconnect(window, nullptr, this, nullptr);
	}
	this->watched.clear();
	for (auto* object: this->mWindows) {
		auto* window = ProxyWindowBase::forObject(object);
		if (window == nullptr) continue;
		this->watched.append(window);
		QObject::connect(window, &ProxyWindowBase::closed, this, &HyprlandFocusGrab::windowClosed);
	}
}

void HyprlandFocusGrab::windowClosed() {
	if (this->mActive) emit this->cleared();
}

} // namespace qs::sophia::compat
