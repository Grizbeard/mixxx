#include "widget/wwifisettings.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QScroller>
#include <QSysInfo>
#include <QTimer>
#include <QVBoxLayout>
#include <memory>
#include <utility>

#include "moc_wwifisettings.cpp"
#include "widget/wonscreenkeyboard.h"

namespace {

// nmcli's own wait for a connection, and a little longer before giving up on
// nmcli itself.
constexpr int kConnectWaitSeconds = 30;
constexpr int kProcessTimeoutMs = 45000;
constexpr int kStatusIntervalMs = 5000;
constexpr int kForgetConfirmMs = 4000;
constexpr int kSsidColumnWidth = 28;

const QString kForget = QStringLiteral("forget");
const QString kForgetConfirm = QStringLiteral("sure?");

QString signalBars(int signal) {
    const int bars = signal >= 75 ? 4 : signal >= 50 ? 3
            : signal >= 25                           ? 2
                                                     : 1;
    return QStringLiteral("▂▄▆█").left(bars) + QString(4 - bars, QLatin1Char(' '));
}

QString securityLabel(const mixxx::nmcli::WifiNetwork& network) {
    if (network.isOpen()) {
        return QStringLiteral("open");
    }
    // "WPA1 WPA2" -> "wpa2", "WPA2 802.1X" -> "802.1x"
    return network.security.section(QLatin1Char(' '), -1).toLower();
}

/// The last line nmcli printed, without its "Error: ".
QString lastLine(const QString& text) {
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    QString line = lines.isEmpty() ? QString() : lines.last().trimmed();
    if (line.startsWith(QStringLiteral("Error: "))) {
        line = line.mid(7);
    }
    return line;
}

QString failureMessage(const QString& ssid, int exitCode, const QString& err) {
    if (exitCode == -1) {
        return QStringLiteral("nmcli could not be started");
    }
    if (exitCode == -2) {
        return QStringLiteral("gave up on %1 after %2 s").arg(ssid).arg(kProcessTimeoutMs / 1000);
    }
    const QString line = lastLine(err);
    if (line.contains(QStringLiteral("Secrets were required")) ||
            line.contains(QStringLiteral("psk")) ||
            line.contains(QStringLiteral("password"), Qt::CaseInsensitive)) {
        return QStringLiteral("could not join %1: wrong password?").arg(ssid);
    }
    if (line.contains(QStringLiteral("No network with SSID"))) {
        return QStringLiteral("%1 is out of range").arg(ssid);
    }
    if (line.contains(QStringLiteral("Not authorized"), Qt::CaseInsensitive) ||
            line.contains(QStringLiteral("Insufficient privileges"),
                    Qt::CaseInsensitive)) {
        return QStringLiteral(
                "not allowed to change the network: this user needs to be in "
                "the netdev group");
    }
    return QStringLiteral("could not join %1: %2").arg(ssid, line);
}

} // namespace

