#pragma once

#include <QList>
#include <QString>
#include <QStringList>

/// Reading the output of NetworkManager's command line tool, nmcli, in its
/// terse (-t) form. WWifiSettings runs nmcli; this only parses what it prints,
/// so that the parsing can be tested without NetworkManager.
namespace mixxx {
namespace nmcli {

/// One network from `nmcli -t -f IN-USE,SSID,SIGNAL,SECURITY device wifi
/// list`, with every access point of the same name folded into one entry.
struct WifiNetwork {
    QString ssid;
    /// 0..100, the strongest access point's.
    int signal = 0;
    /// As nmcli prints it, e.g. "WPA2", "WPA1 WPA2", "WPA3", "WPA2 802.1X";
    /// empty for an open network.
    QString security;
    bool inUse = false;

    bool isOpen() const {
        return security.isEmpty();
    }
    /// 802.1X (WPA Enterprise) needs a user name as well as a password.
    bool isEnterprise() const {
        return security.contains(QStringLiteral("802.1X"));
    }
};

/// One device from `nmcli -t -f GENERAL.DEVICE,GENERAL.TYPE,GENERAL.STATE,
/// GENERAL.CONNECTION,IP4.ADDRESS device show`.
struct Device {
    QString name;
    /// e.g. "wifi", "ethernet", "loopback".
    QString type;
    /// e.g. "connected", "disconnected", "unavailable", "connecting
    /// (getting IP configuration)"; the number nmcli puts in front is dropped.
    QString state;
    /// The active connection's (profile's) name, if any.
    QString connection;
    /// Addresses without their prefix length, e.g. "192.168.1.43".
    QStringList addresses;

    bool isConnected() const {
        return state == QStringLiteral("connected");
    }
};

/// Splits one line of terse output into its fields: they are separated by
/// ':', and a ':' or '\' inside a field is escaped with a '\'.
QStringList splitTerseLine(const QString& line);

/// Networks with a name (hidden ones are left out), the one in use first,
/// then by signal, strongest first.
QList<WifiNetwork> parseWifiList(const QString& output);

QList<Device> parseDeviceShow(const QString& output);

/// The names of the Wi-Fi profiles in `nmcli -t -f NAME,TYPE connection show`.
QStringList parseWifiProfileNames(const QString& output);

} // namespace nmcli
} // namespace mixxx
