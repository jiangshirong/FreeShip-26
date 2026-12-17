#pragma once
#include "core/developed_plates.h"
#include "core/model_snapshot.h"
#include "plate_assembly.h"
#include <QDialog>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <functional>
#include <memory>
class ModelSession;class QTreeWidget;class QTreeWidgetItem;class StudioMessage;class QTableWidget;class QDoubleSpinBox;
class QAction;class QToolButton;class QGraphicsScene;class QGraphicsView;class QGraphicsItem;class QPagedPaintDevice;
class QSpinBox;
class QLabel;
class QPainter;
class StudioAutomaticNumber;
class PlatesDialog final:public QDialog {
public:
    PlatesDialog(ModelSession& session,bool hidden,QWidget* parent=nullptr);
    ~PlatesDialog() override;
    void generateIfNeeded();
    void receive(const QJsonObject&);void showFailure(const QString&);void refreshState();
    QString exportFile(const QString& path,const QString& format);
    QJsonObject result()const;
    QJsonObject measureDrag();
    bool hasResult()const{return data_&&!data_->plates.isEmpty();}
    QString failure()const{return failure_;}
    std::function<void(const QString&,quint64,const QVector<QVector<fs::Vec3>>&)> onDiagnosticFaces;
    void reject()override;
protected:
    void changeEvent(QEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void showEvent(QShowEvent* event) override;
private:
    friend class MainWindow;
    void previewAssembly();
    void buildScene();void updateItems();void positionChanged(int row);void select(int row);void placePlate(int row);
    void updateGrid();
    void drawPlateNames(QPainter& painter);
    void translatePlateNames();
    void rebuildLayerTree();
    void syncPlateVisibility();
    void refreshRotationGuide(bool canRotate);
    void finishRotationGuide(bool completed);
    static int plateIndex(const QTreeWidgetItem* item);
    int currentPlate() const;
    void setCurrentPlate(int index);
    void refreshDiagnosticFaces();
    PlateEdgeHit edgeAt(QPoint pos)const;
    int plateAt(QPoint pos)const;
    void highlightSeam(int index,bool unpaired=false);
    PlateEdgeHit hovered_,singleEdge_;
    QVector<PlateSeam> seams_;int seam_=-1;
    struct PdfSheet;
    std::shared_ptr<PdfSheet> pdfSheet(bool prepare=true);
    bool selectPdfSettings(std::shared_ptr<PdfSheet>& sheet);
    void choosePaperModel();
    void fit();void chooseExport(const QString& format);
    ModelSession& session_;bool hidden_,updating_=false;QString failure_,completionMessage_;
    std::unique_ptr<fs::DevelopedPlates> data_;
    std::shared_ptr<const fs::ModelSnapshot> resultModel_;
    QTreeWidget* layerTree_;
    QHash<fs::EntityId,QTreeWidgetItem*> layerRows_;
    QList<QTreeWidgetItem*> plateRows_;
    std::shared_ptr<const fs::ModelSnapshot> treeModel_;
    QHash<fs::EntityId,bool> layerOverrides_;
    QSet<fs::EntityId> occupiedLayers_,requestLayers_;
    QSet<int> hiddenPlates_;
    StudioMessage *status_,*plateNote_,*diagnosticNote_;QTableWidget* metrics_;
    QWidget* rotationPresets_;
    double pdfNumerator_=1,pdfDenominator_=0,pdfFixedDenominator_=1;
    std::array<StudioAutomaticNumber*, 2> gridInputs_{};
    std::array<QLabel*, 2> gridUnits_{};
    std::array<double, 2> gridSpacing_{1., 1.};
    QSpinBox* fontSize_;
    QToolButton* viewButton_;
    QWidget* errorLegend_;
    QAction *fill_,*interior_,*errors_,*dimensions_,*names_,*submerged_,*boxes_;
    std::array<QAction*,4> sections_{};
    QGraphicsScene* scene_=nullptr;QGraphicsView* view_;QVector<QGraphicsItem*> items_;
    struct NamePlacement { QRectF rect; QPointF anchor, leader; bool backed=false; };
    QHash<int,NamePlacement> namePlacements_;
    QTransform nameViewTransform_;
    QSize nameViewportSize_;
    bool nameLayoutDirty_=true;
    QString rotationGuideSettings_;
    QPointer<QWidget> rotationGuide_;
    bool rotationGuideQueued_=false;
};
