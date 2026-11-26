#pragma once

// `cumadh --smoke-nav <mesh> [--smoke-output <dir>]`: drives viewport navigation through
// Qt's real input pipeline and checks both the camera and the rendered pixels
// (PRD M1, MUDBOX_PARITY §2 checklist).
//
// Mouse and key events are injected with the same QtGui entry points Qt Test uses
// (qt_handleMouseEvent / qt_handleKeyEvent), so they pass through QGuiApplication's
// event processing and the shortcut map exactly as hardware input does. Each step
// then reads a frame back from the GPU: steps that move the camera must change the
// picture, and recalling a bookmark must restore it. With --smoke-output every frame
// is saved as a PNG for inspection.
//
// Steps: framed view; Alt+LMB tumble; Alt+MMB track; Alt+RMB dolly; wheel zoom; A frame
// all; Alt+MMB click pivot (tumble on object: the frame must NOT change); Alt+LMB tumble
// about the pivot (the picked point keeps its pixel); Num+1 front ortho; Space perspective;
// Ctrl+1 store, tumble, 1 recall; Blender scheme MMB tumble; F frame selected; a scene
// of two objects (both drawn and framed by A, the pivot click picks the second one,
// Space in the Objects panel hides it and A then frames only the first, MUDBOX_PARITY
// §11); a field of view edit in the Camera panel; Tab in a panel moving the focus, Tab in
// the viewport cycling the tool trays (§8) and Ctrl+Tab leaving it, and the near clip shown
// and typed in millimetres (smoke_nav_panels.cpp); keyboard and accessibility checks
// (smoke_ui_checks.h).
//
// Shortcuts only fire in the active window. If the window manager refuses to activate
// the window (a background process on Windows), key steps trigger the bound action
// directly after checking that the key is bound to it, and the result says so.

#include "app/smoke_test.h"
#include "core/math/vec.h"
#include "core/scene/camera.h"
#include "render/renderer.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <vector>

namespace cumadh::app {

class MainWindow;
struct ReadbackImage;

class NavigationSmokeTest final : public QObject {
    Q_OBJECT

  public:
    NavigationSmokeTest(MainWindow* window, const QString& outputDirectory);

    // Starts the run. Calls QCoreApplication::exit with a SmokeResult.
    void start();

  private:
    // What a step must do to the rendered frame: change it, restore the bookmarked
    // one, keep the previous one, or anything (the first frame).
    enum class Picture { Changes, Restores, Same, Any };

    struct Step {
        QString name;
        std::function<void()> act;
        // Returns an empty string if the camera is as expected after act().
        std::function<QString(const Camera& before, const Camera& after)> check;
        Picture picture = Picture::Changes;
        // Optional: returns an empty string if the frame read back after act() is right.
        std::function<QString(const ReadbackImage& image)> image = nullptr;
    };

    void buildSteps();
    void buildObjectSteps();
    // smoke_nav_panels.cpp: §8 Tab and the length units preference.
    void buildPanelSteps();
    // Where a world point is drawn in a read-back frame, in its (physical) pixels.
    QPoint imagePixel(const ReadbackImage& image, Vec3 point) const;
    void onFramePresented();
    void runStep();
    void captureDone();
    void finish(SmokeResult result, const QString& message);

    // Input injection, in viewport coordinates.
    void drag(Qt::MouseButton button, Qt::KeyboardModifiers modifiers, QPointF from, QPointF to);
    void click(Qt::MouseButton button, Qt::KeyboardModifiers modifiers, QPointF at);
    void wheel(int angleDelta, QPointF at);
    void key(int key, Qt::KeyboardModifiers modifiers);
    QPointF centre() const;

    MainWindow* m_window;
    QString m_outputDirectory;
    std::vector<Step> m_steps;
    std::size_t m_step = 0;
    Camera m_before;
    int m_warmupFrames = 0;
    bool m_started = false;
    bool m_captureRequested = false;
    bool m_finished = false;
    int m_timestamp = 1;
    int m_directTriggers = 0; // key steps that could not use the shortcut map
    std::vector<render::Rgb8> m_previous;
    std::vector<render::Rgb8> m_bookmarkedFrame;
    Camera m_bookmarkedCamera;
    QPointF m_pivotClick;        // where the pivot step clicked, in viewport pixels
    Vec3 m_objectCentres[2];     // the two-object steps: each object's bounds centre
    float m_objectRadius = 0.0f; // and its radius (both are the same sphere)
    QTimer m_watchdog;
    QStringList m_log;
    QPointer<QWidget> m_trayBefore; // the focus before the tab-in-panel step's Tab
    QString m_trayProblem;          // found by a tray or units step's act
    QStringList m_uiFailures;       // from the keyboard-ui step
    QStringList m_uiNotes;
};

} // namespace cumadh::app
