#include "widget/wonscreenkeyboard.h"

#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPushButton>
#include <utility>

#include "moc_wonscreenkeyboard.cpp"

namespace {

constexpr int kColumns = 10;

// Search text is matched without regard to case, so there is no shift.
const QString kSearchRows[] = {
        QStringLiteral("1234567890"),
        QStringLiteral("qwertyuiop"),
        QStringLiteral("asdfghjkl"),
        QStringLiteral("zxcvbnm-.'"),
};

// The full layout: the letters page, and under each key what it types on the
// symbols page. Between them they cover printable ASCII. The fourth row starts
// with shift, so its characters start in the second column.
const QString kFullRows[] = {
        QStringLiteral("1234567890"),
        QStringLiteral("qwertyuiop"),
        QStringLiteral("asdfghjkl"),
        QStringLiteral("zxcvbnm-."),
};
const QString kFullSymbolRows[] = {
        QStringLiteral("!@#$%^&*()"),
        QStringLiteral("-_=+[]{}\\|"),
        QStringLiteral(";:'\",.<>/"),
        QStringLiteral("?`~"),
};

int keyForCharacter(QChar c) {
    if (c >= QLatin1Char('a') && c <= QLatin1Char('z')) {
        return Qt::Key_A + (c.unicode() - 'a');
    }
    // Qt's key codes for the rest of printable ASCII are the characters'
    // own codes.
    if (c.unicode() >= 0x20 && c.unicode() <= 0x7e) {
        return c.unicode();
    }
    return Qt::Key_unknown;
}

} // namespace

WOnScreenKeyboard::WOnScreenKeyboard(QWidget* pParent, Layout layout)
        : QWidget(pParent),
          WBaseWidget(this),
          m_layout(layout) {
    // Tapping the keyboard itself must leave the focus where it is.
    setFocusPolicy(Qt::NoFocus);
    auto* pLayout = new QGridLayout(this);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->setSpacing(0);
    for (int column = 0; column < kColumns; ++column) {
        pLayout->setColumnStretch(column, 1);
    }

    const bool full = m_layout == Layout::Full;
    const QString* rows = full ? kFullRows : kSearchRows;
    int row = 0;
    for (; row < 4; ++row) {
        const QString& characters = rows[row];
        const QString symbols = full ? kFullSymbolRows[row] : QString();
        const int firstColumn = full && row == 3 ? 1 : 0;
        for (int i = 0; i < characters.size(); ++i) {
            addCharacterKey(characters.at(i),
                    i < symbols.size() ? symbols.at(i) : QChar(),
                    row,
                    firstColumn + i);
        }
    }

    // Backspace ends the row with nine letters, where a keyboard has it.
    QPushButton* pBackspace = addKey(
            QStringLiteral("⌫"), QStringLiteral("KeyboardAction"), 2, kColumns - 1);
    pBackspace->setAutoRepeat(true);
    pBackspace->setAutoRepeatDelay(400);
    pBackspace->setAutoRepeatInterval(60);
    connect(pBackspace, &QPushButton::clicked, this, [this]() {
        sendKey(Qt::Key_Backspace, QString());
    });

    auto connectSpace = [this](QPushButton* pSpace) {
        connect(pSpace, &QPushButton::clicked, this, [this]() {
            sendKey(Qt::Key_Space, QStringLiteral(" "));
        });
    };
    if (full) {
        // Shift stays on until it is tapped again, which suits a password
        // with several capitals better than a shift that lets go.
        m_pShift = addKey(QStringLiteral("⇧"), QStringLiteral("KeyboardAction"), 3, 0);
        m_pShift->setCheckable(true);
        connect(m_pShift, &QPushButton::toggled, this, &WOnScreenKeyboard::updateLabels);
        m_pSymbols = addKey(QStringLiteral("#+="), QStringLiteral("KeyboardAction"), row, 0, 2);
        m_pSymbols->setCheckable(true);
        connect(m_pSymbols, &QPushButton::toggled, this, &WOnScreenKeyboard::updateLabels);
        connect(addKey(QStringLiteral("clear"), QStringLiteral("KeyboardAction"), row, 2, 2),
                &QPushButton::clicked,
                this,
                &WOnScreenKeyboard::clearText);
        connectSpace(addKey(QStringLiteral("space"), QStringLiteral("KeyboardSpace"), row, 4, 4));
    } else {
        connect(addKey(QStringLiteral("clear"), QStringLiteral("KeyboardAction"), row, 0, 2),
                &QPushButton::clicked,
                this,
                &WOnScreenKeyboard::clearText);
        connectSpace(addKey(QStringLiteral("space"), QStringLiteral("KeyboardSpace"), row, 2, 6));
    }
    connect(addKey(QStringLiteral("done"), QStringLiteral("KeyboardAction"), row, 8, 2),
            &QPushButton::clicked,
            this,
            &WOnScreenKeyboard::done);
    updateLabels();
}

