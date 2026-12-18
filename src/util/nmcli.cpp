#include "util/nmcli.h"

#include <algorithm>

namespace mixxx {
namespace nmcli {

QStringList splitTerseLine(const QString& line) {
    QStringList fields;
    QString field;
    for (int i = 0; i < line.size(); ++i) {
        const QChar c = line.at(i);
        if (c == QLatin1Char('\\') && i + 1 < line.size()) {
            field.append(line.at(++i));
        } else if (c == QLatin1Char(':')) {
            fields.append(field);
            field.clear();
        } else {
            field.append(c);
        }
    }
    fields.append(field);
    return fields;
}

QList<WifiNetwork> parseWifiList(const QString& output) {
    QList<WifiNetwork> networks;
    const QStringList lines = output.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString& line : lines) {
        const QStringList fields = splitTerseLine(line.trimmed());
        if (fields.size() < 4) {
            continue;
        }
        const QString ssid = fields.at(1);
        if (ssid.isEmpty()) {
            continue;
        }
        const bool inUse = fields.at(0).trimmed() == QStringLiteral("*");
        const int signal = fields.at(2).toInt();
        QString security = fields.at(3).trimmed();
        if (security == QStringLiteral("--")) {
            security.clear();
        }
        auto it = std::find_if(networks.begin(),
                networks.end(),
                [&ssid](const WifiNetwork& network) {
                    return network.ssid == ssid;
                });
        if (it == networks.end()) {
            networks.append(WifiNetwork{ssid, signal, security, inUse});
            continue;
        }
        it->inUse = it->inUse || inUse;
        if (signal > it->signal) {
            it->signal = signal;
            it->security = security;
        }
    }
    std::stable_sort(networks.begin(),
            networks.end(),
            [](const WifiNetwork& a, const WifiNetwork& b) {
                if (a.inUse != b.inUse) {
                    return a.inUse;
                }
                return a.signal > b.signal;
            });
    return networks;
}

QList<Device> parseDeviceShow(const QString& output) {
    QList<Device> devices;
    Device device;
    auto finish = [&devices, &device]() {
        if (!device.name.isEmpty()) {
            devices.append(device);
        }
        device = Device();
    };
    const QStringList lines = output.split(QLatin1Char('\n'));
    for (const QString& rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty()) {
            finish();
            continue;
        }
        // These values are not escaped: only the first ':' separates.
        const int colon = line.indexOf(QLatin1Char(':'));
        if (colon < 0) {
            continue;
        }
        const QString key = line.left(colon);
        const QString value = line.mid(colon + 1);
        if (key == QStringLiteral("GENERAL.DEVICE")) {
            // Each device starts with its name, even without a blank line.
            finish();
            device.name = value;
        } else if (key == QStringLiteral("GENERAL.TYPE")) {
            device.type = value;
        } else if (key == QStringLiteral("GENERAL.STATE")) {
            // "100 (connected)"
            const int open = value.indexOf(QLatin1Char('('));
            const int close = value.lastIndexOf(QLatin1Char(')'));
            device.state = open >= 0 && close > open
                    ? value.mid(open + 1, close - open - 1)
                    : value;
        } else if (key == QStringLiteral("GENERAL.CONNECTION")) {
            device.connection = value == QStringLiteral("--") ? QString() : value;
        } else if (key.startsWith(QStringLiteral("IP4.ADDRESS"))) {
            const QString address = value.section(QLatin1Char('/'), 0, 0);
            if (!address.isEmpty()) {
                device.addresses.append(address);
            }
        }
    }
    finish();
    return devices;
}

QStringList parseWifiProfileNames(const QString& output) {
    QStringList names;
    const QStringList lines = output.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString& line : lines) {
        const QStringList fields = splitTerseLine(line.trimmed());
        if (fields.size() >= 2 && fields.at(1) == QStringLiteral("802-11-wireless")) {
            names.append(fields.at(0));
        }
    }
    return names;
}

} // namespace nmcli
} // namespace mixxx
