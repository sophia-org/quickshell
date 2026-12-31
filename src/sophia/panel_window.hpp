#pragma once

#include <qimage.h>
#include <qnamespace.h>
#include <qobject.h>
#include <qproperty.h>
#include <qsize.h>
#include <qtclasshelpermacros.h>
#include <qtmetamacros.h>

#include "../window/panelinterface.hpp"
#include "../window/proxywindow.hpp"
#include "painter.hpp"

namespace qs::sophia {

// A panel that is never shown natively. It draws into an image whenever its
// scene changes and hands that image on with `frame`.
class SophiaPanelWindow: public ProxyWindowBase {
	Q_OBJECT;

public:
	explicit SophiaPanelWindow(QObject* parent = nullptr);

	ProxiedWindow* createQQuickWindow() override;
	// Never the old panel's on a reload: that one is drawn by the old panel's
	// render control, and goes blank with it.
	ProxiedWindow* retrieveWindow(QObject* /*oldInstance*/) override { return nullptr; }
	void connectWindow() override;
	void trySetWidth(qint32 implicitWidth) override;
	void trySetHeight(qint32 implicitHeight) override;

	// The output this panel is on. Sophia decides it; until a connection
	// supplies one, the Qt screen's size is used.
	void setOutputSize(QSize size);

	// The pixels Sophia granted this panel. They override its own size.
	void setGrantedSize(QSize size);

	// Whether Sophia shows this panel. Under Sophia it is drawn only then.
	void setShown(bool shown);
	// Say once that it is not the bar and is not shown.
	void warnNotShown();
	// Hand on the whole picture again, even if it has not changed.
	void resend();

	// The edge the panel sits on, from its anchors. Top when they do not say.
	[[nodiscard]] Qt::Edge edge() const;

	[[nodiscard]] Anchors anchors() const { return this->bAnchors; }
	void setAnchors(Anchors anchors) { this->bAnchors = anchors; }
	[[nodiscard]] Margins margins() const { return this->bMargins; }
	void setMargins(Margins margins) { this->bMargins = margins; }
	[[nodiscard]] qint32 exclusiveZone() const { return this->bExclusiveZone; }
	void setExclusiveZone(qint32 zone) { this->bExclusiveZone = zone; }
	[[nodiscard]] ExclusionMode::Enum exclusionMode() const { return this->bExclusionMode; }
	void setExclusionMode(ExclusionMode::Enum mode) { this->bExclusionMode = mode; }
	[[nodiscard]] bool aboveWindows() const { return this->bAboveWindows; }
	void setAboveWindows(bool above) { this->bAboveWindows = above; }
	[[nodiscard]] bool focusable() const { return this->bFocusable; }
	void setFocusable(bool focusable) { this->bFocusable = focusable; }

signals:
	// A picture of the whole panel that differs from the last one sent.
	void frame(const QImage& image);

	void anchorsChanged();
	void marginsChanged();
	void exclusiveZoneChanged();
	void exclusionModeChanged();
	void aboveWindowsChanged();
	void focusableChanged();

private:
	void updateDimensions();

	WindowPainter painter {this};
	QSize outputSize;
	QSize grantedSize;
	bool warned = false;

	// clang-format off
	Q_OBJECT_BINDABLE_PROPERTY(SophiaPanelWindow, Anchors, bAnchors, &SophiaPanelWindow::anchorsChanged);
	Q_OBJECT_BINDABLE_PROPERTY(SophiaPanelWindow, Margins, bMargins, &SophiaPanelWindow::marginsChanged);
	Q_OBJECT_BINDABLE_PROPERTY(SophiaPanelWindow, qint32, bExclusiveZone, &SophiaPanelWindow::exclusiveZoneChanged);
	Q_OBJECT_BINDABLE_PROPERTY_WITH_ARGS(SophiaPanelWindow, ExclusionMode::Enum, bExclusionMode, ExclusionMode::Auto, &SophiaPanelWindow::exclusionModeChanged);
	Q_OBJECT_BINDABLE_PROPERTY_WITH_ARGS(SophiaPanelWindow, bool, bAboveWindows, true, &SophiaPanelWindow::aboveWindowsChanged);
	Q_OBJECT_BINDABLE_PROPERTY(SophiaPanelWindow, bool, bFocusable, &SophiaPanelWindow::focusableChanged);
	// clang-format on
};

class SophiaPanelInterface: public PanelWindowInterface {
	Q_OBJECT;

public:
	explicit SophiaPanelInterface(QObject* parent = nullptr);

	void onReload(QObject* oldInstance) override;
	[[nodiscard]] ProxyWindowBase* proxyWindow() const override;

	// NOLINTBEGIN
	[[nodiscard]] Anchors anchors() const override;
	void setAnchors(Anchors anchors) override;
	[[nodiscard]] Margins margins() const override;
	void setMargins(Margins margins) override;
	[[nodiscard]] qint32 exclusiveZone() const override;
	void setExclusiveZone(qint32 exclusiveZone) override;
	[[nodiscard]] ExclusionMode::Enum exclusionMode() const override;
	void setExclusionMode(ExclusionMode::Enum exclusionMode) override;
	[[nodiscard]] bool aboveWindows() const override;
	void setAboveWindows(bool aboveWindows) override;
	[[nodiscard]] bool focusable() const override;
	void setFocusable(bool focusable) override;
	// NOLINTEND

private:
	SophiaPanelWindow* panel;
};

} // namespace qs::sophia
