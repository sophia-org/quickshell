#pragma once

#include <qobject.h>
#include <qqmlintegration.h>
#include <qstring.h>
#include <qtmetamacros.h>
#include <qtypes.h>
#include <qvariant.h>

// Host facts that Sophia's Session passes on from its providers. In every
// type, `available` is false and all else unknown when the bar has no grant for
// the service, no provider serves it, the screen is locked or the host cannot
// supply it. An unknown number is -1, never 0.

namespace qs::sophia::services {

///! Processor and memory use, from Sophia.
class SophiaSystem: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	QML_SINGLETON;
	/// If there are current facts.
	Q_PROPERTY(bool available READ available NOTIFY changed);
	/// Share of processor time in use over all processors, from 0 to 1.
	Q_PROPERTY(qreal cpuBusy READ cpuBusy NOTIFY changed);
	/// Processors online.
	Q_PROPERTY(int logicalCpus READ logicalCpus NOTIFY changed);
	/// Physical memory in bytes.
	Q_PROPERTY(qreal memoryTotal READ memoryTotal NOTIFY changed);
	Q_PROPERTY(qreal memoryUsed READ memoryUsed NOTIFY changed);
	/// Swap in bytes. A total of 0 means that the host has none.
	Q_PROPERTY(qreal swapTotal READ swapTotal NOTIFY changed);
	Q_PROPERTY(qreal swapUsed READ swapUsed NOTIFY changed);

public:
	explicit SophiaSystem(QObject* parent = nullptr);

	[[nodiscard]] bool available() const { return this->value.available; }
	[[nodiscard]] qreal cpuBusy() const { return this->value.cpuBusy; }
	[[nodiscard]] int logicalCpus() const { return this->value.logicalCpus; }
	[[nodiscard]] qreal memoryTotal() const { return this->value.memoryTotal; }
	[[nodiscard]] qreal memoryUsed() const { return this->value.memoryUsed; }
	[[nodiscard]] qreal swapTotal() const { return this->value.swapTotal; }
	[[nodiscard]] qreal swapUsed() const { return this->value.swapUsed; }

signals:
	void changed();

private:
	struct Value {
		bool available = false;
		qreal cpuBusy = -1;
		int logicalCpus = -1;
		qreal memoryTotal = -1;
		qreal memoryUsed = -1;
		qreal swapTotal = -1;
		qreal swapUsed = -1;
		bool operator==(const Value&) const = default;
	};

	void update();
	Value value;
};

///! All batteries that power the host, as one, from Sophia.
class SophiaBattery: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	QML_SINGLETON;
	/// If there are current facts. False on a host without a battery.
	Q_PROPERTY(bool available READ available NOTIFY changed);
	/// Energy left, from 0 to 1.
	Q_PROPERTY(qreal charge READ charge NOTIFY changed);
	Q_PROPERTY(qs::sophia::services::SophiaBattery::Flow flow READ flow NOTIFY changed);
	/// 1 with power from outside and 0 without.
	Q_PROPERTY(int externalPower READ externalPower NOTIFY changed);
	/// Seconds until empty while discharging, or until full while charging.
	Q_PROPERTY(qreal timeLeft READ timeLeft NOTIFY changed);

public:
	enum Flow : quint8 {
		UnknownFlow = 0,
		Discharging = 1,
		Charging = 2,
		Full = 3,
		/// On external power, but neither charging nor full.
		Holding = 4,
	};
	Q_ENUM(Flow);

	explicit SophiaBattery(QObject* parent = nullptr);

	[[nodiscard]] bool available() const { return this->value.available; }
	[[nodiscard]] qreal charge() const { return this->value.charge; }
	[[nodiscard]] Flow flow() const { return this->value.flow; }
	[[nodiscard]] int externalPower() const { return this->value.externalPower; }
	[[nodiscard]] qreal timeLeft() const { return this->value.timeLeft; }

signals:
	void changed();

private:
	struct Value {
		bool available = false;
		qreal charge = -1;
		Flow flow = UnknownFlow;
		int externalPower = -1;
		qreal timeLeft = -1;
		bool operator==(const Value&) const = default;
	};

	void update();
	Value value;
};

