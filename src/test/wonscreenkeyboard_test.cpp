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

TEST_F(WOnScreenKeyboardTest, withNothingFocusedKeysDoNothing) {
    press(QStringLiteral("a"));
    press(QStringLiteral("done"));
    press(QStringLiteral("clear"));
}
