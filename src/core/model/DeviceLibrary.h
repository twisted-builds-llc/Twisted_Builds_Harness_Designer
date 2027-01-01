// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #31: devices (engine ECUs, power boxes, dashes...) with the plugs a harness needs for them, their
// pins already named. One JSON file per device: those built in are in resources/device-library,
// whose README.md has the format; the user's own are beside the parts libraries (LibraryStore.h).

#include "model/Harness.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <map>
#include <optional>
#include <vector>

namespace tbh {

enum class DeviceKind { EngineEcu, TransmissionController, Power, Can, Dash, Sensor, Other };

// How the list of devices is sorted: made for the vehicle or added to it, and ECU or not.
enum class DeviceGroup { AftermarketEcu, AftermarketDevice, FactoryEcu, FactoryDevice };

// Where each pin sits in a plug. `rows` as they look from `wireSide` (true: where the wires go
// in; false: the mating face), pin names split by spaces, "." for an empty place. A row with
// fewer places than the longest is centered.
struct PlugFace
{
    enum class Latch { None, Top, Bottom, Left, Right, Ends };

    QStringList rows;
    bool wireSide = true;
    Latch latch = Latch::None;
    QString source; // whose drawing the arrangement was read from

    bool operator==(const PlugFace &) const = default;
};

struct DevicePin
{
    QString label;
    QString circuit; // "N/C": not used (namesCircuit()); empty only in a user's own
    QString color;   // of the maker's own loom, e.g. "violet/brown"; empty = not given

    bool operator==(const DevicePin &) const = default;
};

// One plug of the harness that goes to the device.
struct DevicePlug
{
    QString label;
    QString partNumber;
    QString manufacturer;
    QString description;
    Gender gender = Gender::None;
    std::vector<DevicePin> pins;
    std::optional<PlugFace> face;
    QByteArray picture; // a photo or drawing (as Connector::picture), used when there is no face

    bool operator==(const DevicePlug &) const = default;
};

// What a later firmware of the device adds to its pins: pin label -> circuit.
struct DeviceFirmware
{
    QString name;
    QString url;
    std::map<QString, QString> pins;

    bool operator==(const DeviceFirmware &) const = default;
};

struct Device
{
    QString id;
    DeviceKind kind = DeviceKind::Other;
    DeviceGroup group = DeviceGroup::AftermarketDevice;
    QString manufacturer;
    QString name;
    QString shortName; // for connector labels; empty = name
    QString notes;
    QString sourceTitle; // the document the pinout was read from; may be empty in a user's own
    QString sourceUrl;
    std::vector<DevicePlug> plugs;
    std::vector<DeviceFirmware> firmware;

    QString fullName() const { return manufacturer + u' ' + name; }
    bool operator==(const Device &) const = default;
};

QString deviceKindName(DeviceKind kind);
QString deviceGroupName(DeviceGroup group);
// The group of a device whose file names none (those saved before there were groups).
DeviceGroup defaultDeviceGroup(DeviceKind kind);

// Reads one device file. nullopt with `*error` set if anything in it is wrong: a missing name, a
// pin named twice, a face that leaves a pin out, a source that is not a web address.
std::optional<Device> readDevice(const QByteArray &json, QString *error);
// The device as a file readDevice() reads back the same.
QByteArray writeDevice(const Device &device);

// `text` as a device id, which is also its file's name: lowercase letters, digits and hyphens.
QString deviceIdFor(const QString &text);

// A connector drawn by the user as a plug of a device: its pins' names, circuits and maker colors,
// part and picture. `deviceLabel` is left off the front of its label, where deviceConnector() puts it.
DevicePlug plugFromConnector(const Connector &connector, const QString &deviceLabel);

// True if the connectors look like they were added from `device`, or are those it was saved from.
bool isFromDevice(const std::vector<Connector> &connectors, const Device &device);

// `device` with its plugs as the connectors have them now. A connector that is none of its plugs is
// added as a new one; plugs that none of the connectors is stay as they are.
struct DeviceUpdate
{
    Device device;
    QStringList replaced, added, kept; // plug labels
};
DeviceUpdate updatedDevice(const Device &device, const std::vector<Connector> &connectors);

// True if every word of `query` is in the device's maker, name, group, kind or plugs.
bool deviceMatches(const Device &device, const QString &query);

// The circuits of `plug` with the named firmware's additions ("" = none).
std::vector<DevicePin> devicePins(const Device &device, size_t plug, const QString &firmware);

// The plug as a connector with new ids, its pinout locked. The notes say where it comes from.
Connector deviceConnector(const Device &device, size_t plug, const QString &firmware = {});

// The plug from the wire side as an SVG, with its pin names; empty if `face` has no pins.
QByteArray plugFaceSvg(const PlugFace &face);

} // namespace tbh
