#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

// A rectangle in normalized canvas coordinates: (0, 0) is the top-left corner
// and (1, 1) the bottom-right. Layouts are written this way so that one
// definition fits any canvas size (plan idea I-2); this is its first use.
struct NormalizedRect {
    double x = 0.0;
    double y = 0.0;
    double width = 1.0;
    double height = 1.0;
};

inline constexpr NormalizedRect kFullCanvas{0.0, 0.0, 1.0, 1.0};

// OBS alignment flags (obs_align in libobs).
namespace ObsAlignment {
inline constexpr int kCenter = 0;
inline constexpr int kLeft = 1 << 0;
inline constexpr int kRight = 1 << 1;
inline constexpr int kTop = 1 << 2;
inline constexpr int kBottom = 1 << 3;
}  // namespace ObsAlignment

// Inside the canvas, with a positive size.
bool isValidRect(const NormalizedRect& rect);

// A picture-in-picture window in the bottom-right corner: size is the fraction
// of the canvas it covers in each direction, margin the gap to the edges.
NormalizedRect bottomRightPictureInPicture(double size, double margin);

// The sceneItemTransform for SetSceneItemTransform that puts a source inside
// rect on a canvas of the given pixel size. The item is anchored by its
// top-left corner and scaled to fit inside the rectangle, keeping its aspect
// ratio (OBS_BOUNDS_SCALE_INNER), so it works for a camera of any resolution.
QJsonObject sceneItemTransformFor(const NormalizedRect& rect, int canvasWidth, int canvasHeight);

// The highest versioned input kind for an unversioned one: "color_source"
// picks "color_source_v3" over "color_source_v2" and "color_source". Empty when
// none is available. OBS bumps these suffixes between releases, so the probe
// asks rather than hard-coding one.
QString chooseInputKind(const QStringList& availableKinds, const QString& unversionedKind);
