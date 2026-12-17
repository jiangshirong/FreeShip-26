// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonObject>
#include <QWidget>
#include <array>
#include <memory>
#include <optional>
#include <utility>

class QLabel;
class QCheckBox;
class QComboBox;
class QPushButton;
class QTimer;
class QToolButton;
class QStackedLayout;
class OpenFoamChoiceTable;

class OpenFoamView final : public QWidget {
public:
    explicit OpenFoamView(QWidget* parent=nullptr, bool meshPreview=false, bool samplePreview=false);
    void setCase(const QString& directory, const QJsonObject& fields, bool failed=false, int sliceAxis=-1,
                 bool meshRunning=false);
    QString surfacePath() const;

private:
    class Canvas;
    struct Surface;
    void hideEvent(QHideEvent* event) override;
    void showSurface();
    void selectFrame();
    void translate();
    void updateTime();
    void stopPlayback();
    void preparePlayback();
    void scheduleNextFrame(int index);
    void preloadNextFrame();
    void advancePlayback();
    void preloadMesh();
    QString surfacePath(const QString& relative) const;

    QString directory_;
    QString latestMesh_;
    QString liveMeshPath_, liveMeshStage_;
    QString meshLoadingPath_, meshLoadedPath_, displayedMeshPath_;
    QJsonObject liveFrame_, loadingFrame_, loadedFrame_;
    bool followMesh_=true, meshRunning_=false;
    const bool meshPreview_, samplePreview_;
    QJsonArray frames_;
    QJsonObject files_;
    QHash<QString, std::shared_ptr<const Surface>> loaded_;
    Canvas* canvas_;
    QLabel *time_, *empty_;
    OpenFoamChoiceTable *surface_, *field_;
    QComboBox *frame_=nullptr;
    QStackedLayout* stack_;
    QPushButton *play_=nullptr, *export_=nullptr;
    QToolButton* meshDisplay_=nullptr;
    QTimer* playback_=nullptr;
    QElapsedTimer playbackClock_;
    double playbackStartTime_=0;
    using SurfaceData = std::shared_ptr<const Surface>;
    QFutureWatcher<SurfaceData>* preload_=nullptr;
    QFutureWatcher<SurfaceData>* meshLoader_=nullptr;
    SurfaceData liveMesh_;
    SurfaceData nextSurface_;
    QString nextPath_;
    int nextFrame_=-1;
    quint64 preloadGeneration_=0, preloadJobGeneration_=0;
    bool playing_=false, advancing_=false, nextReady_=false, waitingForFrame_=false, preloadInFlight_=false;
    bool playbackEnded_=false;
    using FieldRanges=std::array<std::pair<double,double>,3>;
    QFutureWatcher<std::optional<FieldRanges>>* rangeLoader_=nullptr;
    QHash<QString,FieldRanges> playbackRanges_;
    QString rangeRegion_;
    QCheckBox* mesh_=nullptr;
    double timeSeconds_=0;
    int timeDecimals_=-1;
    double pressureScale_=0;
    bool failed_=false;
    int sliceAxis_=-1;
};
