#include "popup_window.hpp"

#include <qobject.h>
#include <qquickwindow.h>
#include <qsize.h>

#include "../core/popupanchor.hpp"
#include "../window/popupwindow.hpp"
#include "../window/proxywindow.hpp"
#include "connection.hpp"
#include "painter.hpp"

namespace qs::sophia {

SophiaPopupWindow::SophiaPopupWindow(QObject* parent): ProxyPopupWindow(parent) {
	auto offer = [this] { SophiaConnection::instance()->offer(this); };
	// clang-format off
	QObject::connect(&this->painter, &WindowPainter::frame, this, &SophiaPopupWindow::frame);
	QObject::connect(this, &ProxyWindowBase::backerVisibilityChanged, this, offer);
	QObject::connect(this, &ProxyWindowBase::implicitWidthChanged, this, offer);
	QObject::connect(this, &ProxyWindowBase::implicitHeightChanged, this, offer);
	QObject::connect(this->anchor(), &PopupAnchor::windowRectChanged, this, offer);
	QObject::connect(this->anchor(), &PopupAnchor::itemChanged, this, offer);
	QObject::connect(this->anchor(), &PopupAnchor::marginsChanged, this, offer);
	QObject::connect(this->anchor(), &PopupAnchor::edgesChanged, this, offer);
	QObject::connect(this->anchor(), &PopupAnchor::gravityChanged, this, offer);
	// clang-format on
	QObject::connect(this, &QObject::destroyed, SophiaConnection::instance(), [] {
		SophiaConnection::instance()->offer(static_cast<SophiaPopupWindow*>(nullptr));
	});
}

ProxiedWindow* SophiaPopupWindow::createQQuickWindow() {
	return new ProxiedWindow(this, &this->painter.control);
}

void SophiaPopupWindow::setVisibleDirect(bool visible) {
	if (visible && !this->isVisibleDirect()) {
		if (this->window == nullptr) this->createWindow();
		// It is drawn at the scale of its screen, which is its bar's. The window is
		// kept while it is hidden, and the bar can be another one now.
		if (auto* bar = this->anchor()->backingWindow()) this->window->setScreen(bar->screen());
	}
	this->ProxyPopupWindow::setVisibleDirect(visible);
}

void SophiaPopupWindow::setGrantedSize(QSize size) {
	if (auto* window = this->backingWindow()) window->resize(size);
	this->painter.resend();
}

void SophiaPopupWindow::dismiss() {
	if (this->isVisibleDirect()) this->backingWindow()->setVisible(false);
}

} // namespace qs::sophia
