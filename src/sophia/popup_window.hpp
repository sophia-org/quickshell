#pragma once

#include <qimage.h>
#include <qobject.h>
#include <qsize.h>
#include <qtmetamacros.h>

#include "../window/popupwindow.hpp"
#include "../window/proxywindow.hpp"
#include "painter.hpp"

namespace qs::sophia {

// A popup that is never shown natively. The connection shows it as the bar's
// popout, one at a time.
class SophiaPopupWindow: public ProxyPopupWindow {
	Q_OBJECT;

public:
	explicit SophiaPopupWindow(QObject* parent = nullptr);

	ProxiedWindow* createQQuickWindow() override;
	// The window belongs to this object's render control. It cannot come from
	// another popup, and lasts as long as the control.
	ProxiedWindow* retrieveWindow(QObject* /*oldInstance*/) override { return nullptr; }
	[[nodiscard]] bool deleteOnInvisible() const override { return false; }
	void setVisibleDirect(bool visible) override;

	// The size Sophia granted. Sends the whole picture at that size.
	void setGrantedSize(QSize size);
	// Hide it as if the user had closed it.
	void dismiss();

signals:
	void frame(const QImage& image);

private:
	WindowPainter painter {this};
};

} // namespace qs::sophia
