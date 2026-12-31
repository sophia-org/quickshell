#include "panel_window.hpp"

#include <qimage.h>
#include <qnamespace.h>
#include <qobject.h>
#include <qqmlengine.h>
#include <qquickrendercontrol.h>
#include <qquickwindow.h>
#include <qscreen.h>
#include <qsize.h>
#include <qstring.h>
#include <qtenvironmentvariables.h>
#include <qtimer.h>

#include "../window/panelinterface.hpp"
#include "../window/proxywindow.hpp"
#include "connection.hpp"

namespace qs::sophia {

SophiaPanelWindow::SophiaPanelWindow(QObject* parent): ProxyWindowBase(parent) {
	// clang-format off
	QObject::connect(&this->control, &QQuickRenderControl::renderRequested, this, &SophiaPanelWindow::scheduleRender);
	QObject::connect(&this->control, &QQuickRenderControl::sceneChanged, this, &SophiaPanelWindow::scheduleRender);
	QObject::connect(this, &SophiaPanelWindow::anchorsChanged, this, &SophiaPanelWindow::updateDimensions);
	QObject::connect(this, &SophiaPanelWindow::marginsChanged, this, &SophiaPanelWindow::updateDimensions);
	QObject::connect(this, &ProxyWindowBase::backerVisibilityChanged, this, &SophiaPanelWindow::scheduleRender);
	QObject::connect(this, &ProxyWindowBase::backerVisibilityChanged, this, [this] { SophiaConnection::instance()->offer(this); });
	QObject::connect(this, &SophiaPanelWindow::exclusionModeChanged, this, [this] { SophiaConnection::instance()->offer(this); });
	QObject::connect(this, &SophiaPanelWindow::anchorsChanged, this, [this] { SophiaConnection::instance()->offer(this); });
	// clang-format on
}

ProxiedWindow* SophiaPanelWindow::createQQuickWindow() {
	return new ProxiedWindow(this, &this->control);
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

void SophiaPanelWindow::resend() {
	this->lastFrame = QImage();
	this->scheduleRender();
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
		this->scheduleRender();
	}
}

void SophiaPanelWindow::scheduleRender() {
	if (this->renderPending) return;
	this->renderPending = true;
	QTimer::singleShot(0, this, &SophiaPanelWindow::render);
}

void SophiaPanelWindow::render() {
	this->renderPending = false;
	if (this->window == nullptr || !this->isVisibleDirect()) return;

	auto image = this->window->grabWindow();
	// Qt asks for a render more often than the picture changes.
	if (image.isNull() || image == this->lastFrame) return;
	this->lastFrame = image;

	// For looking at a panel before any connection exists: the newest picture of
	// each panel, as PNG files in the named directory.
	static const auto dumpDir = qEnvironmentVariable("QS_SOPHIA_DUMP_DIR");
	if (!dumpDir.isEmpty()) {
		auto id = QString::number(reinterpret_cast<quintptr>(this), 16); // NOLINT
		image.save(QString("%1/panel-%2.png").arg(dumpDir, id));
	}

	emit this->frame(image);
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
