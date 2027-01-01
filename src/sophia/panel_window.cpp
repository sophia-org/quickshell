#include "panel_window.hpp"
#include <utility>

#include <qlogging.h>
#include <qnamespace.h>
#include <qobject.h>
#include <qqmlengine.h>
#include <qqmlinfo.h>
#include <qquickwindow.h>
#include <qscreen.h>
#include <qsize.h>

#include "../window/panelinterface.hpp"
#include "../window/proxywindow.hpp"
#include "connection.hpp"
#include "painter.hpp"

namespace qs::sophia {

SophiaPanelWindow::SophiaPanelWindow(QObject* parent): ProxyWindowBase(parent) {
	// clang-format off
	QObject::connect(&this->painter, &WindowPainter::frame, this, &SophiaPanelWindow::frame);
	QObject::connect(this, &SophiaPanelWindow::anchorsChanged, this, &SophiaPanelWindow::updateDimensions);
	QObject::connect(this, &SophiaPanelWindow::marginsChanged, this, &SophiaPanelWindow::updateDimensions);
	QObject::connect(this, &ProxyWindowBase::backerVisibilityChanged, this, [this] { SophiaConnection::instance()->offer(this); });
	QObject::connect(this, &SophiaPanelWindow::exclusionModeChanged, this, [this] { SophiaConnection::instance()->offer(this); });
	QObject::connect(this, &SophiaPanelWindow::anchorsChanged, this, [this] { SophiaConnection::instance()->offer(this); });
	QObject::connect(this, &ProxyWindowBase::screenChanged, this, [this] { SophiaConnection::instance()->offer(this); });
	// clang-format on
	// Not drawn before it is chosen as the bar.
	if (SophiaConnection::isLaunched()) this->painter.setEnabled(false);
}

ProxiedWindow* SophiaPanelWindow::createQQuickWindow() {
	return new ProxiedWindow(this, &this->painter.control);
}

void SophiaPanelWindow::connectWindow() {
	this->ProxyWindowBase::connectWindow();
	this->updateDimensions();
}

void SophiaPanelWindow::trySetWidth(qint32 /*implicitWidth*/) { this->updateDimensions(); }
void SophiaPanelWindow::trySetHeight(qint32 /*implicitHeight*/) { this->updateDimensions(); }

void SophiaPanelWindow::setOutputSize(QSize size) {
	this->outputSize = size;
	this->updateDimensions();
}

void SophiaPanelWindow::setGrantedSize(QSize size) {
	this->grantedSize = size;
	this->updateDimensions();
}

void SophiaPanelWindow::setShown(bool shown) { this->painter.setEnabled(shown); }

void SophiaPanelWindow::warnNotShown() {
	if (std::exchange(this->warned, true)) return;
	qmlWarning(this) << "Sophia shows only one panel on a screen, the first strip that reserves the top edge. Use a "
	                    "PopupWindow on the bar instead.";
}

void SophiaPanelWindow::resend() {
	this->painter.resend();
}

Qt::Edge SophiaPanelWindow::edge() const {
	auto anchors = this->bAnchors.value();
	if (anchors.mBottom && !anchors.mTop) return Qt::BottomEdge;
	if (anchors.mLeft && !anchors.mRight) return Qt::LeftEdge;
	if (anchors.mRight && !anchors.mLeft) return Qt::RightEdge;
	return Qt::TopEdge;
}

void SophiaPanelWindow::updateDimensions() {
	if (this->window == nullptr) return;

	auto output = this->outputSize;
	if (!output.isValid() && this->window->screen() != nullptr) {
		output = this->window->screen()->size();
	}

	auto anchors = this->bAnchors.value();
	auto margins = this->bMargins.value();
	auto size = QSize(this->implicitWidth(), this->implicitHeight());

	// An axis anchored at both ends spans the output, less the margins.
	if (anchors.horizontalConstraint()) size.setWidth(output.width() - margins.left - margins.right);
	if (anchors.verticalConstraint()) size.setHeight(output.height() - margins.top - margins.bottom);

	if (this->grantedSize.isValid()) size = this->grantedSize;

	if (size.isValid() && size != this->window->size()) {
		this->window->resize(size);
		this->painter.schedule();
	}
}

SophiaPanelInterface::SophiaPanelInterface(QObject* parent)
    : PanelWindowInterface(parent)
    , panel(new SophiaPanelWindow(this)) {
	this->connectSignals();

	// clang-format off
	QObject::connect(this->panel, &SophiaPanelWindow::anchorsChanged, this, &SophiaPanelInterface::anchorsChanged);
	QObject::connect(this->panel, &SophiaPanelWindow::marginsChanged, this, &SophiaPanelInterface::marginsChanged);
	QObject::connect(this->panel, &SophiaPanelWindow::exclusiveZoneChanged, this, &SophiaPanelInterface::exclusiveZoneChanged);
	QObject::connect(this->panel, &SophiaPanelWindow::exclusionModeChanged, this, &SophiaPanelInterface::exclusionModeChanged);
	QObject::connect(this->panel, &SophiaPanelWindow::aboveWindowsChanged, this, &SophiaPanelInterface::aboveWindowsChanged);
	QObject::connect(this->panel, &SophiaPanelWindow::focusableChanged, this, &SophiaPanelInterface::focusableChanged);
	// clang-format on
}

void SophiaPanelInterface::onReload(QObject* oldInstance) {
	QQmlEngine::setContextForObject(this->panel, QQmlEngine::contextForObject(this));

	auto* old = qobject_cast<SophiaPanelInterface*>(oldInstance);
	this->panel->reload(old != nullptr ? old->panel : nullptr);
}

ProxyWindowBase* SophiaPanelInterface::proxyWindow() const { return this->panel; }

// NOLINTBEGIN
#define proxyPair(type, get, set)                                                                  \
	type SophiaPanelInterface::get() const { return this->panel->get(); }                            \
	void SophiaPanelInterface::set(type value) { this->panel->set(value); }

proxyPair(Anchors, anchors, setAnchors);
proxyPair(Margins, margins, setMargins);
proxyPair(qint32, exclusiveZone, setExclusiveZone);
proxyPair(ExclusionMode::Enum, exclusionMode, setExclusionMode);
proxyPair(bool, focusable, setFocusable);
proxyPair(bool, aboveWindows, setAboveWindows);

#undef proxyPair
// NOLINTEND

} // namespace qs::sophia
