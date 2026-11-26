#include "app/symmetry_panel.h"

#include "app/hotkeys.h"
#include "app/symmetry_controller.h"
#include "app/widget_keys.h"

#include <QAction>
#include <QActionGroup>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <array>

namespace cumadh::app {
namespace {

using Choice = SymmetryController::Choice;

QToolButton* commandButton(QAction* action, QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setDefaultAction(action);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setFocusPolicy(Qt::StrongFocus); // a Tab stop, pressed with Space
    button->setAccessibleName(HotkeyManager::displayName(action));
    return button;
}

} // namespace

SymmetryPanel::SymmetryPanel(SymmetryController* symmetry, QMenu* sculptMenu, HotkeyManager* hotkeys,
                             QWidget* parent)
    : QWidget(parent), m_symmetry(symmetry) {
    setObjectName(QStringLiteral("panel.mirror"));

    // ---- The Sculpt menu's Mirror submenu (MUDBOX_PARITY §3, §8) ----
    QMenu* menu = sculptMenu->addMenu(tr("Mirror Mo&de"));
    struct Item {
        Choice choice;
        const char* id;
        QString text;
        const char* shortcut;
    };
    const std::array<Item, SymmetryController::kChoiceCount> items = {{
        {Choice::Off, "symmetry.off", tr("&Off"), ""},
        {Choice::WorldX, "symmetry.worldX", tr("&X (World)"), "X"},
        {Choice::WorldY, "symmetry.worldY", tr("&Y (World)"), "Y"},
        {Choice::WorldZ, "symmetry.worldZ", tr("&Z (World)"), "Z"},
        {Choice::LocalX, "symmetry.localX", tr("&Local X"), ""},
        {Choice::LocalY, "symmetry.localY", tr("Lo&cal Y"), ""},
        {Choice::LocalZ, "symmetry.localZ", tr("Loc&al Z"), ""},
        {Choice::Tangent, "symmetry.tangent", tr("&Tangent"), ""},
        {Choice::Topological, "symmetry.topological", tr("To&pological"), ""},
    }};
    // Optional exclusivity: triggering the checked World axis again unchecks it, which
    // is §8's "toggle" (the mirror goes off).
    auto* group = new QActionGroup(this);
    group->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
    std::array<QAction*, SymmetryController::kChoiceCount> actions{};
    for (std::size_t i = 0; i < items.size(); ++i) {
        const Item& item = items[i];
        QAction* action = menu->addAction(item.text);
        action->setObjectName(QString::fromLatin1(item.id));
        action->setStatusTip(tr("Mirror strokes: %1").arg(SymmetryController::choiceName(item.choice)));
        action->setCheckable(true);
        action->setAutoRepeat(false);
        group->addAction(action);
        hotkeys->registerAction(action, QString::fromLatin1(item.shortcut));
        const Choice choice = item.choice;
        connect(action, &QAction::triggered, m_symmetry,
                [this, choice](bool checked) { m_symmetry->setChoice(checked ? choice : Choice::Off); });
        actions[i] = action;
    }
    menu->addSeparator();
    QAction* find = menu->addAction(tr("&Find Centre Edge"));
    find->setIconText(tr("Find Centre"));
    find->setObjectName(QStringLiteral("symmetry.findCentreEdge"));
    find->setStatusTip(tr("Find the object's topological mirror from an edge on its centre line"));
    hotkeys->registerAction(find, QString());
    connect(find, &QAction::triggered, m_symmetry, [this] { m_symmetry->findCentreEdge(); });
    QAction* pick = menu->addAction(tr("Pic&k Centre Edge"));
    pick->setIconText(tr("Pick Centre"));
    pick->setObjectName(QStringLiteral("symmetry.pickCentreEdge"));
    pick->setStatusTip(tr("Then click near an edge on the object's centre line in the viewport"));
    hotkeys->registerAction(pick, QString());
    connect(pick, &QAction::triggered, m_symmetry, &SymmetryController::armPick);

    // ---- The panel ----
    m_choice = new QComboBox(this);
    for (const Item& item : items) {
        m_choice->addItem(SymmetryController::choiceName(item.choice), static_cast<int>(item.choice));
    }
    m_choice->setAccessibleName(tr("Mirror"));
    m_choice->setFocusPolicy(Qt::StrongFocus);
    auto* choiceLabel = new QLabel(tr("Mirror t&ype:"), this);
    choiceLabel->setBuddy(m_choice);

    // One row, so the dock stays short: the list, then the two centre-edge commands.
    auto* row = new QHBoxLayout;
    row->addWidget(m_choice, 1);
    row->addWidget(commandButton(find, this));
    row->addWidget(commandButton(pick, this));

    m_status = new QLabel(this);
    m_status->setAccessibleName(tr("Mirror status"));
    makeKeyboardReadable(m_status);

    auto* form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->addRow(choiceLabel, row);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(form);
    layout->addWidget(m_status);

    connect(m_choice, &QComboBox::activated, this, [this](int index) {
        m_symmetry->setChoice(static_cast<Choice>(m_choice->itemData(index).toInt()));
    });
    connect(m_symmetry, &SymmetryController::choiceChanged, this, [this, actions](Choice choice) {
        actions[static_cast<std::size_t>(choice)]->setChecked(true);
        sync();
    });
    const auto showStatus = [this] {
        m_status->setText(m_symmetry->status());
        m_status->setToolTip(m_symmetry->details());
        m_status->setAccessibleDescription(m_symmetry->details());
    };
    connect(m_symmetry, &SymmetryController::statusChanged, this, showStatus);
    actions[static_cast<std::size_t>(m_symmetry->choice())]->setChecked(true);
    sync();
    showStatus();
}

void SymmetryPanel::sync() {
    const QSignalBlocker block(m_choice);
    m_choice->setCurrentIndex(m_choice->findData(static_cast<int>(m_symmetry->choice())));
}

} // namespace cumadh::app
