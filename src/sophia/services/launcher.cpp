#include "launcher.hpp"

#include <qlist.h>
#include <qobject.h>
#include <qstring.h>
#include <qtextboundaryfinder.h>
#include <qtypes.h>
#include <qvariant.h>

#include "../launcher.h"

namespace qs::sophia::services {

namespace {

// As much as Sophia sends at once.
constexpr qsizetype MAX_QUERY_BYTES = 256;

// A step over what the user sees as one character.
qsizetype step(const QString& text, qsizetype from, bool back) {
	auto finder = QTextBoundaryFinder(QTextBoundaryFinder::Grapheme, text);
	finder.setPosition(from);
	const auto to = back ? finder.toPreviousBoundary() : finder.toNextBoundary();
	return to < 0 ? from : to;
}

qsizetype wordStart(const QString& text, qsizetype from) {
	while (from > 0 && text.at(from - 1).isSpace()) from--;
	while (from > 0 && !text.at(from - 1).isSpace()) from--;
	return from;
}

} // namespace

LauncherFeed* LauncherFeed::instance() {
	static auto* instance = new LauncherFeed(); // NOLINT: lives as long as the process
	return instance;
}

void LauncherFeed::setApplications(const QList<SophiaApplication>& next) {
	if (next == this->applications) return;
	this->applications = next;
	emit this->applicationsChanged();
}

void LauncherFeed::setOpened(bool next) {
	if (next) this->edit(QString(), 0);
	if (next == this->opened) return;
	this->opened = next;
	emit this->openedChanged();
}

void LauncherFeed::edit(const QString& query, qsizetype cursor) {
	if (query == this->query && cursor == this->cursor) return;
	this->query = query;
	this->cursor = cursor;
	emit this->queryChanged();
}

bool LauncherFeed::input(quint16 kind, const QString& text) {
	const auto before = this->query;
	const auto at = this->cursor;
	// Deletes what lies between the cursor and there.
	auto remove = [&](qsizetype to) {
		const auto start = qMin(at, to);
		this->edit(QString(before).remove(start, qAbs(at - to)), start);
	};

	switch (kind) {
	case QS_LAUNCHER_TEXT:
		if (before.toUtf8().size() + text.toUtf8().size() > MAX_QUERY_BYTES) return false;
		this->edit(QString(before).insert(at, text), at + text.size());
		break;
	case QS_LAUNCHER_LEFT: this->edit(before, step(before, at, true)); break;
	case QS_LAUNCHER_RIGHT: this->edit(before, step(before, at, false)); break;
	case QS_LAUNCHER_HOME: this->edit(before, 0); break;
	case QS_LAUNCHER_END: this->edit(before, before.size()); break;
	case QS_LAUNCHER_BACKSPACE: remove(step(before, at, true)); break;
	case QS_LAUNCHER_DELETE: remove(step(before, at, false)); break;
	case QS_LAUNCHER_DELETE_TO_START: remove(0); break;
	case QS_LAUNCHER_DELETE_TO_END: remove(before.size()); break;
	case QS_LAUNCHER_DELETE_WORD: remove(wordStart(before, at)); break;
	case QS_LAUNCHER_PREVIOUS: emit this->previous(); return true;
	case QS_LAUNCHER_NEXT: emit this->next(); return true;
	case QS_LAUNCHER_PREVIOUS_PAGE: emit this->previousPage(); return true;
	case QS_LAUNCHER_NEXT_PAGE: emit this->nextPage(); return true;
	case QS_LAUNCHER_FIRST: emit this->first(); return true;
	case QS_LAUNCHER_LAST: emit this->last(); return true;
	default: return false;
	}
	return this->query != before || this->cursor != at;
}

SophiaLauncher::SophiaLauncher(QObject* parent): QObject(parent) {
	auto* feed = LauncherFeed::instance();
	// clang-format off
	QObject::connect(feed, &LauncherFeed::openedChanged, this, &SophiaLauncher::openedChanged);
	QObject::connect(feed, &LauncherFeed::queryChanged, this, &SophiaLauncher::queryChanged);
	QObject::connect(feed, &LauncherFeed::applicationsChanged, this, &SophiaLauncher::applicationsChanged);
	QObject::connect(feed, &LauncherFeed::previous, this, &SophiaLauncher::previous);
	QObject::connect(feed, &LauncherFeed::next, this, &SophiaLauncher::next);
	QObject::connect(feed, &LauncherFeed::previousPage, this, &SophiaLauncher::previousPage);
	QObject::connect(feed, &LauncherFeed::nextPage, this, &SophiaLauncher::nextPage);
	QObject::connect(feed, &LauncherFeed::first, this, &SophiaLauncher::first);
	QObject::connect(feed, &LauncherFeed::last, this, &SophiaLauncher::last);
	// clang-format on
}

QVariantList SophiaLauncher::applications() {
	auto out = QVariantList();
	for (const auto& application: LauncherFeed::instance()->applications) {
		out.append(QVariant::fromValue(application));
	}
	return out;
}

} // namespace qs::sophia::services
