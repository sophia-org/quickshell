#include "screen.hpp"

#include <qguiapplication.h>
#include <qpa/qwindowsysteminterface.h>
#include <qscreen.h>
#include <qsize.h>
#include <qstring.h>
#include <qtypes.h>
#include <qwindow.h>

#include "../core/qmlglobal.hpp"

namespace qs::sophia {

void SophiaScreen::hideOthers() {
	for (auto* screen: QGuiApplication::screens()) screen->setProperty("qsHidden", true);
	QuickshellTracked::instance()->updateScreens();
}

SophiaScreen* SophiaScreen::add(quint64 output, QSize size, qreal scale) {
	auto* screen = new SophiaScreen(output, size, scale); // NOLINT: Qt owns it until it is removed
	QWindowSystemInterface::handleScreenAdded(screen);
	return screen;
}

void SophiaScreen::remove(SophiaScreen* screen) {
	QWindowSystemInterface::handleScreenRemoved(screen);
}

void SophiaScreen::makePrimary() { QWindowSystemInterface::handlePrimaryScreenChanged(this); }

bool SophiaScreen::shows(const QWindow* window) const {
	return window != nullptr && window->screen() == this->screen();
}

QString SophiaScreen::nameOf(quint64 output) { return QString("sophia-%1").arg(output); }

} // namespace qs::sophia