///! The default sound output and input, from Sophia.
/// Each function asks the host for a change, and the properties change only when
/// the host reports it. A change can be refused, fail or be lost, and is never
/// tried again. A function does nothing if its `Can` property is false. The first
/// refusal for want of a grant makes them all false.
class SophiaVolume: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	QML_SINGLETON;
	/// If there are current facts.
	Q_PROPERTY(bool available READ available NOTIFY changed);
	/// Position of the host's own control, from 0 to 1. Unknown for a device
	/// without one.
	Q_PROPERTY(qreal outputLevel READ outputLevel NOTIFY changed);
	/// 1 if muted and 0 if not.
	Q_PROPERTY(int outputMuted READ outputMuted NOTIFY changed);
	/// The device's name, which can name a person. Empty if there is none.
	Q_PROPERTY(QString outputName READ outputName NOTIFY changed);
	Q_PROPERTY(qreal inputLevel READ inputLevel NOTIFY changed);
	/// 1 if the host reports it muted. That does not prove a microphone is off.
	Q_PROPERTY(int inputMuted READ inputMuted NOTIFY changed);
	Q_PROPERTY(QString inputName READ inputName NOTIFY changed);
	Q_PROPERTY(bool outputCanSetLevel READ outputCanSetLevel NOTIFY changed);
	Q_PROPERTY(bool outputCanMute READ outputCanMute NOTIFY changed);
	Q_PROPERTY(bool outputCanChoose READ outputCanChoose NOTIFY changed);
	Q_PROPERTY(bool inputCanSetLevel READ inputCanSetLevel NOTIFY changed);
	Q_PROPERTY(bool inputCanMute READ inputCanMute NOTIFY changed);
	Q_PROPERTY(bool inputCanChoose READ inputCanChoose NOTIFY changed);
	/// Up to 8 devices that can be the default, each with an `id` and a `name`.
	Q_PROPERTY(QVariantList outputDevices READ outputDevices NOTIFY changed);
	Q_PROPERTY(QVariantList inputDevices READ inputDevices NOTIFY changed);
	/// Changes with the devices, a default or the provider, and not with a level.
	/// Make controls anew when it does, so that a click on an old picture is lost.
	Q_PROPERTY(QString target READ target NOTIFY changed);

public:
	explicit SophiaVolume(QObject* parent = nullptr);

	[[nodiscard]] bool available() const { return this->value.available; }
	[[nodiscard]] qreal outputLevel() const { return this->value.output.level; }
	[[nodiscard]] int outputMuted() const { return this->value.output.muted; }
	[[nodiscard]] QString outputName() const { return this->value.output.name; }
	[[nodiscard]] qreal inputLevel() const { return this->value.input.level; }
	[[nodiscard]] int inputMuted() const { return this->value.input.muted; }
	[[nodiscard]] QString inputName() const { return this->value.input.name; }
	[[nodiscard]] bool outputCanSetLevel() const { return this->value.output.canSetLevel; }
	[[nodiscard]] bool outputCanMute() const { return this->value.output.canMute; }
	[[nodiscard]] bool outputCanChoose() const { return this->value.output.canChoose; }
	[[nodiscard]] bool inputCanSetLevel() const { return this->value.input.canSetLevel; }
	[[nodiscard]] bool inputCanMute() const { return this->value.input.canMute; }
	[[nodiscard]] bool inputCanChoose() const { return this->value.input.canChoose; }
	[[nodiscard]] QVariantList outputDevices() const { return this->value.output.devices; }
	[[nodiscard]] QVariantList inputDevices() const { return this->value.input.devices; }
	[[nodiscard]] QString target() const { return QString::number(this->value.target); }

	/// From 0 to 1. It does not unmute.
	Q_INVOKABLE void setOutputLevel(qreal level);
	Q_INVOKABLE void setInputLevel(qreal level);
	Q_INVOKABLE void setOutputMuted(bool muted);
	Q_INVOKABLE void setInputMuted(bool muted);
	/// Makes the device with this `id` the default. A host with one default for
	/// both directions changes both.
	Q_INVOKABLE void setOutputDevice(quint32 id);
	Q_INVOKABLE void setInputDevice(quint32 id);

	struct Endpoint {
		qreal level = -1;
		int muted = -1;
		QString name;
		quint32 device = 0;
		QVariantList devices;
		bool canSetLevel = false;
		bool canMute = false;
		bool canChoose = false;
		bool operator==(const Endpoint&) const = default;
	};

signals:
	void changed();

private:
	struct Value {
		bool available = false;
		quint64 target = 0;
		Endpoint output;
		Endpoint input;
		bool operator==(const Value&) const = default;
	};

	void update();
	Value value;
};

///! The host's main network connection, from Sophia.
class SophiaNetwork: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	QML_SINGLETON;
	/// If there are current facts.
	Q_PROPERTY(bool available READ available NOTIFY changed);
	/// A connection does not prove that the internet can be reached.
	Q_PROPERTY(qs::sophia::services::SophiaNetwork::Connection connection READ connection NOTIFY changed);
	/// Bytes per second. Unknown at first and after the connection changes.
	Q_PROPERTY(qreal received READ received NOTIFY changed);
	Q_PROPERTY(qreal sent READ sent NOTIFY changed);

public:
	enum Connection : quint8 {
		UnknownConnection = 0,
		Disconnected = 1,
		Wired = 2,
		Wifi = 3,
		/// Connected, by a kind that is not known.
		Other = 4,
	};
	Q_ENUM(Connection);

	explicit SophiaNetwork(QObject* parent = nullptr);

	[[nodiscard]] bool available() const { return this->value.available; }
	[[nodiscard]] Connection connection() const { return this->value.connection; }
	[[nodiscard]] qreal received() const { return this->value.received; }
	[[nodiscard]] qreal sent() const { return this->value.sent; }

signals:
	void changed();

private:
	struct Value {
		bool available = false;
		Connection connection = UnknownConnection;
		qreal received = -1;
		qreal sent = -1;
		bool operator==(const Value&) const = default;
	};

	void update();
	Value value;
};

} // namespace qs::sophia::services