QPushButton* WOnScreenKeyboard::addKey(const QString& label,
        const QString& objectName,
        int row,
        int column,
        int columnSpan) {
    auto* pKey = new QPushButton(label, this);
    pKey->setObjectName(objectName);
    pKey->setFocusPolicy(Qt::NoFocus);
    pKey->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    static_cast<QGridLayout*>(layout())->addWidget(pKey, row, column, 1, columnSpan);
    return pKey;
}

void WOnScreenKeyboard::addCharacterKey(QChar character, QChar symbol, int row, int column) {
    QPushButton* pKey = addKey(QString(character), QStringLiteral("KeyboardKey"), row, column);
    m_characterKeys.append(CharacterKey{pKey, character, symbol});
    // A key types what it shows, so shift and the symbols page only have to
    // change the labels.
    connect(pKey, &QPushButton::clicked, this, [this, pKey]() {
        const QString text = pKey->text();
        if (text.size() == 1) {
            sendKey(keyForCharacter(text.at(0).toLower()), text);
        }
    });
}

void WOnScreenKeyboard::updateLabels() {
    const bool symbols = m_pSymbols && m_pSymbols->isChecked();
    const bool shift = m_pShift && m_pShift->isChecked();
    for (const CharacterKey& key : std::as_const(m_characterKeys)) {
        if (symbols) {
            key.pButton->setText(key.symbol.isNull() ? QString() : QString(key.symbol));
            key.pButton->setEnabled(!key.symbol.isNull());
        } else {
            key.pButton->setText(QString(shift ? key.character.toUpper() : key.character));
            key.pButton->setEnabled(true);
        }
    }
    if (m_pShift) {
        m_pShift->setEnabled(!symbols);
    }
    if (m_pSymbols) {
        m_pSymbols->setText(symbols ? QStringLiteral("abc") : QStringLiteral("#+="));
    }
}

QWidget* WOnScreenKeyboard::target() const {
    if (m_pTarget) {
        return m_pTarget;
    }
    return QApplication::focusWidget();
}

void WOnScreenKeyboard::sendKey(int key, const QString& text) {
    QWidget* pTarget = target();
    if (!pTarget) {
        return;
    }
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, text);
    QApplication::sendEvent(pTarget, &press);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, text);
    QApplication::sendEvent(pTarget, &release);
}

void WOnScreenKeyboard::clearText() {
    QWidget* pTarget = target();
    // An editable combo box, such as the search box, keeps its text in a line
    // edit; clearing that one reaches the box's text-changed signals.
    if (auto* pComboBox = qobject_cast<QComboBox*>(pTarget)) {
        if (pComboBox->lineEdit()) {
            pComboBox->lineEdit()->clear();
        }
    } else if (auto* pLineEdit = qobject_cast<QLineEdit*>(pTarget)) {
        pLineEdit->clear();
    }
}

void WOnScreenKeyboard::done() {
    QWidget* pTarget = target();
    if (!pTarget) {
        return;
    }
    // Return runs the search and moves on to the results. The search box only
    // moves on once its search has gone out, so a second Return follows when
    // the first one only ran it; Escape would move on without saving the
    // search to its history. A keyboard given its own target sends one
    // Return: that target is not the search box.
    sendKey(Qt::Key_Return, QStringLiteral("\r"));
    if (!m_pTarget && target() == pTarget && pTarget->hasFocus()) {
        sendKey(Qt::Key_Return, QStringLiteral("\r"));
    }
}

bool WOnScreenKeyboard::event(QEvent* pEvent) {
    if (pEvent->type() == QEvent::ToolTip) {
        updateTooltip();
    }
    return QWidget::event(pEvent);
}
