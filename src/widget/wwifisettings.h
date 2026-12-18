#pragma once

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QWidget>
#include <functional>

#include "util/nmcli.h"
#include "widget/wbasewidget.h"

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTimer;
class WOnScreenKeyboard;

/// A touch panel for joining a Wi-Fi network, for a Mixxx that runs as an
/// appliance with no desktop around it. It lists the networks in range, takes
/// a password on its own on-screen keyboard, and can forget a saved network.
///
/// It drives NetworkManager through nmcli, so it works on Linux with
/// NetworkManager and says so elsewhere. Changing a connection needs
/// NetworkManager's permission, which Debian and Raspberry Pi OS give a user
/// of the local, active session who is in the netdev or sudo group.
///
/// Nothing runs while the panel is hidden: it looks at the network when it is
/// shown, and every few seconds while it stays on screen.
class WWifiSettings : public QWidget, public WBaseWidget {
    Q_OBJECT
  public:
    explicit WWifiSettings(QWidget* pParent = nullptr);

  protected:
    bool event(QEvent* pEvent) override;
    void showEvent(QShowEvent* pEvent) override;
    void hideEvent(QHideEvent* pEvent) override;

  private:
    using Done = std::function<void(int exitCode, const QString& out, const QString& err)>;
    using SavedProfiles = QMap<QString, QString>; // SSID -> profile name

    struct Network : mixxx::nmcli::WifiNetwork {
        /// The saved profile for this network, if there is one.
        QString profile;
    };

    /// Runs nmcli with args, writing input to its standard input. Done is
    /// called once, also when nmcli cannot be started (exit code -1).
    void runNmcli(const QStringList& args, const QByteArray& input, Done done);
    void refresh(bool rescan);
    void refreshStatus(std::function<void()> then);
    void listNetworks(const QString& rescan,
            std::function<void(const QList<mixxx::nmcli::WifiNetwork>&)> then);
    void updateStatusText();
    void loadSavedProfiles(std::function<void(const SavedProfiles&)> then);
    void loadProfileSsids(QStringList names,
            SavedProfiles profiles,
            std::function<void(const SavedProfiles&)> then);
    void showNetworks();
    void selectNetwork();
    void connectSelected();
    void forgetSelected();
    void removeNewProfiles(const QString& ssid,
            const QStringList& before,
            std::function<void()> then);
    void setBusy(bool busy, const QString& message = QString());
    void showMessage(const QString& message);
    const Network* selectedNetwork() const;

    QLabel* m_pStatus;
    QListWidget* m_pList;
    QPushButton* m_pScan;
    QPushButton* m_pConnect;
    QPushButton* m_pForget;
    QLabel* m_pPrompt;
    QLineEdit* m_pPassword;
    QPushButton* m_pShowPassword;
    WOnScreenKeyboard* m_pKeyboard;
    QLabel* m_pMessage;
    QTimer* m_pStatusTimer;
    QTimer* m_pForgetTimer;

    QList<mixxx::nmcli::Device> m_devices;
    QList<Network> m_networks;
    /// Every saved Wi-Fi profile, also those for networks out of range.
    QStringList m_profileNames;
    QString m_selectedSsid;
    bool m_busy = false;
    bool m_available = true;
};
