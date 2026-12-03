#include "app/help/tutorial_dock.h"

#include "app/help/tutorial_controller.h"
#include "app/help/tutorial_steps.h"
#include "app/item_delegate.h"
#include "app/scroll_focus.h"
#include "app/widget_keys.h"

#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace cumadh::app {

using tutorial::Status;
using tutorial::Step;

namespace {
// The scrolling part never gets shorter than this, so the panel always has its heading and
// buttons wholly in view above some text.
constexpr int kLeastScrollHeight = 60;
} // namespace

QString TutorialDock::stepTitle(Step step) {
    switch (step) {
    case Step::Navigate: return tr("Look around");
    case Step::Brush: return tr("Set up the Sculpt brush");
    case Step::MirrorStroke: return tr("Sculpt with mirror");
    case Step::Levels: return tr("Add a subdivision level");
    case Step::SculptLayer: return tr("Sculpt on a layer");
    case Step::Freeze: return tr("Freeze part of the model");
    case Step::Paint: return tr("Paint a colour");
    case Step::Save: return tr("Save your project");
    }
    return {};
}

QString TutorialDock::stepInstructions(Step step) {
    // Mudbox's way first (MUDBOX_PARITY §2, §3, §7, §8, §9), then where Cumadh keeps the command.
    switch (step) {
    case Step::Navigate:
        return tr("Hold <b>Alt</b> and drag in the viewport: the <b>left</b> button tumbles around the head, "
                  "the <b>middle</b> button tracks (pans) and the <b>right</b> button dollies (zooms). The "
                  "mouse wheel zooms too. Do all three.<br><br>These are Mudbox's keys; other schemes are in "
                  "Edit > Preferences > Interface.");
    case Step::Brush:
        return tr(
            "Choose the <b>Sculpt</b> brush on the <b>Sculpt Tools</b> tab of the tool tray along the bottom "
            "(or Sculpt > Sculpt). Press <b>B</b> and drag left or right in the viewport to change its size, "
            "then press <b>M</b> and drag to change its strength.<br><br>The Size and Strength sliders in "
            "the <b>Properties</b> panel (top right), Ctrl+middle drag and Ctrl+right drag do the same. "
            "Its <b>Falloff</b> section shapes the brush's edge. The status bar names the brush, stamp, "
            "stencil and mirror in use.");
    case Step::MirrorStroke:
        return tr(
            "Press <b>X</b> to mirror strokes across the head's centre (Sculpt > Mirror Mode > X "
            "(World)). Then drag across one cheek: the other cheek changes too.<br><br>Hold Ctrl to dig "
            "in, Shift to smooth.");
    case Step::Levels:
        return tr(
            "Press <b>Shift+D</b> to add a subdivision level (Mesh > Add New Subdivision Level). Then "
            "press <b>Page Down</b> to step down a level and <b>Page Up</b> to step back up. The status "
            "bar shows the level you are on.");
    case Step::SculptLayer:
        return tr(
            "Sculpt layers belong to a subdivision level, so work on level 1 or higher. In the "
            "<b>Layers</b> panel (bottom right), click <b>New</b> to add a sculpt layer. Sculpt a stroke on "
            "it, then "
            "change the layer's <b>Opacity</b> (Mudbox's layer strength): the stroke fades in and out.");
    case Step::Freeze:
        return tr("Choose the <b>Freeze</b> brush (Sculpt > Freeze, or on the Sculpt Tools tab) and paint "
                  "over the nose. Frozen areas are tinted blue and striped, and no brush moves them.<br><br>"
                  "Hold Ctrl to unfreeze. Mesh > Freeze has Invert Freeze and Clear Freeze.");
    case Step::Paint:
        return tr(
            "Press <b>P</b> for Paint Mode. Choose <b>Paint > Set Up Channel…</b> and accept it to give "
            "the Diffuse channel its texture. Pick a colour in the Properties panel, then paint on the "
            "head.");
    case Step::Save:
        return tr("Choose <b>File > Save Project As…</b> and save the project as a .cumadh file in your own "
                  "folder. A project keeps every level, layer, frozen area and paint layer.");
    }
    return {};
}

