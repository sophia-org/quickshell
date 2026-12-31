#pragma once

// A stand-in for a module that this build leaves out, so that a shell written
// for it still loads unchanged.

#include <qlist.h>
#include <qnamespace.h>
#include <qobject.h>
#include <qqml.h>
#include <qqmlintegration.h>
#include <qstring.h>
#include <qtmetamacros.h>
#include <qvariant.h>

namespace qs::sophia::compat {

class WlrLayer: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	QML_UNCREATABLE("WlrLayer only holds enum values.");

public:
	enum Enum : quint8 { Background = 0, Bottom = 1, Top = 2, Overlay = 3 };
	Q_ENUM(Enum);
};

class WlrKeyboardFocus: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	QML_UNCREATABLE("WlrKeyboardFocus only holds enum values.");

public:
	enum Enum : quint8 { None = 0, Exclusive = 1, OnDemand = 2 };
	Q_ENUM(Enum);
};

// What a configuration sets with `WlrLayershell.layer: ...` on a panel.
class WlrLayershell: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	QML_UNCREATABLE("Set WlrLayershell properties on a PanelWindow.");
	QML_ATTACHED(WlrLayershell);
	// clang-format off
	Q_PROPERTY(qs::sophia::compat::WlrLayer::Enum layer MEMBER mLayer NOTIFY layerChanged);
	Q_PROPERTY(QString namespace MEMBER mNamespace NOTIFY namespaceChanged);
	Q_PROPERTY(qs::sophia::compat::WlrKeyboardFocus::Enum keyboardFocus MEMBER mKeyboardFocus NOTIFY keyboardFocusChanged);
	Q_PROPERTY(Qt::CursorShape cursorShape MEMBER mCursorShape NOTIFY cursorShapeChanged);
	// clang-format on

public:
	explicit WlrLayershell(QObject* parent): QObject(parent) {}

	// The values set on a panel, or null when its configuration set none.
	static WlrLayershell* of(QObject* panel);
	static WlrLayershell* qmlAttachedProperties(QObject* object);

	WlrLayer::Enum mLayer = WlrLayer::Top;
	QString mNamespace;
	WlrKeyboardFocus::Enum mKeyboardFocus = WlrKeyboardFocus::None;
	Qt::CursorShape mCursorShape = Qt::ArrowCursor;

signals:
	void layerChanged();
	void namespaceChanged();
	void keyboardFocusChanged();
	void cursorShapeChanged();
};

} // namespace qs::sophia::compat