WWifiSettings::WWifiSettings(QWidget* pParent)
        : QWidget(pParent),
          WBaseWidget(this),
          m_pStatus(new QLabel(this)),
          m_pList(new QListWidget(this)),
          m_pScan(new QPushButton(QStringLiteral("scan"), this)),
          m_pConnect(new QPushButton(QStringLiteral("connect"), this)),
          m_pForget(new QPushButton(kForget, this)),
          m_pPrompt(new QLabel(this)),
          m_pPassword(new QLineEdit(this)),
          m_pShowPassword(new QPushButton(QStringLiteral("show"), this)),
          m_pKeyboard(new WOnScreenKeyboard(this, WOnScreenKeyboard::Layout::Full)),
          m_pMessage(new QLabel(this)),
          m_pStatusTimer(new QTimer(this)),
          m_pForgetTimer(new QTimer(this)) {
    m_pStatus->setObjectName(QStringLiteral("WifiStatus"));
    m_pList->setObjectName(QStringLiteral("WifiNetworks"));
    m_pScan->setObjectName(QStringLiteral("WifiScan"));
    m_pConnect->setObjectName(QStringLiteral("WifiConnect"));
    m_pForget->setObjectName(QStringLiteral("WifiForget"));
    m_pPrompt->setObjectName(QStringLiteral("WifiPrompt"));
    m_pPassword->setObjectName(QStringLiteral("WifiPassword"));
    m_pShowPassword->setObjectName(QStringLiteral("WifiShowPassword"));
    m_pKeyboard->setObjectName(QStringLiteral("WifiKeyboard"));
    m_pMessage->setObjectName(QStringLiteral("WifiMessage"));

    // Touch only: nothing here should take the focus away from the password,
    // which the keyboard types into.
    for (QPushButton* pButton : {m_pScan, m_pConnect, m_pForget, m_pShowPassword}) {
        pButton->setFocusPolicy(Qt::NoFocus);
    }
    m_pList->setFocusPolicy(Qt::NoFocus);
    m_pList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_pList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    QScroller::grabGesture(m_pList->viewport(), QScroller::LeftMouseButtonGesture);
    m_pPassword->setEchoMode(QLineEdit::Password);
    m_pShowPassword->setCheckable(true);
    m_pKeyboard->setTarget(m_pPassword);
    m_pMessage->setWordWrap(true);

    auto* pButtons = new QHBoxLayout();
    pButtons->setContentsMargins(0, 0, 0, 0);
    pButtons->addWidget(m_pScan);
    pButtons->addWidget(m_pConnect);
    pButtons->addWidget(m_pForget);

    auto* pNetworks = new QVBoxLayout();
    pNetworks->setContentsMargins(0, 0, 0, 0);
    pNetworks->addWidget(m_pStatus);
    pNetworks->addWidget(m_pList, 1);
    pNetworks->addLayout(pButtons);

    auto* pPasswordRow = new QHBoxLayout();
    pPasswordRow->setContentsMargins(0, 0, 0, 0);
    pPasswordRow->addWidget(m_pPassword, 1);
    pPasswordRow->addWidget(m_pShowPassword);

    auto* pJoinWidget = new QWidget(this);
    pJoinWidget->setObjectName(QStringLiteral("WifiJoin"));
    auto* pJoin = new QVBoxLayout(pJoinWidget);
    pJoin->setContentsMargins(0, 0, 0, 0);
    pJoin->addWidget(m_pPrompt);
    pJoin->addLayout(pPasswordRow);
    pJoin->addWidget(m_pKeyboard, 1);
    pJoin->addWidget(m_pMessage);

    auto* pLayout = new QHBoxLayout(this);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->addLayout(pNetworks, 1);
    pLayout->addWidget(pJoinWidget);

    connect(m_pScan, &QPushButton::clicked, this, [this]() {
        refresh(true);
    });
    connect(m_pConnect, &QPushButton::clicked, this, &WWifiSettings::connectSelected);
    connect(m_pPassword, &QLineEdit::returnPressed, this, &WWifiSettings::connectSelected);
    connect(m_pForget, &QPushButton::clicked, this, &WWifiSettings::forgetSelected);
    connect(m_pShowPassword, &QPushButton::toggled, this, [this](bool show) {
        m_pPassword->setEchoMode(show ? QLineEdit::Normal : QLineEdit::Password);
    });
    connect(m_pList, &QListWidget::currentItemChanged, this, [this]() {
        const QListWidgetItem* pItem = m_pList->currentItem();
        const QString ssid = pItem ? pItem->data(Qt::UserRole).toString() : QString();
        if (ssid != m_selectedSsid) {
            m_selectedSsid = ssid;
            m_pPassword->clear();
            m_pShowPassword->setChecked(false);
            m_pMessage->clear();
        }
        selectNetwork();
    });

    m_pStatusTimer->setInterval(kStatusIntervalMs);
    connect(m_pStatusTimer, &QTimer::timeout, this, [this]() {
        if (!m_busy && m_available) {
            refreshStatus({});
        }
    });
    m_pForgetTimer->setSingleShot(true);
    m_pForgetTimer->setInterval(kForgetConfirmMs);
    connect(m_pForgetTimer, &QTimer::timeout, this, [this]() {
        m_pForget->setText(kForget);
    });

    m_pStatus->setText(QStringLiteral("looking at the network…"));
    selectNetwork();
}