TutorialDock::TutorialDock(TutorialController* controller, QWidget* parent)
    : QDockWidget(tr("Tutorial"), parent), m_controller(controller) {
    setObjectName(QStringLiteral("dock.tutorial"));

    auto* contents = new QWidget;
    m_intro = new QLabel(tr("A short tour for Mudbox users. Do each step in the viewport and the panels; the "
                            "tutorial moves on by itself. Skip any step you already know. The Windows menu "
                            "opens any panel and arranges them; Stamps and Stencils are tabs of the tool "
                            "tray, with a search box."),
                         contents);
    m_intro->setWordWrap(true);

    auto* listLabel = new QLabel(tr("Steps:"), contents);
    m_steps = new QListWidget(contents);
    m_steps->setObjectName(QStringLiteral("tutorial.steps"));
    m_steps->setAccessibleName(tr("Tutorial steps"));
    m_steps->setAccessibleDescription(tr("Each step with its state: done, skipped, current or to do"));
    m_steps->setSelectionMode(QAbstractItemView::NoSelection);
    m_steps->setFocusPolicy(Qt::TabFocus);
    installItemDelegate(m_steps); // a visible focus frame (item_delegate.h)
    listLabel->setBuddy(m_steps);

    m_heading = new QLabel(contents);
    m_heading->setObjectName(QStringLiteral("tutorial.heading"));
    QFont bold = m_heading->font();
    bold.setBold(true);
    m_heading->setFont(bold);
    m_heading->setWordWrap(true);

    m_instructions = new QLabel(contents);
    m_instructions->setObjectName(QStringLiteral("tutorial.instructions"));
    m_instructions->setAccessibleName(tr("Instructions"));
    m_instructions->setWordWrap(true);
    m_instructions->setTextFormat(Qt::RichText);
    // A Tab stop with a focus frame, so a screen reader reads it and keyboard users can select it.
    makeKeyboardReadable(m_instructions);

    // The buttons stay in view above the scrolling part, so a short panel never hides Back, Skip
    // Step and Restart (S6: they were scrolled out of reach).
    auto* top = new QWidget;
    m_feedback = new QLabel(contents);
    m_feedback->setObjectName(QStringLiteral("tutorial.feedback"));
    m_feedback->setAccessibleName(tr("Tutorial progress"));
    m_feedback->setWordWrap(true);
    m_feedback->hide(); // shown while it has something to say (setFeedback)

    auto* controls = new QWidget(top);
    m_back = new QPushButton(tr("Back"), controls);
    m_back->setObjectName(QStringLiteral("tutorial.back"));
    m_back->setToolTip(tr("Go back to the previous step"));
    m_skip = new QPushButton(tr("Skip Step"), controls);
    m_skip->setObjectName(QStringLiteral("tutorial.skip"));
    m_skip->setToolTip(tr("Leave this step and go on to the next"));
    m_restart = new QPushButton(tr("Restart"), controls);
    m_restart->setObjectName(QStringLiteral("tutorial.restart"));
    m_restart->setToolTip(tr("Open the tutorial scene again and start from the first step"));
    m_guide = new QPushButton(tr("Open the User Guide"), controls);
    m_guide->setObjectName(QStringLiteral("tutorial.guide"));
    m_guide->setToolTip(tr("Help > User Guide"));
    for (QPushButton* button : {m_back, m_skip, m_restart, m_guide}) {
        button->setFocusPolicy(Qt::TabFocus); // see the header: never focused by a click
        button->setAutoDefault(false);
        // The buttons share the row and give way in a narrow column; they never set the least
        // width of the right column (a row of their natural widths made the Tutorial 267 px wide
        // at least, and squeezed the column's neighbours).
        button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    }
    keepKeysForWidgets(controls); // Space presses the focused button, not orthographic view

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(m_back, 1);
    buttons->addWidget(m_skip, 1);
    buttons->addWidget(m_restart, 1);
    auto* controlsLayout = new QVBoxLayout(controls);
    controlsLayout->setContentsMargins(0, 0, 0, 0);
    controlsLayout->addLayout(buttons);
    controlsLayout->addWidget(m_guide);
    auto* topLayout = new QVBoxLayout(top);
    topLayout->setContentsMargins(0, 0, 0, 0);
    topLayout->addWidget(controls);
    auto* layout = new QVBoxLayout(contents);
    layout->addWidget(m_heading);
    layout->addWidget(m_feedback);
    layout->addWidget(m_instructions);
    layout->addWidget(m_intro);
    layout->addWidget(listLabel);
    layout->addWidget(m_steps, 1);

    // The rest scrolls rather than squeezes at large text sizes, display scales and short panels.
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setFocusPolicy(Qt::NoFocus); // Tab goes to the controls inside
    scroll->setMinimumHeight(kLeastScrollHeight);
    scroll->setWidget(contents);
    keepFocusInView(scroll);

    auto* whole = new QWidget;
    auto* wholeLayout = new QVBoxLayout(whole);
    wholeLayout->setContentsMargins(6, 6, 6, 0);
    wholeLayout->addWidget(top);
    wholeLayout->addWidget(scroll, 1);
    setWidget(whole);

    setTabOrder(m_back, m_skip);
    setTabOrder(m_skip, m_restart);
    setTabOrder(m_restart, m_guide);
    setTabOrder(m_guide, m_instructions);
    setTabOrder(m_instructions, m_steps);

    connect(m_back, &QPushButton::clicked, this, [this] {
        setFeedback({});
        m_controller->back();
    });
    connect(m_skip, &QPushButton::clicked, this, [this] {
        setFeedback({});
        m_controller->skip();
    });
    connect(m_restart, &QPushButton::clicked, this, [this] {
        setFeedback({});
        m_controller->startOver();
    });
    connect(m_guide, &QPushButton::clicked, this, &TutorialDock::userGuideRequested);
    connect(controller, &TutorialController::progressChanged, this, &TutorialDock::refresh);
    connect(controller, &TutorialController::stepCompleted, this, &TutorialDock::onStepCompleted);
    refresh();
}

