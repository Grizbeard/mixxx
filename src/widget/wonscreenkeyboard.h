#pragma once

#include <QList>
#include <QPointer>
#include <QString>
#include <QWidget>

#include "widget/wbasewidget.h"

class QPushButton;

/// A touch keyboard for typing into a text field, such as the library search
/// box, on a panel that has no keyboard. Its keys never take the focus, so they
/// type into whichever field has it, as a real keyboard would.
///
/// The skin decides when it is on screen, e.g. while [Library],focused_widget
/// says the search box has the focus.
class WOnScreenKeyboard : public QWidget, public WBaseWidget {
    Q_OBJECT
  public:
    enum class Layout {
        /// Lower case letters, digits and - . ' : enough for a search, which
        /// ignores case.
        Search,
        /// Adds shift and a page of symbols, so that any printable ASCII text
        /// can be typed, e.g. a Wi-Fi password.
        Full,
    };

    explicit WOnScreenKeyboard(QWidget* pParent = nullptr, Layout layout = Layout::Search);

    /// Type into pTarget rather than into the focused widget.
    void setTarget(QWidget* pTarget) {
        m_pTarget = pTarget;
    }

  protected:
    bool event(QEvent* pEvent) override;

  private:
    /// A key that types a character: one on the letters page (whose case
    /// shift changes), and on the symbols page another one, or none.
    struct CharacterKey {
        QPushButton* pButton;
        QChar character;
        QChar symbol;
    };

    QPushButton* addKey(const QString& label,
            const QString& objectName,
            int row,
            int column,
            int columnSpan = 1);
    void addCharacterKey(QChar character, QChar symbol, int row, int column);
    QWidget* target() const;
    void sendKey(int key, const QString& text);
    void clearText();
    void done();
    void updateLabels();

    const Layout m_layout;
    QList<CharacterKey> m_characterKeys;
    QPushButton* m_pShift = nullptr;
    QPushButton* m_pSymbols = nullptr;
    QPointer<QWidget> m_pTarget;
};
