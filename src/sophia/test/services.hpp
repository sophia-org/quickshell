#pragma once

#include <qobject.h>
#include <qtmetamacros.h>

class TestSophiaServices: public QObject {
	Q_OBJECT;

private slots:
	void initTestCase();
	void init();
	void cleanup();
	void readsEachService();
	void signalsOnlyChanges();
	void hidesWhatIsNotCurrent();
	void isQuietWhenNothingHappens();
	void survivesTheEndOfTheConnection();
	void survivesARefusedLogin();
	void survivesAMissingSocket();
	void bindsInQml();
	void sendsWhatWasShown();
	void sendsOneAtATimeAndTheNewest();
	void neverRepeats_data();
	void neverRepeats();
	void withoutAGrantNothingCanChange();
	void aLockDropsWhatWaits();
	void goneDevicesGetNothing();
	void anotherProviderStartsAnew();
	void actsFromQml();
};
