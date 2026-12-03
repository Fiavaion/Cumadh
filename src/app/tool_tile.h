#pragma once

// A tool tile of the Sculpt Tools and Paint Tools trays (UI overhaul S4, P5): the brush's
// thumbnail above its label, one button for one checkable (or plain) command. The tile shows
// the command's action, so its hotkey is the hotkey system's (remappable) and the menu, the
// tray and the quick popup stay in step.
//
// - The thumbnail is a PNG drawn by tools/brush_thumbnails from the brush's own stroke
//   (assets/brush_thumbnails). If the file is missing or unreadable the tile is a text-only
//   tile of the same size: the label alone, centred, never blank and never a crash.
// - The tooltip is the name, the hotkey as it is now (it follows a remap), and the command's
//   status tip, the one line on what the brush does.
// - The active tile (the checked action) has a calm tint, a border in the accent and a bold
//   label (colour_theme.h calmFill, accentIndicator): a shape and a weight as well as a colour,
//   so it reads in high contrast too.
// - It is a Tab stop with the action's name as its accessible name, pressed with Space, with a
//   frame inside the tile while it has the keyboard focus.

#include <QPixmap>
#include <QString>
#include <QToolButton>

class QAction;

namespace cumadh::app {

class ToolTile final : public QToolButton {
    Q_OBJECT

  public:
    // `thumbnailPath` may be empty or name a missing file: a text-only tile.
    ToolTile(QAction* action, const QString& thumbnailPath, QWidget* parent);

    // True if the thumbnail was loaded.
    bool hasThumbnail() const { return !m_thumbnail.isNull(); }
    // The name, hotkey and one line the tooltip shows (the live hotkey).
    QString tipText() const;

    // The image's side, in device-independent pixels.
    static constexpr int kImageSize = 48;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

  protected:
    void paintEvent(QPaintEvent* event) override;
    void actionEvent(QActionEvent* event) override;

  private:
    QString label() const; // the action's text without its mnemonic
    void refreshText();

    QPixmap m_thumbnail;
    QPixmap m_scaled; // the thumbnail at the current device pixel ratio
    qreal m_scaledRatio = 0.0;
};

} // namespace cumadh::app