void TutorialDock::refresh() {
    const tutorial::Progress& progress = m_controller->progress();
    m_steps->clear();
    for (std::size_t i = 0; i < progress.count(); ++i) {
        QString state;
        if (i == progress.current()) {
            state = tr("current");
        } else if (progress.status(i) == Status::Done) {
            state = tr("done");
        } else if (progress.status(i) == Status::Skipped) {
            state = tr("skipped");
        } else {
            state = tr("to do");
        }
        //: A row of the tutorial's step list: %1 number, %2 title, %3 state (done, skipped, current, to do)
        auto* item =
            new QListWidgetItem(tr("%1. %2 (%3)").arg(i + 1).arg(stepTitle(progress.step(i)), state));
        if (i == progress.current()) {
            QFont font = item->font();
            font.setBold(true);
            item->setFont(font);
        }
        m_steps->addItem(item);
    }

    const bool finished = progress.finished();
    if (finished) {
        m_heading->setText(tr("Tutorial complete"));
        m_instructions->setText(
            tr("You have tried the main tools. <b>Help > User Guide</b> (F1) explains everything else, and "
               "<b>Help > Hotkeys</b> lists every key. <b>Help > Start Tutorial</b> runs this tour "
               "again."));
    } else {
        //: %1 step number, %2 step count, %3 the step's title
        m_heading->setText(tr("Step %1 of %2: %3")
                               .arg(progress.current() + 1)
                               .arg(progress.count())
                               .arg(stepTitle(progress.step(progress.current()))));
        m_instructions->setText(stepInstructions(progress.step(progress.current())));
    }
    if (!m_controller->sceneError().isEmpty()) {
        setFeedback(tr("The tutorial scene could not be opened (%1). Import a mesh with File > Import "
                       "to follow the steps.")
                        .arg(m_controller->sceneError()));
    }
    m_back->setEnabled(progress.current() > 0);
    m_skip->setEnabled(!finished);
    m_guide->setVisible(finished);
}

void TutorialDock::onStepCompleted(std::size_t index) {
    //: %1 the step's title
    setFeedback(tr("Well done: \"%1\" is done.").arg(stepTitle(tutorial::Progress::step(index))));
}

void TutorialDock::setFeedback(const QString& text) {
    m_feedback->setText(text);
    m_feedback->setVisible(!text.isEmpty());
}

QString TutorialDock::heading() const { return m_heading->text(); }
QString TutorialDock::instructions() const { return m_instructions->text(); }
QString TutorialDock::feedback() const { return m_feedback->text(); }

} // namespace cumadh::app
