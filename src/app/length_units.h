#pragma once

// The length units preference (PRD M6 "Preferences: tablet API choice, colour theme, units";
// Preferences > General). MUDBOX_PARITY specifies no units behaviour (§1 lists the
// Preferences tabs, §12 an import "units" option Cumadh does not have), so this follows Mudbox's
// and Maya's convention: one scene unit is one centimetre, the unit FBX export already
// declares (UnitScaleFactor 1, io/export/fbx_export.h). The preference changes only how
// world-space lengths are shown and typed in the interface: the scene, projects, OBJ and FBX
// files keep their numbers whatever it is.
//
// The lengths the interface shows: the Camera panel's near and far clipping planes and
// Extract Texture Maps' search, occlusion and cavity distances. Brush sizes are screen pixels
// (MUDBOX_PARITY §3's default; world-unit sizes are not offered); the displacement scales of
// extraction and import are ratios between map values and the object's own units, so they
// stay plain numbers; the rest are counts, ratios, angles or texels.

#include <QObject>
#include <QString>

namespace cumadh::app {

enum class LengthUnit {
    Centimetres, // the scene unit and the default
    Millimetres,
    Metres,
    Inches,
};

inline constexpr LengthUnit kLengthUnits[] = {LengthUnit::Centimetres, LengthUnit::Millimetres,
                                              LengthUnit::Metres, LengthUnit::Inches};

// Centimetres (scene units) in one `unit`: 1, 0.1, 100, 2.54.
double centimetresPer(LengthUnit unit);
// A scene length as shown in `unit`, and a typed length in `unit` back in scene units.
double toDisplayLength(double sceneLength, LengthUnit unit);
double fromDisplayLength(double shownLength, LengthUnit unit);
// Decimals that keep a field's scene-unit precision (given for centimetres) in `unit`:
// one fewer in millimetres, two more in metres, the same in inches.
int displayDecimals(int centimetreDecimals, LengthUnit unit);

// The id stored in preferences.ini ("cm", "mm", "m", "in"); an unknown id is centimetres.
QString lengthUnitId(LengthUnit unit);
LengthUnit lengthUnitFromId(const QString& id);
// The suffix a field shows after its number (" cm"), and the name Preferences lists.
QString lengthUnitSuffix(LengthUnit unit);
QString lengthUnitName(LengthUnit unit);

// The unit in effect for the whole interface. Fields showing lengths (LengthSpinBox) follow
// changed() and show their values again in the new unit.
class LengthUnits final : public QObject {
    Q_OBJECT

  public:
    static LengthUnits& instance();

    LengthUnit unit() const { return m_unit; }
    void setUnit(LengthUnit unit);

  signals:
    void changed(cumadh::app::LengthUnit unit);

  private:
    LengthUnit m_unit = LengthUnit::Centimetres;
};

} // namespace cumadh::app
