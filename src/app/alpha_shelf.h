#pragma once

// The stamp and stencil libraries as the app shows them (MUDBOX_PARITY §5 "Library
// panel of image alphas (PNG/TIFF/EXR greyscale); user folders").
//
// A shelf holds one kind of alpha: the default library shipped in assets/stamps or
// assets/stencils (with its index.json, sculpt/alpha_library.h), then the images of the
// user's folder (<config>/stamps or <config>/stencils, read by listing, created on
// first use). Each image is read by io/image (OpenImageIO; the core and the engines
// link no image codec, ADR-015): PNG, TIFF and EXR, 8-bit, 16-bit or float, grey or
// colour, converted to grey (an alpha channel multiplies the grey, so a transparent
// pixel is black). It becomes a sculpt::AlphaImage shared with the strokes that use
// it; a thumbnail made from it is kept for the panel. An image that cannot be read is
// left out with a warning naming it (a lab machine must still start with the rest).
//
// Names: the default library's names, then the user's (file name without extension).
// A user image named like a default one is listed as "Name (user)" so both stay
// reachable by name; a brush preset that names a stamp uses the first match.

#include "sculpt/alpha_image.h"
#include "sculpt/alpha_library.h"

#include <QImage>
#include <QObject>
#include <QString>
#include <QStringList>

#include <memory>
#include <vector>

namespace cumadh::app {

// The folder Cumadh's default assets are in: assets/ next to the executable (Windows installs;
// the build copies it there), Resources/assets in a macOS app bundle, share/cumadh/assets beside
// a Linux bin/ folder; else assets/ next to the executable, with a warning in the log.
QString defaultAssetsDirectory();

// Decodes `path` into an alpha image, or returns null with `error` set.
std::shared_ptr<const sculpt::AlphaImage> decodeAlphaImage(const QString& path, QString* error);
// The alpha as an 8-bit grey picture `size` pixels on its longer side, for the panels.
QImage alphaThumbnail(const sculpt::AlphaImage& image, int size);

class AlphaShelf final : public QObject {
    Q_OBJECT

  public:
    struct Item {
        QString name;
        QString description;
        QStringList tags; // the index's, searched by the library view (library_view.h)
        QString path;
        bool user = false;
        std::shared_ptr<const sculpt::AlphaImage> image;
        QImage thumbnail; // kThumbnailSize square, grey
    };
    static constexpr int kThumbnailSize = 64;

    // `builtinFolder`: the default library; `userFolder`: the user's images.
    AlphaShelf(sculpt::AlphaKind kind, QString builtinFolder, QString userFolder, QObject* parent);

    // (Re)reads both folders. Problems are kept in warnings().
    void reload();

    sculpt::AlphaKind kind() const { return m_kind; }
    const std::vector<Item>& items() const { return m_items; }
    const QStringList& warnings() const { return m_warnings; }
    const QString& userFolder() const { return m_userFolder; }
    // The item called `name`, or null.
    const Item* find(const QString& name) const;
    std::shared_ptr<const sculpt::AlphaImage> image(const QString& name) const;

    // Copies image files into the user folder (creating it) and reloads. Returns the
    // names of the images added; `error` lists those that could not be copied or read, and
    // those already on the shelf (the same bytes as one of its images), which are not copied.
    QStringList addUserImages(const QStringList& files, QString* error);

  signals:
    void changed();

  private:
    void addFolder(const QString& folder, bool user);

    sculpt::AlphaKind m_kind;
    QString m_builtinFolder;
    QString m_userFolder;
    std::vector<Item> m_items;
    QStringList m_warnings;
};

} // namespace cumadh::app
