#include "widget/wonscreenkeyboard.h"

#include <gtest/gtest.h>

#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>

namespace {

class WOnScreenKeyboardTest : public ::testing::Test {
  protected:
    void press(const QString& label) {
        for (QPushButton* pKey : keyboard.findChildren<QPushButton*>()) {
            if (pKey->text() == label) {
                pKey->click();
                return;
            }
        }
        FAIL() << "no key " << label.toStdString();
    }

    WOnScreenKeyboard keyboard;
};

} // namespace

TEST_F(WOnScreenKeyboardTest, keysTypeIntoTheTarget) {
    QLineEdit lineEdit;
    keyboard.setTarget(&lineEdit);
    for (const QString& key : {"d", "j", "r", "u", "m", "space", "9", "-", "'", "."}) {
        press(key);
    }
    EXPECT_EQ(QStringLiteral("djrum 9-'."), lineEdit.text());
    press(QStringLiteral("⌫"));
    EXPECT_EQ(QStringLiteral("djrum 9-'"), lineEdit.text());
    press(QStringLiteral("clear"));
    EXPECT_TRUE(lineEdit.text().isEmpty());
}

TEST_F(WOnScreenKeyboardTest, clearEmptiesAnEditableComboBox) {
    // The library search box is an editable combo box.
    QComboBox comboBox;
    comboBox.setEditable(true);
    keyboard.setTarget(&comboBox);
    press(QStringLiteral("a"));
    press(QStringLiteral("b"));
    EXPECT_EQ(QStringLiteral("ab"), comboBox.currentText());
    press(QStringLiteral("clear"));
    EXPECT_TRUE(comboBox.currentText().isEmpty());
}

TEST_F(WOnScreenKeyboardTest, keysNeverTakeTheFocus) {
    EXPECT_EQ(Qt::NoFocus, keyboard.focusPolicy());
    const auto keys = keyboard.findChildren<QPushButton*>();
    EXPECT_EQ(40 + 3, keys.size());
    for (QPushButton* pKey : keys) {
        EXPECT_EQ(Qt::NoFocus, pKey->focusPolicy()) << pKey->text().toStdString();
    }
}

TEST(WOnScreenKeyboardFullTest, typesAnyPrintableAscii) {
    WOnScreenKeyboard keyboard(nullptr, WOnScreenKeyboard::Layout::Full);
    QLineEdit lineEdit;
    keyboard.setTarget(&lineEdit);
    auto press = [&keyboard](const QString& label) {
        for (QPushButton* pKey : keyboard.findChildren<QPushButton*>()) {
            if (pKey->text() == label && pKey->isEnabled()) {
                pKey->click();
                return;
            }
        }
        ADD_FAILURE() << "no key " << label.toStdString();
    };
    EXPECT_EQ(44, keyboard.findChildren<QPushButton*>().size());

    press(QStringLiteral("a"));
    press(QStringLiteral("⇧"));
    press(QStringLiteral("B"));
    press(QStringLiteral("C"));
    press(QStringLiteral("⇧"));
    press(QStringLiteral("d"));
    press(QStringLiteral("7"));
    press(QStringLiteral("#+="));
    // On the symbols page shift does nothing, and the digits row is symbols.
    for (const QString& key : {"!", "@", "\\", "\"", "~", "`", "?", "|"}) {
        press(key);
    }
    press(QStringLiteral("abc"));
    press(QStringLiteral("space"));
    press(QStringLiteral("z"));
    EXPECT_EQ(QStringLiteral("aBCd7!@\\\"~`?| z"), lineEdit.text());

    // With its own target, done sends one Return, not the search box's two.
    int returns = 0;
    QObject::connect(&lineEdit, &QLineEdit::returnPressed, [&returns]() {
        ++returns;
    });
    lineEdit.setFocus();
    press(QStringLiteral("done"));
    EXPECT_EQ(1, returns);
}

TEST_F(WOnScreenKeyboardTest, withNothingFocusedKeysDoNothing) {
    press(QStringLiteral("a"));
    press(QStringLiteral("done"));
    press(QStringLiteral("clear"));
}
