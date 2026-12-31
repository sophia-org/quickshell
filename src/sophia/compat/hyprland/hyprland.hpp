#pragma once

// A stand-in for a module that this build leaves out, so that a shell written
// for it still loads unchanged.

#include <qlist.h>
#include <qnamespace.h>
#include <qobject.h>
#include <qpointer.h>
#include <qqml.h>
#include <qqmlintegration.h>
#include <qstring.h>
#include <qtmetamacros.h>
#include <qvariant.h>

namespace qs::sophia::compat {

// A list as the Hyprland module shows one: `.values` is what shells read.
class EmptyModel: public QObject {
	Q_OBJECT;
	Q_PROPERTY(QVariantList values READ values CONSTANT);

public:
	using QObject::QObject;
	[[nodiscard]] static QVariantList values() { return {}; }
};

class Hyprland: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	QML_SINGLETON;
	Q_PROPERTY(QObject* monitors READ model CONSTANT);
	Q_PROPERTY(QObject* workspaces READ model CONSTANT);
	Q_PROPERTY(QObject* toplevels READ model CONSTANT);
	Q_PROPERTY(QObject* focusedMonitor READ none CONSTANT);
	Q_PROPERTY(QObject* focusedWorkspace READ none CONSTANT);
	Q_PROPERTY(QObject* activeToplevel READ none CONSTANT);

public:
	using QObject::QObject;

	[[nodiscard]] QObject* model() { return &this->mModel; }
	[[nodiscard]] static QObject* none() { return nullptr; }

	Q_INVOKABLE static QObject* monitorFor(QObject* /*screen*/) { return nullptr; }
	Q_INVOKABLE static void dispatch(const QString& /*request*/) {}
	Q_INVOKABLE static void refreshMonitors() {}
	Q_INVOKABLE static void refreshWorkspaces() {}
	Q_INVOKABLE static void refreshToplevels() {}

signals:
	void rawEvent(QVariant event);

private:
	EmptyModel mModel;
};

class HyprlandFocusGrab: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	Q_PROPERTY(bool active MEMBER mActive NOTIFY activeChanged);
	Q_PROPERTY(QList<QObject*> windows MEMBER mWindows NOTIFY windowsChanged);

public:
	explicit HyprlandFocusGrab(QObject* parent = nullptr);

signals:
	void activeChanged();
	void windowsChanged();
	void cleared();

private slots:
	// Sophia ends a popout itself: a press outside, a lock or a launcher. That
	// is what clears a grab here.
	void windowClosed();
	void watchWindows();

private:
	bool mActive = false;
	QList<QObject*> mWindows;
	QList<QPointer<QObject>> watched;
};

class GlobalShortcut: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	Q_PROPERTY(QString appid MEMBER mAppid NOTIFY changed);
	Q_PROPERTY(QString name MEMBER mName NOTIFY changed);
	Q_PROPERTY(QString description MEMBER mDescription NOTIFY changed);
	Q_PROPERTY(QString triggerDescription MEMBER mTrigger NOTIFY changed);
	Q_PROPERTY(bool pressed READ isPressed NOTIFY pressedChanged);

public:
	using QObject::QObject;
	[[nodiscard]] static bool isPressed() { return false; }

signals:
	void changed();
	void pressedChanged();
	void pressed();
	void released();

private:
	QString mAppid;
	QString mName;
	QString mDescription;
	QString mTrigger;
};

} // namespace qs::sophia::compat