void WWifiSettings::runNmcli(const QStringList& args, const QByteArray& input, Done done) {
    auto* pProcess = new QProcess(this);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    // Untranslated messages, which failureMessage() recognises.
    environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    pProcess->setProcessEnvironment(environment);

    auto finished = std::make_shared<bool>(false);
    auto finish = [pProcess, done = std::move(done), finished](
                          int exitCode, const QString& error) {
        if (*finished) {
            return;
        }
        *finished = true;
        const QString out = QString::fromUtf8(pProcess->readAllStandardOutput());
        const QString err = error.isNull()
                ? QString::fromUtf8(pProcess->readAllStandardError())
                : error;
        pProcess->deleteLater();
        done(exitCode, out, err);
    };
    connect(pProcess,
            &QProcess::finished,
            this,
            [finish](int exitCode, QProcess::ExitStatus exitStatus) {
                finish(exitStatus == QProcess::NormalExit ? exitCode : -2, QString());
            });
    connect(pProcess,
            &QProcess::errorOccurred,
            this,
            [finish](QProcess::ProcessError error) {
                if (error == QProcess::FailedToStart) {
                    finish(-1, QStringLiteral("nmcli could not be started"));
                }
            });
    QTimer::singleShot(kProcessTimeoutMs, pProcess, [pProcess]() {
        pProcess->kill();
    });
    pProcess->start(QStringLiteral("nmcli"), args);
    // A password goes to nmcli's prompt (--ask), never onto its command line,
    // where any process could read it.
    if (!input.isEmpty()) {
        pProcess->write(input);
    }
    pProcess->closeWriteChannel();
}

void WWifiSettings::refresh(bool rescan) {
    if (m_busy || !m_available) {
        return;
    }
    setBusy(true, rescan ? QStringLiteral("scanning…") : QString());
    refreshStatus([this, rescan]() {
        listNetworks(rescan ? QStringLiteral("yes") : QStringLiteral("auto"),
                [this, rescan](const QList<mixxx::nmcli::WifiNetwork>& networks) {
                    loadSavedProfiles([this, networks, rescan](
                                              const SavedProfiles& profiles) {
                        m_networks.clear();
                        for (const auto& network : networks) {
                            Network entry;
                            static_cast<mixxx::nmcli::WifiNetwork&>(entry) = network;
                            entry.profile = profiles.value(network.ssid);
                            m_networks.append(entry);
                        }
                        updateStatusText();
                        showNetworks();
                        setBusy(false);
                        if (rescan) {
                            showMessage(m_networks.isEmpty()
                                            ? QStringLiteral("no networks in range")
                                            : QString());
                        }
                    });
                });
    });
}

void WWifiSettings::refreshStatus(std::function<void()> then) {
    runNmcli({QStringLiteral("-t"),
                     QStringLiteral("-f"),
                     QStringLiteral("GENERAL.DEVICE,GENERAL.TYPE,GENERAL.STATE,"
                                    "GENERAL.CONNECTION,IP4.ADDRESS"),
                     QStringLiteral("device"),
                     QStringLiteral("show")},
            {},
            [this, then = std::move(then)](int exitCode, const QString& out, const QString&) {
                if (exitCode == -1) {
                    m_available = false;
                    m_busy = false;
                    m_pStatusTimer->stop();
                    m_pStatus->setText(QStringLiteral(
                            "wi-fi settings need NetworkManager's nmcli, which "
                            "this system does not have"));
                    selectNetwork();
                    return;
                }
                m_devices = mixxx::nmcli::parseDeviceShow(out);
                updateStatusText();
                if (then) {
                    then();
                }
            });
}

