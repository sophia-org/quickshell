#pragma once

#include <qobject.h>
#include <qtmetamacros.h>

class TestSophiaBar: public QObject {
	Q_OBJECT;

private slots:
	static void initTestCase();
	void cleanup();
	void reloadKeepsTheBar();
	void recreatedPanelTakesOver();
	void hiddenBarIsEmpty();
	void idsLastAsLongAsItems();
	void cancelledFramesKeepShownTargets();
	void staleClickIsDropped();
	void popupIsThePopout();
	void newestPopupWins();
	void closedPopupHides();
	void resizedPopupOpensAgain();
	void movedPopupOpensAgain();
	void popupFollowsItsAnchorItem();
	void emptyPopupWaitsForItsSize();
	void goneOrMisplacedPopup();
	void workspacesHaveTheirOwnTargets();
	void pointerAreaFollowsDragsAndSteps();
	void otherPanelsAreNotDrawn();
	void reloadedBarDoesNotWarn();
};
