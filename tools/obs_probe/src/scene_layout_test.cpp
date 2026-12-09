#include "scene_layout.h"

#include <gtest/gtest.h>

TEST(SceneLayoutTest, FullCanvasCoversTheCanvas) {
    const QJsonObject transform = sceneItemTransformFor(kFullCanvas, 1920, 1080);
    EXPECT_EQ(transform.value(QStringLiteral("positionX")).toDouble(), 0.0);
    EXPECT_EQ(transform.value(QStringLiteral("positionY")).toDouble(), 0.0);
    EXPECT_EQ(transform.value(QStringLiteral("boundsWidth")).toDouble(), 1920.0);
    EXPECT_EQ(transform.value(QStringLiteral("boundsHeight")).toDouble(), 1080.0);
}

TEST(SceneLayoutTest, TransformAnchorsTopLeftAndScalesInsideTheBounds) {
    const QJsonObject transform = sceneItemTransformFor(kFullCanvas, 1280, 720);
    EXPECT_EQ(transform.value(QStringLiteral("alignment")).toInt(), ObsAlignment::kTop | ObsAlignment::kLeft);
    EXPECT_EQ(transform.value(QStringLiteral("alignment")).toInt(), 5);
    EXPECT_EQ(transform.value(QStringLiteral("boundsType")).toString().toStdString(), "OBS_BOUNDS_SCALE_INNER");
    EXPECT_EQ(transform.value(QStringLiteral("boundsAlignment")).toInt(), ObsAlignment::kCenter);
}

TEST(SceneLayoutTest, PictureInPictureLandsInTheBottomRightCorner) {
    const NormalizedRect pip = bottomRightPictureInPicture(0.25, 0.04);
    EXPECT_TRUE(isValidRect(pip));

    const QJsonObject transform = sceneItemTransformFor(pip, 1920, 1080);
    EXPECT_EQ(transform.value(QStringLiteral("positionX")).toDouble(), 1363.0);  // 0.71 * 1920 = 1363.2
    EXPECT_EQ(transform.value(QStringLiteral("positionY")).toDouble(), 767.0);   // 0.71 * 1080 = 766.8
    EXPECT_EQ(transform.value(QStringLiteral("boundsWidth")).toDouble(), 480.0);
    EXPECT_EQ(transform.value(QStringLiteral("boundsHeight")).toDouble(), 270.0);
}

TEST(SceneLayoutTest, OneLayoutFitsAnyCanvas) {
    const NormalizedRect pip = bottomRightPictureInPicture(0.25, 0.04);
    const QJsonObject transform = sceneItemTransformFor(pip, 3840, 2160);
    EXPECT_EQ(transform.value(QStringLiteral("boundsWidth")).toDouble(), 960.0);
    EXPECT_EQ(transform.value(QStringLiteral("boundsHeight")).toDouble(), 540.0);
}

TEST(SceneLayoutTest, RectsMustStayInsideTheCanvas) {
    EXPECT_TRUE(isValidRect(kFullCanvas));
    EXPECT_FALSE(isValidRect(NormalizedRect{0.5, 0.5, 0.6, 0.2}));
    EXPECT_FALSE(isValidRect(NormalizedRect{-0.1, 0.0, 0.5, 0.5}));
    EXPECT_FALSE(isValidRect(NormalizedRect{0.0, 0.0, 0.0, 0.5}));
    EXPECT_FALSE(isValidRect(bottomRightPictureInPicture(0.9, 0.2)));
}

TEST(SceneLayoutTest, ChoosesTheNewestInputKind) {
    const QStringList kinds = {
        QStringLiteral("color_source"),
        QStringLiteral("color_source_v3"),
        QStringLiteral("color_source_v2"),
        QStringLiteral("image_source"),
    };
    EXPECT_EQ(chooseInputKind(kinds, QStringLiteral("color_source")).toStdString(), "color_source_v3");
}

TEST(SceneLayoutTest, InputKindVersionsCompareAsNumbers) {
    const QStringList kinds = {QStringLiteral("color_source_v9"), QStringLiteral("color_source_v10")};
    EXPECT_EQ(chooseInputKind(kinds, QStringLiteral("color_source")).toStdString(), "color_source_v10");
}

TEST(SceneLayoutTest, InputKindMustMatchTheWholeName) {
    const QStringList kinds = {QStringLiteral("color_source_extra"), QStringLiteral("my_color_source")};
    EXPECT_TRUE(chooseInputKind(kinds, QStringLiteral("color_source")).isEmpty());
    EXPECT_EQ(chooseInputKind({QStringLiteral("color_source")}, QStringLiteral("color_source")).toStdString(),
              "color_source");
}
