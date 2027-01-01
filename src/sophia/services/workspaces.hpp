#pragma once

#include <qlist.h>
#include <qobject.h>
#include <qqmlintegration.h>
#include <qquickitem.h>
#include <qstring.h>
#include <qtmetamacros.h>
#include <qtypes.h>
#include <qvariant.h>

namespace qs::sophia::services {

///! One workspace, from Sophia's window manager.
class SophiaWorkspace {
	Q_GADGET;
	QML_VALUE_TYPE(sophiaWorkspace);
	Q_PROPERTY(QString name MEMBER name);
	/// If it is the one on its screen.
	Q_PROPERTY(bool active MEMBER active);
	Q_PROPERTY(bool occupied MEMBER occupied);
	Q_PROPERTY(bool urgent MEMBER urgent);
	/// The name of the screen that it is on, as in @@Quickshell.ShellScreen.name.
	Q_PROPERTY(QString screen MEMBER screen);

public:
	QString name;
	QString screen;
	bool active = false;
	bool occupied = false;
	bool urgent = false;
	// What Sophia knows it by. An action of 0 means that it cannot be chosen.
	quint64 id = 0;
	quint64 action = 0;

	bool operator==(const SophiaWorkspace&) const = default;
};

// What the bar's connection last read.
class WorkspaceFeed: public QObject {
	Q_OBJECT;

public:
	static WorkspaceFeed* instance();
	// False if nothing changed.
	bool set(const QList<SophiaWorkspace>& next);

	QList<SophiaWorkspace> list;

signals:
	void changed();
};

///! The workspaces of every screen with a bar, from Sophia.
/// To let the user go to one, put a @@SophiaWorkspaceArea over what shows it.
class SophiaWorkspaces: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	QML_SINGLETON;
	/// A list of @@SophiaWorkspace in the window manager's order. Empty when there
	/// is no connection to Sophia.
	Q_PROPERTY(QVariantList workspaces READ workspaces NOTIFY changed);

public:
	explicit SophiaWorkspaces(QObject* parent = nullptr);

	[[nodiscard]] static QVariantList workspaces();

signals:
	void changed();
};

///! A part of the bar that goes to a workspace when it is clicked.
/// Sophia acts on the click itself, and only on one that the user made there. So
/// there is no function for it, and no item gets the click, not even one above.
class SophiaWorkspaceArea: public QQuickItem {
	Q_OBJECT;
	QML_ELEMENT;
	/// One of @@SophiaWorkspaces.workspaces.
	Q_PROPERTY(qs::sophia::services::SophiaWorkspace workspace MEMBER workspace NOTIFY workspaceChanged);

public:
	using QQuickItem::QQuickItem;

	SophiaWorkspace workspace;

signals:
	void workspaceChanged();
};

} // namespace qs::sophia::services
