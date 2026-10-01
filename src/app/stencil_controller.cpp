#include "app/stencil_controller.h"

#include "app/alpha_shelf.h"
#include "app/viewport/vulkan_viewport.h"

#include <QAction>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QMouseEvent>

#include <algorithm>
#include <cmath>

namespace cre::app {
namespace {

// The overlay's image is at most this many texels on a side (a larger user stencil is
// shown scaled down; strokes still read the full image).
constexpr int kOverlayMaxSide = 2048;
// How strongly the overlay covers the scene at Opacity 0 and at 1: a faded stencil is
// still visible enough to place.
constexpr float kOverlayAlphaMin = 0.15f;
constexpr float kOverlayAlphaMax = 0.45f;
constexpr float kDegreesToRadians = 3.14159265358979f / 180.0f;

std::shared_ptr<const render::OverlayImage> overlayOf(const sculpt::AlphaImage& image) {
    const int step =
        std::max(1, (std::max(image.width(), image.height()) + kOverlayMaxSide - 1) / kOverlayMaxSide);
    auto overlay = std::make_shared<render::OverlayImage>();
    overlay->width = static_cast<uint32_t>(image.width() / step);
    overlay->height = static_cast<uint32_t>(image.height() / step);
    overlay->grey.reserve(static_cast<std::size_t>(overlay->width) * overlay->height);
    for (uint32_t y = 0; y < overlay->height; ++y) {
        for (uint32_t x = 0; x < overlay->width; ++x) {
            const float value = image.texel(static_cast<int>(x) * step, static_cast<int>(y) * step);
            overlay->grey.push_back(
                static_cast<uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f)));
        }
    }
    return overlay;
}

Vec2 toVec2(QPointF p) { return {static_cast<float>(p.x()), static_cast<float>(p.y())}; }

} // namespace

StencilController::StencilController(VulkanViewport* viewport, AlphaShelf* library, QObject* parent)
    : QObject(parent), m_viewport(viewport), m_library(library) {
    m_viewport->installEventFilter(this); // after the pointer recorder: this filter runs first
}

StencilController::~StencilController() { QCoreApplication::instance()->removeEventFilter(this); }

void StencilController::setTransformAction(QAction* action) {
    m_transformAction = action;
    action->setAutoRepeat(false);
    connect(action, &QAction::triggered, this, &StencilController::armTransform);
}

bool StencilController::choose(const QString& name) {
    if (name.isEmpty()) {
        m_name.clear();
        m_image = nullptr;
        m_overlayImage = nullptr;
        update();
        return true;
    }
    std::shared_ptr<const sculpt::AlphaImage> image = m_library->image(name);
    if (image == nullptr) {
        return false;
    }
    m_name = name;
    m_image = std::move(image);
    m_overlayImage = overlayOf(*m_image);
    m_options.image = name.toStdString();
    m_placement = sculpt::fitStencil(m_image->width(), m_image->height(),
                                     Vec2{float(m_viewport->width()), float(m_viewport->height())});
    update();
    return true;
}

void StencilController::setVisible(bool visible) {
    if (visible != m_visible) {
        m_visible = visible;
        update();
    }
}

void StencilController::setOpacity(float opacity) {
    const float value = std::clamp(opacity, 0.0f, 1.0f);
    if (value != m_options.opacity) {
        m_options.opacity = value;
        update();
    }
}

void StencilController::setInvert(bool invert) {
    if (invert != m_options.invert) {
        m_options.invert = invert;
        update();
    }
}

void StencilController::setTile(bool tile) {
    if (tile != m_options.tile) {
        m_options.tile = tile;
        update();
    }
}

void StencilController::setLockToCamera(bool lock) {
    if (lock != m_options.lockToCamera) {
        m_options.lockToCamera = lock;
        update();
    }
}

void StencilController::setPlacement(const sculpt::StencilPlacement& placement) {
    if (!(placement == m_placement)) {
        m_placement = placement;
        update();
    }
}

void StencilController::fitToView() {
    if (m_image != nullptr) {
        setPlacement(sculpt::fitStencil(m_image->width(), m_image->height(),
                                        Vec2{float(m_viewport->width()), float(m_viewport->height())}));
    }
}

