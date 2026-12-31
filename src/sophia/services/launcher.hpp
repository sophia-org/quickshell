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

///! One application that Sophia can start.
class SophiaApplication {
	Q_GADGET;
	QML_VALUE_TYPE(sophiaApplication);
	/// What Sophia knows it by, for @@SophiaLauncherRow.slot.
	Q_PROPERTY(int slot MEMBER slot);
	Q_PROPERTY(QString label MEMBER label);
	/// More words to find it by.
	Q_PROPERTY(QString keywords MEMBER keywords);
	/// One that is not available can be drawn, but it cannot be a row.
	Q_PROPERTY(bool available MEMBER available);

public:
	int slot = 0;
	QString label;
	QString keywords;
	bool available = false;

	bool operator==(const SophiaApplication&) const = default;
};

// What the launcher's connection last read, and the text that its edits made.
class LauncherFeed: public QObject {
	Q_OBJECT;

public:
	static LauncherFeed* instance();

	void setApplications(const QList<SophiaApplication>& next);
	// A new opening starts with no text.
	void setOpened(bool next);
	// One of qs_launcher_input. False if it did nothing.
	bool input(quint16 kind, const QString& text);

	QList<SophiaApplication> applications;
	bool opened = false;
	QString query;
	qsizetype cursor = 0;

signals:
	void applicationsChanged();
	void openedChanged();
	void queryChanged();
	void previous();
	void next();
	void previousPage();
	void nextPage();
	void first();
	void last();

private:
	void edit(const QString& query, qsizetype cursor);
};

///! Sophia's application launcher, in the process that Sophia starts for it.
/// Sophia opens and closes it, and sends the user's edits and never their keys.
/// It starts the selected @@SophiaLauncherRow on Enter, or one that is clicked,
/// so there is no function for that.
class SophiaLauncher: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	QML_SINGLETON;
	Q_PROPERTY(bool opened READ opened NOTIFY openedChanged);
	/// What the user has typed since it opened.
	Q_PROPERTY(QString query READ query NOTIFY queryChanged);
	/// Where the next character goes in @@query.
	Q_PROPERTY(int cursor READ cursor NOTIFY queryChanged);
	/// A list of @@SophiaApplication.
	Q_PROPERTY(QVariantList applications READ applications NOTIFY applicationsChanged);

public:
	explicit SophiaLauncher(QObject* parent = nullptr);

	[[nodiscard]] static bool opened() { return LauncherFeed::instance()->opened; }
	[[nodiscard]] static QString query() { return LauncherFeed::instance()->query; }
	[[nodiscard]] static int cursor() {
		return static_cast<int>(LauncherFeed::instance()->cursor);
	}
	[[nodiscard]] static QVariantList applications();

signals:
	void openedChanged();
	void queryChanged();
	void applicationsChanged();
	/// The user wants another row. Select it before the handler returns.
	void previous();
	void next();
	void previousPage();
	void nextPage();
	void first();
	void last();
};

///! Marks what shows an application in a SophiaLauncherWindow.
/// Fill the item with it. Sophia takes at most 32 that do not overlap, each for
/// another application that is available. While none that can be seen is
/// selected, neither Enter nor a click does anything.
class SophiaLauncherRow: public QQuickItem {
	Q_OBJECT;
	QML_ELEMENT;
	/// @@SophiaApplication.slot.
	Q_PROPERTY(int slot MEMBER slot NOTIFY slotChanged);
	/// If Enter starts it.
	Q_PROPERTY(bool selected MEMBER selected NOTIFY selectedChanged);

public:
	using QQuickItem::QQuickItem;

	int slot = 0;
	bool selected = false;

signals:
	void slotChanged();
	void selectedChanged();
};

} // namespace qs::sophia::services
