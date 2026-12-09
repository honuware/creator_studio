#include "scene_layout.h"

#include <QRegularExpression>

#include <cmath>

bool isValidRect(const NormalizedRect& rect) {
    return rect.x >= 0.0 && rect.y >= 0.0 && rect.width > 0.0 && rect.height > 0.0 &&
           rect.x + rect.width <= 1.0 && rect.y + rect.height <= 1.0;
}

NormalizedRect bottomRightPictureInPicture(double size, double margin) {
    return NormalizedRect{1.0 - size - margin, 1.0 - size - margin, size, size};
}

QJsonObject sceneItemTransformFor(const NormalizedRect& rect, int canvasWidth, int canvasHeight) {
    const auto pixels = [](double fraction, int extent) {
        return static_cast<double>(std::lround(fraction * extent));
    };

    QJsonObject transform;
    transform.insert(QStringLiteral("positionX"), pixels(rect.x, canvasWidth));
    transform.insert(QStringLiteral("positionY"), pixels(rect.y, canvasHeight));
    transform.insert(QStringLiteral("alignment"), ObsAlignment::kTop | ObsAlignment::kLeft);
    transform.insert(QStringLiteral("rotation"), 0.0);
    transform.insert(QStringLiteral("boundsType"), QStringLiteral("OBS_BOUNDS_SCALE_INNER"));
    transform.insert(QStringLiteral("boundsAlignment"), ObsAlignment::kCenter);
    transform.insert(QStringLiteral("boundsWidth"), pixels(rect.width, canvasWidth));
    transform.insert(QStringLiteral("boundsHeight"), pixels(rect.height, canvasHeight));
    return transform;
}

QString chooseInputKind(const QStringList& availableKinds, const QString& unversionedKind) {
    const QRegularExpression versioned(
        QStringLiteral("^%1(?:_v(\\d+))?$").arg(QRegularExpression::escape(unversionedKind)));

    QString best;
    int bestVersion = -1;
    for (const QString& kind : availableKinds) {
        const QRegularExpressionMatch match = versioned.match(kind);
        if (!match.hasMatch()) {
            continue;
        }
        // The unversioned name is version 1 in OBS's scheme.
        const int version = match.capturedLength(1) > 0 ? match.captured(1).toInt() : 1;
        if (version > bestVersion) {
            bestVersion = version;
            best = kind;
        }
    }
    return best;
}