void WWifiSettings::listNetworks(const QString& rescan,
        std::function<void(const QList<mixxx::nmcli::WifiNetwork>&)> then) {
    runNmcli({QStringLiteral("-t"),
                     QStringLiteral("-f"),
                     QStringLiteral("IN-USE,SSID,SIGNAL,SECURITY"),
                     QStringLiteral("device"),
                     QStringLiteral("wifi"),
                     QStringLiteral("list"),
                     QStringLiteral("--rescan"),
                     rescan},
            {},
            [this, rescan, then = std::move(then)](
                    int exitCode, const QString& out, const QString&) {
                // NetworkManager turns down a scan right after another one;
                // what it already knows is then the best there is.
                if (exitCode != 0 && rescan != QStringLiteral("no")) {
                    listNetworks(QStringLiteral("no"), then);
                    return;
                }
                then(mixxx::nmcli::parseWifiList(out));
            });
}

void WWifiSettings::loadSavedProfiles(std::function<void(const SavedProfiles&)> then) {
    runNmcli({QStringLiteral("-t"),
                     QStringLiteral("-f"),
                     QStringLiteral("NAME,TYPE"),
                     QStringLiteral("connection"),
                     QStringLiteral("show")},
            {},
            [this, then = std::move(then)](int, const QString& out, const QString&) {
                m_profileNames = mixxx::nmcli::parseWifiProfileNames(out);
                loadProfileSsids(m_profileNames, {}, then);
            });
}

void WWifiSettings::loadProfileSsids(QStringList names,
        SavedProfiles profiles,
        std::function<void(const SavedProfiles&)> then) {
    // A profile's name need not be its network's: Raspberry Pi Imager's is
    // e.g. "netplan-wlan0-<ssid>". So each one is asked for its SSID.
    if (names.isEmpty()) {
        then(profiles);
        return;
    }
    const QString name = names.takeFirst();
    runNmcli({QStringLiteral("-t"),
                     QStringLiteral("-g"),
                     QStringLiteral("802-11-wireless.ssid"),
                     QStringLiteral("connection"),
                     QStringLiteral("show"),
                     QStringLiteral("id"),
                     name},
            {},
            [this, name, names, profiles, then](
                    int exitCode, const QString& out, const QString&) mutable {
                const QString ssid = out.trimmed();
                if (exitCode == 0 && !ssid.isEmpty() && !profiles.contains(ssid)) {
                    profiles.insert(ssid, name);
                }
                loadProfileSsids(names, profiles, then);
            });
}

void WWifiSettings::updateStatusText() {
    QStringList parts;
    for (const auto& device : std::as_const(m_devices)) {
        if (device.type != QStringLiteral("wifi") &&
                device.type != QStringLiteral("ethernet")) {
            continue;
        }
        const bool wifi = device.type == QStringLiteral("wifi");
        QString text = wifi ? QStringLiteral("wi-fi  ") : QStringLiteral("wired  ");
        if (device.isConnected()) {
            QString name = device.connection;
            if (wifi) {
                for (const auto& network : std::as_const(m_networks)) {
                    if (network.inUse) {
                        name = network.ssid;
                        break;
                    }
                }
                text += name + QStringLiteral("  ");
            }
            text += device.addresses.join(QStringLiteral(" "));
        } else {
            text += device.state.isEmpty() ? QStringLiteral("off") : device.state;
        }
        parts.append(text);
    }
    parts.append(QStringLiteral("name  ") + QSysInfo::machineHostName());
    m_pStatus->setText(parts.join(QStringLiteral("   ·   ")));
}

void WWifiSettings::showNetworks() {
    const QString selected = m_selectedSsid;
    {
        const QSignalBlocker blocker(m_pList);
        m_pList->clear();
        for (const auto& network : std::as_const(m_networks)) {
            QString ssid = network.ssid;
            if (ssid.size() > kSsidColumnWidth) {
                ssid = ssid.left(kSsidColumnWidth - 1) + QStringLiteral("…");
            }
            const QString state = network.inUse
                    ? QStringLiteral("connected")
                    : (network.profile.isEmpty() ? QString() : QStringLiteral("saved"));
            auto* pItem = new QListWidgetItem(
                    QStringLiteral("%1  %2  %3  %4")
                            .arg(signalBars(network.signal),
                                    ssid.leftJustified(kSsidColumnWidth),
                                    securityLabel(network).leftJustified(6),
                                    state),
                    m_pList);
            pItem->setData(Qt::UserRole, network.ssid);
            if (network.ssid == selected) {
                m_pList->setCurrentItem(pItem);
            }
        }
    }
    if (!m_pList->currentItem()) {
        m_selectedSsid.clear();
    }
    selectNetwork();
}

