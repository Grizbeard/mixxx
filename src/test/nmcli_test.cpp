#include "util/nmcli.h"

#include <gtest/gtest.h>

using namespace mixxx::nmcli;

namespace {

TEST(NmcliTest, TerseFieldsUnescape) {
    EXPECT_EQ(QStringList({"*", "my:net", "76", "WPA2"}),
            splitTerseLine(QStringLiteral("*:my\\:net:76:WPA2")));
    EXPECT_EQ(QStringList({"", "back\\slash", "5", ""}),
            splitTerseLine(QStringLiteral(":back\\\\slash:5:")));
}

TEST(NmcliTest, WifiListFoldsAccessPointsAndSorts) {
    // As printed by: nmcli -t -f IN-USE,SSID,SIGNAL,SECURITY device wifi list
    const auto networks = parseWifiList(QStringLiteral(
            " :cafe:40:\n"
            " :home:55:WPA2\n"
            "*:home:76:WPA2\n"
            " :::WPA2\n" // a hidden network
            " :office:90:WPA2 802.1X\n"
            " :guest:20:--\n"));
    ASSERT_EQ(4, networks.size());
    EXPECT_EQ(QStringLiteral("home"), networks[0].ssid);
    EXPECT_TRUE(networks[0].inUse);
    EXPECT_EQ(76, networks[0].signal);
    EXPECT_EQ(QStringLiteral("office"), networks[1].ssid);
    EXPECT_TRUE(networks[1].isEnterprise());
    EXPECT_EQ(QStringLiteral("cafe"), networks[2].ssid);
    EXPECT_TRUE(networks[2].isOpen());
    EXPECT_EQ(QStringLiteral("guest"), networks[3].ssid);
    EXPECT_TRUE(networks[3].isOpen());
}

TEST(NmcliTest, DeviceShow) {
    // As printed by: nmcli -t -f GENERAL.DEVICE,GENERAL.TYPE,GENERAL.STATE,
    // GENERAL.CONNECTION,IP4.ADDRESS device show
    const auto devices = parseDeviceShow(QStringLiteral(
            "GENERAL.DEVICE:wlan0\n"
            "GENERAL.TYPE:wifi\n"
            "GENERAL.STATE:100 (connected)\n"
            "GENERAL.CONNECTION:netplan-wlan0-home\n"
            "IP4.ADDRESS[1]:192.168.1.43/24\n"
            "\n"
            "GENERAL.DEVICE:eth0\n"
            "GENERAL.TYPE:ethernet\n"
            "GENERAL.STATE:20 (unavailable)\n"
            "GENERAL.CONNECTION:\n"
            "\n"
            "GENERAL.DEVICE:lo\n"
            "GENERAL.TYPE:loopback\n"
            "GENERAL.STATE:100 (connected (externally))\n"
            "GENERAL.CONNECTION:lo\n"
            "IP4.ADDRESS[1]:127.0.0.1/8\n"));
    ASSERT_EQ(3, devices.size());
    EXPECT_EQ(QStringLiteral("wlan0"), devices[0].name);
    EXPECT_TRUE(devices[0].isConnected());
    EXPECT_EQ(QStringLiteral("netplan-wlan0-home"), devices[0].connection);
    EXPECT_EQ(QStringList({"192.168.1.43"}), devices[0].addresses);
    EXPECT_EQ(QStringLiteral("unavailable"), devices[1].state);
    EXPECT_TRUE(devices[1].connection.isEmpty());
    EXPECT_TRUE(devices[1].addresses.isEmpty());
    EXPECT_EQ(QStringLiteral("connected (externally)"), devices[2].state);
}

TEST(NmcliTest, WifiProfileNames) {
    EXPECT_EQ(QStringList({"netplan-wlan0-home", "cafe: upstairs"}),
            parseWifiProfileNames(QStringLiteral(
                    "netplan-wlan0-home:802-11-wireless\n"
                    "lo:loopback\n"
                    "netplan-eth0:802-3-ethernet\n"
                    "cafe\\: upstairs:802-11-wireless\n")));
}

} // namespace