void StencilController::armTransform() {
    if (m_image == nullptr || !m_visible) {
        emit message(tr("Choose a stencil and show it before moving it."));
        return;
    }
    m_armed = true;
    m_keyHeld = true;
    QCoreApplication::instance()->installEventFilter(this); // to see the key's release anywhere
    emit message(
        tr("Drag in the viewport: left button moves the stencil, middle rotates it, right scales it."));
}

void StencilController::disarmTransform() {
    m_armed = false;
    m_keyHeld = false;
    if (!m_dragging) {
        QCoreApplication::instance()->removeEventFilter(this);
    }
}

void StencilController::drag(sculpt::StencilDrag mode, Vec2 delta) {
    setPlacement(sculpt::dragStencil(m_placement, mode, delta));
}

sculpt::StrokeStencil StencilController::strokeStencil() const {
    sculpt::StrokeStencil stencil;
    stencil.image = m_image;
    stencil.options = m_options;
    stencil.options.enabled = m_visible && m_image != nullptr;
    stencil.placement = m_placement;
    return stencil;
}

void StencilController::update() {
    m_options.enabled = m_visible && m_image != nullptr;
    render::StencilOverlay overlay;
    overlay.visible = m_options.enabled;
    overlay.image = m_overlayImage;
    if (m_image != nullptr) {
        // sculpt/stencil.h's mapping: u along X = (cos a, sin a), v along Y = (-sin a, cos a).
        const float a = m_placement.angle * kDegreesToRadians;
        const float uScale = 1.0f / (m_placement.scale * static_cast<float>(m_image->width()));
        const float vScale = 1.0f / (m_placement.scale * static_cast<float>(m_image->height()));
        overlay.centre[0] = m_placement.centre.x;
        overlay.centre[1] = m_placement.centre.y;
        overlay.axisU[0] = std::cos(a) * uScale;
        overlay.axisU[1] = std::sin(a) * uScale;
        overlay.axisV[0] = -std::sin(a) * vScale;
        overlay.axisV[1] = std::cos(a) * vScale;
    }
    overlay.tile = m_options.tile;
    overlay.invert = m_options.invert;
    overlay.alpha = kOverlayAlphaMin + (kOverlayAlphaMax - kOverlayAlphaMin) * m_options.opacity;
    m_viewport->setStencilOverlay(overlay);
    emit changed();
}

bool StencilController::isTransformKey(const QEvent* event) const {
    if (m_transformAction == nullptr || m_transformAction->shortcut().isEmpty()) {
        return false;
    }
    const auto* key = static_cast<const QKeyEvent*>(event);
    return !key->isAutoRepeat() && key->key() == m_transformAction->shortcut()[0].key();
}

bool StencilController::eventFilter(QObject* watched, QEvent* event) {
    const QEvent::Type type = event->type();
    if (type == QEvent::KeyRelease && m_keyHeld && isTransformKey(event)) {
        m_keyHeld = false;
        if (!m_dragging) {
            disarmTransform();
        }
        return false;
    }
    if (watched != m_viewport || !(m_armed || m_dragging)) {
        return false;
    }
    switch (type) {
    case QEvent::TabletPress:
    case QEvent::TabletMove:
    case QEvent::TabletRelease:
        // Kept from the stroke recorder; left unaccepted, so Qt sends the mouse events
        // below for the pen, which drag the stencil.
        event->ignore();
        return true;
    case QEvent::MouseButtonPress: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (m_dragging) {
            return true; // a second button during a drag
        }
        m_mode = mouse->button() == Qt::MiddleButton  ? sculpt::StencilDrag::Rotate
                 : mouse->button() == Qt::RightButton ? sculpt::StencilDrag::Scale
                                                      : sculpt::StencilDrag::Move;
        m_dragging = true;
        m_last = toVec2(mouse->position());
        return true;
    }
    case QEvent::MouseMove:
        if (m_dragging) {
            const Vec2 at = toVec2(static_cast<QMouseEvent*>(event)->position());
            drag(m_mode, at - m_last);
            m_last = at;
        }
        return true;
    case QEvent::MouseButtonRelease:
        if (m_dragging) {
            const Vec2 at = toVec2(static_cast<QMouseEvent*>(event)->position());
            drag(m_mode, at - m_last);
            m_dragging = false;
            if (!m_keyHeld) {
                disarmTransform();
            }
        }
        return true;
    case QEvent::MouseButtonDblClick: return true;
    default: return false;
    }
}

} // namespace cre::app