const WWifiSettings::Network* WWifiSettings::selectedNetwork() const {
    if (m_selectedSsid.isEmpty()) {
        return nullptr;
    }
    for (const auto& network : m_networks) {
        if (network.ssid == m_selectedSsid) {
            return &network;
        }
    }
    return nullptr;
}

void WWifiSettings::selectNetwork() {
    const Network* pNetwork = selectedNetwork();
    const bool idle = !m_busy && m_available;
    bool needsPassword = false;
    bool canConnect = false;
    if (!m_available) {
        m_pPrompt->clear();
    } else if (!pNetwork) {
        m_pPrompt->setText(QStringLiteral("tap a network to join it"));
    } else if (pNetwork->inUse) {
        m_pPrompt->setText(QStringLiteral("connected to %1").arg(pNetwork->ssid));
    } else if (pNetwork->isEnterprise() && pNetwork->profile.isEmpty()) {
        m_pPrompt->setText(QStringLiteral(
                "%1 needs a user name as well: not supported here")
                        .arg(pNetwork->ssid));
    } else if (!pNetwork->profile.isEmpty()) {
        m_pPrompt->setText(QStringLiteral("%1 is saved: tap connect").arg(pNetwork->ssid));
        canConnect = true;
    } else if (pNetwork->isOpen()) {
        m_pPrompt->setText(QStringLiteral("%1 is open: tap connect").arg(pNetwork->ssid));
        canConnect = true;
    } else {
        m_pPrompt->setText(QStringLiteral("password for %1").arg(pNetwork->ssid));
        needsPassword = true;
        canConnect = true;
    }
    m_pList->setEnabled(idle);
    m_pScan->setEnabled(idle);
    m_pConnect->setEnabled(idle && canConnect);
    m_pForget->setEnabled(idle && pNetwork && !pNetwork->profile.isEmpty());
    m_pPassword->setEnabled(idle && needsPassword);
    m_pShowPassword->setEnabled(idle && needsPassword);
    m_pKeyboard->setEnabled(idle && needsPassword);
}

void WWifiSettings::connectSelected() {
    const Network* pNetwork = selectedNetwork();
    if (m_busy || !pNetwork || !m_pConnect->isEnabled()) {
        return;
    }
    const QString ssid = pNetwork->ssid;
    auto finished = [this, ssid](int exitCode, const QString& err) {
        if (exitCode == 0) {
            m_pPassword->clear();
            m_pShowPassword->setChecked(false);
            showMessage(QStringLiteral("connected to %1").arg(ssid));
        } else {
            showMessage(failureMessage(ssid, exitCode, err));
        }
        setBusy(false);
        refresh(false);
    };

    if (!pNetwork->profile.isEmpty()) {
        setBusy(true, QStringLiteral("connecting to %1…").arg(ssid));
        runNmcli({QStringLiteral("--wait"),
                         QString::number(kConnectWaitSeconds),
                         QStringLiteral("connection"),
                         QStringLiteral("up"),
                         QStringLiteral("id"),
                         pNetwork->profile},
                {},
                [finished](int exitCode, const QString&, const QString& err) {
                    finished(exitCode, err);
                });
        return;
    }

    const QString password = m_pPassword->text();
    if (!pNetwork->isOpen() && password.isEmpty()) {
        showMessage(QStringLiteral("type the password first"));
        return;
    }
    // nmcli saves a profile for the network as it joins, and may keep it when
    // the join fails; one left behind with a wrong password would be tried
    // again every time the network is in range. So anything new is removed
    // after a failure.
    const QStringList before = m_profileNames;
    setBusy(true, QStringLiteral("joining %1…").arg(ssid));
    runNmcli({QStringLiteral("--ask"),
                     QStringLiteral("--wait"),
                     QString::number(kConnectWaitSeconds),
                     QStringLiteral("device"),
                     QStringLiteral("wifi"),
                     QStringLiteral("connect"),
                     ssid},
            pNetwork->isOpen() ? QByteArray() : password.toUtf8() + '\n',
            [this, ssid, before, finished](
                    int exitCode, const QString&, const QString& err) {
                if (exitCode == 0) {
                    finished(exitCode, err);
                    return;
                }
                removeNewProfiles(ssid, before, [finished, exitCode, err]() {
                    finished(exitCode, err);
                });
            });
}

