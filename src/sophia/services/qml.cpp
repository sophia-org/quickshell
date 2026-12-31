#include "qml.hpp"
#include <algorithm>
#include <cstdint>

#include <qnumeric.h>
#include <qobject.h>
#include <qstring.h>
#include <qtypes.h>
#include <qvariant.h>

#include "client.hpp"
#include "sdk.hpp"

namespace qs::sophia::services {

namespace {

SophiaVolume::Endpoint endpoint(const sophia_service_endpoint& from, bool mayAct) {
	auto to = SophiaVolume::Endpoint();
	if ((from.present & SOPHIA_SERVICE_LEVEL) != 0) to.level = from.level_permille / 1000.0;
	if ((from.present & SOPHIA_SERVICE_MUTED) != 0) to.muted = from.muted;
	if ((from.present & SOPHIA_SERVICE_DEFAULT) != 0) to.device = from.default_device;
	for (auto i = 0; i < from.device_count; i++) {
		const auto& device = from.devices[i]; // NOLINT: the SDK checked the count
		const auto name = QString::fromUtf8(device.name);
		if (device.id == to.device) to.name = name;
		to.devices.append(QVariantMap {{"id", device.id}, {"name", name}});
	}
	// Session takes a level or a mute for the default device only.
	const auto can = mayAct ? from.can_change : 0;
	to.canSetLevel = to.device != 0 && (can & SOPHIA_SERVICE_LEVEL) != 0;
	to.canMute = to.device != 0 && (can & SOPHIA_SERVICE_MUTED) != 0;
	to.canChoose = (can & SOPHIA_SERVICE_DEFAULT) != 0;
	return to;
}

// What is shown names the target and the device, not what is now current.
void setLevel(quint64 target, quint16 direction, const SophiaVolume::Endpoint& shown, qreal level) {
	if (!shown.canSetLevel || qIsNaN(level)) return;
	const auto value = static_cast<quint16>(qRound(qBound(0.0, level, 1.0) * 1000));
	ServicesClient::instance()->act(target, {SOPHIA_SERVICE_SET_LEVEL, direction, shown.device, value});
}

void setMuted(quint64 target, quint16 direction, const SophiaVolume::Endpoint& shown, bool muted) {
	if (!shown.canMute) return;
	const auto value = static_cast<quint16>(muted ? 1 : 0);
	ServicesClient::instance()->act(target, {SOPHIA_SERVICE_SET_MUTE, direction, shown.device, value});
}

void setDevice(quint64 target, quint16 direction, const SophiaVolume::Endpoint& shown, quint32 id) {
	const auto listed = std::ranges::any_of(shown.devices, [id](const auto& device) {
		return device.toMap().value("id").toUInt() == id;
	});
	if (!shown.canChoose || !listed) return;
	ServicesClient::instance()->act(target, {SOPHIA_SERVICE_SET_DEFAULT, direction, id, 0});
}

} // namespace

SophiaSystem::SophiaSystem(QObject* parent): QObject(parent) {
	QObject::connect(ServicesClient::instance(), &ServicesClient::updated, this, &SophiaSystem::update);
	this->update();
}

void SophiaSystem::update() {
	auto next = Value();
	uint64_t generation = 0;
	sophia_service_facts facts {};
	if (sophia_service_system(ServicesClient::instance()->session(), &generation, &facts) != 0
	    && facts.state == SOPHIA_SERVICE_AVAILABLE)
	{
		next.available = true;
		if ((facts.present & SOPHIA_SERVICE_CPU_BUSY) != 0) next.cpuBusy = facts.cpu_busy_permille / 1000.0;
		if ((facts.present & SOPHIA_SERVICE_LOGICAL_CPUS) != 0) next.logicalCpus = facts.logical_cpus;
		if ((facts.present & SOPHIA_SERVICE_MEMORY) != 0) {
			next.memoryTotal = static_cast<qreal>(facts.memory_total_bytes);
			next.memoryUsed = static_cast<qreal>(facts.memory_used_bytes);
		}
		if ((facts.present & SOPHIA_SERVICE_SWAP) != 0) {
			next.swapTotal = static_cast<qreal>(facts.swap_total_bytes);
			next.swapUsed = static_cast<qreal>(facts.swap_used_bytes);
		}
	}
	if (next == this->value) return;
	this->value = next;
	emit this->changed();
}

SophiaBattery::SophiaBattery(QObject* parent): QObject(parent) {
	QObject::connect(ServicesClient::instance(), &ServicesClient::updated, this, &SophiaBattery::update);
	this->update();
}

void SophiaBattery::update() {
	auto next = Value();
	uint64_t generation = 0;
	sophia_service_battery_facts facts {};
	if (sophia_service_battery(ServicesClient::instance()->session(), &generation, &facts) != 0
	    && facts.state == SOPHIA_SERVICE_AVAILABLE)
	{
		next.available = true;
		if ((facts.present & SOPHIA_SERVICE_CHARGE) != 0) next.charge = facts.charge_permille / 1000.0;
		if ((facts.present & SOPHIA_SERVICE_FLOW) != 0) next.flow = static_cast<Flow>(facts.flow);
		if ((facts.present & SOPHIA_SERVICE_EXTERNAL_POWER) != 0) next.externalPower = facts.external_power;
		if ((facts.present & SOPHIA_SERVICE_TIME_LEFT) != 0) next.timeLeft = facts.time_left_seconds;
	}
	if (next == this->value) return;
	this->value = next;
	emit this->changed();
}

SophiaVolume::SophiaVolume(QObject* parent): QObject(parent) {
	QObject::connect(ServicesClient::instance(), &ServicesClient::updated, this, &SophiaVolume::update);
	this->update();
}

void SophiaVolume::update() {
	auto next = Value();
	uint64_t generation = 0;
	uint64_t target = 0;
	sophia_service_volume_facts facts {};
	if (sophia_service_volume(ServicesClient::instance()->session(), &generation, &target, &facts) != 0
	    && facts.state == SOPHIA_SERVICE_AVAILABLE)
	{
		const auto mayAct = ServicesClient::instance()->mayAct();
		next.available = true;
		next.target = target;
		next.output = endpoint(facts.output, mayAct);
		next.input = endpoint(facts.input, mayAct);
	}
	if (next == this->value) return;
	this->value = next;
	emit this->changed();
}

void SophiaVolume::setOutputLevel(qreal level) {
	setLevel(this->value.target, SOPHIA_SERVICE_OUTPUT, this->value.output, level);
}
void SophiaVolume::setInputLevel(qreal level) {
	setLevel(this->value.target, SOPHIA_SERVICE_INPUT, this->value.input, level);
}
void SophiaVolume::setOutputMuted(bool muted) {
	setMuted(this->value.target, SOPHIA_SERVICE_OUTPUT, this->value.output, muted);
}
void SophiaVolume::setInputMuted(bool muted) {
	setMuted(this->value.target, SOPHIA_SERVICE_INPUT, this->value.input, muted);
}
void SophiaVolume::setOutputDevice(quint32 id) {
	setDevice(this->value.target, SOPHIA_SERVICE_OUTPUT, this->value.output, id);
}
void SophiaVolume::setInputDevice(quint32 id) {
	setDevice(this->value.target, SOPHIA_SERVICE_INPUT, this->value.input, id);
}

SophiaNetwork::SophiaNetwork(QObject* parent): QObject(parent) {
	QObject::connect(ServicesClient::instance(), &ServicesClient::updated, this, &SophiaNetwork::update);
	this->update();
}

void SophiaNetwork::update() {
	auto next = Value();
	uint64_t generation = 0;
	sophia_service_network_facts facts {};
	if (sophia_service_network(ServicesClient::instance()->session(), &generation, &facts) != 0
	    && facts.state == SOPHIA_SERVICE_AVAILABLE)
	{
		next.available = true;
		next.connection = static_cast<Connection>(facts.connection);
		if ((facts.present & SOPHIA_SERVICE_RECEIVED) != 0) {
			next.received = static_cast<qreal>(facts.received_bytes_per_second);
		}
		if ((facts.present & SOPHIA_SERVICE_SENT) != 0) {
			next.sent = static_cast<qreal>(facts.sent_bytes_per_second);
		}
	}
	if (next == this->value) return;
	this->value = next;
	emit this->changed();
}

} // namespace qs::sophia::services