void WWifiSettings::removeNewProfiles(const QString& ssid,
        const QStringList& before,
        std::function<void()> then) {
    runNmcli({QStringLiteral("-t"),
                     QStringLiteral("-f"),
                     QStringLiteral("NAME,TYPE"),
                     QStringLiteral("connection"),
                     QStringLiteral("show")},
            {},
            [this, ssid, before, then = std::move(then)](
                    int, const QString& out, const QString&) {
                // nmcli names a new profile after the network, adding " 1",
                // " 2" when the name is taken.
                QStringList added;
                for (const QString& name : mixxx::nmcli::parseWifiProfileNames(out)) {
                    if (!before.contains(name) &&
                            (name == ssid || name.startsWith(ssid + QLatin1Char(' ')))) {
                        added.append(name);
                    }
                }
                if (added.isEmpty()) {
                    then();
                    return;
                }
                QStringList args = {QStringLiteral("connection"), QStringLiteral("delete")};
                for (const QString& name : std::as_const(added)) {
                    args << QStringLiteral("id") << name;
                }
                runNmcli(args, {}, [then](int, const QString&, const QString&) {
                    then();
                });
            });
}

void WWifiSettings::forgetSelected() {
    const Network* pNetwork = selectedNetwork();
    if (m_busy || !pNetwork || pNetwork->profile.isEmpty()) {
        return;
    }
    // Forgetting the network in use drops the connection, which may be the
    // one someone is reaching this machine over: so it takes a second tap.
    if (m_pForget->text() != kForgetConfirm) {
        m_pForget->setText(kForgetConfirm);
        m_pForgetTimer->start();
        return;
    }
    m_pForgetTimer->stop();
    m_pForget->setText(kForget);
    const QString ssid = pNetwork->ssid;
    setBusy(true, QStringLiteral("forgetting %1…").arg(ssid));
    runNmcli({QStringLiteral("connection"),
                     QStringLiteral("delete"),
                     QStringLiteral("id"),
                     pNetwork->profile},
            {},
            [this, ssid](int exitCode, const QString&, const QString& err) {
                showMessage(exitCode == 0
                                ? QStringLiteral("forgot %1").arg(ssid)
                                : QStringLiteral("could not forget %1: %2")
                                          .arg(ssid, lastLine(err)));
                setBusy(false);
                refresh(false);
            });
}

void WWifiSettings::setBusy(bool busy, const QString& message) {
    m_busy = busy;
    if (!message.isEmpty()) {
        showMessage(message);
    }
    selectNetwork();
}

void WWifiSettings::showMessage(const QString& message) {
    m_pMessage->setText(message);
}

void WWifiSettings::showEvent(QShowEvent* pEvent) {
    QWidget::showEvent(pEvent);
    if (m_available) {
        m_pStatusTimer->start();
        refresh(true);
    }
}

void WWifiSettings::hideEvent(QHideEvent* pEvent) {
    QWidget::hideEvent(pEvent);
    m_pStatusTimer->stop();
    m_pForgetTimer->stop();
    m_pForget->setText(kForget);
}

bool WWifiSettings::event(QEvent* pEvent) {
    if (pEvent->type() == QEvent::ToolTip) {
        updateTooltip();
    }
    return QWidget::event(pEvent);
}
