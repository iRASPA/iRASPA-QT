/********************************************************************************************************************
    iRASPA: GPU-accelated visualisation software for materials scientists
    Copyright (c) 2016-2021 David Dubbeldam, Sofia Calero, Thijs J.H. Vlugt.
    D.Dubbeldam@uva.nl            https://www.uva.nl/en/profile/d/u/d.dubbeldam/d.dubbeldam.html
    S.Calero@tue.nl               https://www.tue.nl/en/research/researchers/sofia-calero/
    t.j.h.vlugt@tudelft.nl        http://homepage.tudelft.nl/v9k6y

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
 ********************************************************************************************************************/

#include "atomtreeview.h"
#include <QPainter>
#include <QtCore>
#include <QStyleOption>
#include <QHeaderView>
#include <QLineEdit>
#include <QItemSelection>
#include <QDrag>
#include <QActionGroup>
#include <QColorDialog>
#include <algorithm>
#include <set>
#include "atomtreeviewinsertatomcommand.h"
#include "atomtreeviewinsertatomgroupcommand.h"
#include "atomtreeviewdeleteselectioncommand.h"
#include "atomtreeviewchangeselectioncommand.h"
#include "atomtreeviewmakesupercellcommand.h"
#include "atomtreeviewflattenhierarchycommand.h"
#include "atomtreeviewcopyselectiontonewmoviecommand.h"
#include "atomtreeviewmoveselectiontonewmoviecommand.h"
#include "atomtreeviewinvertselectioncommand.h"
#include "atomtreeviewchangecoloroverridecommand.h"
#include "skpdbwriter.h"
#include "skcifwriter.h"
#include "skmmcifwriter.h"
#include "skposcarwriter.h"
#include "skxyzwriter.h"
#include "savecifformatdialog.h"
#include "savemmcifformatdialog.h"
#include "savepdbformatdialog.h"
#include "savexyzformatdialog.h"
#include "saveposcarformatdialog.h"
#include "mainwindow.h"
#include "atomtreeviewfindsymmetrycommand.h"
#include "atomtreeviewfindprimitivecommand.h"
#include "atomtreeviewfindnigglicommand.h"
#include "atomtreeviewwrapatomstocellcommand.h"
#include "atomtreeviewremovesymmetrycommand.h"
#include "atomviewer.h"
#include "protein.h"
#include "proteincrystal.h"
#include "dna.h"
#include "dnacrystal.h"
#include "proteinribbonsegmentsupport.h"

AtomTreeView::AtomTreeView(QWidget* parent): QTreeView(parent ), _atomModel(std::make_shared<AtomTreeViewModel>())
{
  this->setModel(_atomModel.get());

  this->viewport()->setMouseTracking(true);

  this->setUniformRowHeights(true);
  this->setHeaderHidden(true);
  this->setAlternatingRowColors(true);
  this->setSelectionBehavior (QAbstractItemView::SelectRows);
  this->setSelectionMode(QAbstractItemView::ExtendedSelection);

  this->setStyleSheet(":disabled { color: dark-grey;  background-color: rgb(255, 255, 255);}");

  setDragEnabled(true);
  setAcceptDrops(true);
  setDropIndicatorShown(true);
  setDragDropMode(DragDropMode::InternalMove);
  setDragDropOverwriteMode(false);
  //setDefaultDropAction(Qt::MoveAction);

  setItemsExpandable(true);
  setRootIsDecorated(true);

  this->setContextMenuPolicy(Qt::CustomContextMenu);
  QObject::connect(this, &QWidget::customContextMenuRequested, this, &AtomTreeView::ShowContextMenu);

  _dropIndicatorRect = QRect();

  pushButtonDelegate = new AtomTreeViewPushButtonStyledItemDelegate(this);
  this->setItemDelegateForColumn(1, pushButtonDelegate);

  ribbonVisibilityDelegate = new AtomTreeViewRibbonVisibilityStyledItemDelegate(this);
  this->setItemDelegateForColumn(0, ribbonVisibilityDelegate);

  this->header()->setStretchLastSection(true);
  this->setColumnWidth(0,130);
  this->setColumnWidth(1,50);
  this->setColumnWidth(2,20);
  this->setColumnWidth(3,40);
  this->setColumnWidth(4,65);
  this->setColumnWidth(5,65);
  this->setColumnWidth(6,65);
  this->setColumnWidth(7,65);

  QObject::connect(model(),&QAbstractItemModel::modelReset, this, &AtomTreeView::reloadSelection);
  QObject::connect(_atomModel.get(),&AtomTreeViewModel::collapse, this, &AtomTreeView::collapse);
  QObject::connect(_atomModel.get(),&AtomTreeViewModel::expand, this, &AtomTreeView::expand);
  QObject::connect(_atomModel.get(), &AtomTreeViewModel::reloadSelection, this, &AtomTreeView::reloadSelection);
  QObject::connect(_atomModel.get(), &AtomTreeViewModel::rendererReloadData, this, &AtomTreeView::rendererReloadData);

  QObject::connect(_atomModel.get(), &AtomTreeViewModel::updateSelection, this, &AtomTreeView::reloadSelection);
  QObject::connect(_atomModel.get(), &AtomTreeViewModel::updateNetCharge, this, &AtomTreeView::updateNetChargeLineEdit);
}

void AtomTreeView::setNetChargeLineEdit(QLineEdit* lineEdit)
{
  _netChargeLineEdit = lineEdit;
  _netChargeLineEdit->setReadOnly(true);
  _netChargeLineEdit->setEnabled(true);
}

void AtomTreeView::setMainWindow(MainWindow* mainWindow)
{
  _mainWindow = mainWindow;
  _atomModel->setMainWindow(mainWindow);
}


void AtomTreeView::setBondModel(std::shared_ptr<BondListViewModel> bondModel)
{
  _bondModel = bondModel;
}

void AtomTreeView::setSceneModel(std::shared_ptr<SceneTreeViewModel> sceneModel)
{
  _sceneModel = sceneModel;
}

void AtomTreeView::resetData()
{
  _atomModel->resetData();
}

void AtomTreeView::setProject(std::shared_ptr<ProjectTreeNode> projectTreeNode)
{
  _projectTreeNode = projectTreeNode;
  _iRASPAProject.reset();
  _iraspaStructure.reset();

  if (projectTreeNode)
  {
    _atomModel->setProject(projectTreeNode);
    setEnabled(projectTreeNode->isEditable());
    _iRASPAProject = projectTreeNode->representedObject();
    if(_iRASPAProject)
    {
      if(std::shared_ptr<Project> project = _iRASPAProject->project())
      {
        if (std::shared_ptr<ProjectStructure> projectStructure = std::dynamic_pointer_cast<ProjectStructure>(project))
        {
          std::shared_ptr<Scene> selectedScene = projectStructure->sceneList()->selectedScene();
          std::shared_ptr<Movie> selectedMovie = selectedScene? selectedScene->selectedMovie() : nullptr;
          std::shared_ptr<iRASPAObject> iraspaStructure = selectedMovie ? selectedMovie->frameAtIndex(0) : nullptr;
          _iraspaStructure = iraspaStructure;

          if(iraspaStructure)
          {
            if (std::shared_ptr<AtomViewer> atomViewer = std::dynamic_pointer_cast<AtomViewer>(iraspaStructure->object()))
            {
              double netCharge = atomViewer->atomsTreeController()->netCharge();
              _netChargeLineEdit->setText(QString::number(netCharge));
            }
          }
        }
      }
    }
  }

  // reload and resize the columns
  _atomModel->setFrame(_iraspaStructure);
  this->reloadData();
}

void AtomTreeView::setSelectedFrame(std::shared_ptr<iRASPAObject> iraspastructure)
{
  _iraspaStructure = iraspastructure;

  if(AtomTreeViewModel* atomModel = qobject_cast<AtomTreeViewModel*>(model()))
  {
    atomModel->setFrame(iraspastructure);
  }
}

SKAtomTreeNode* AtomTreeView::getItem(const QModelIndex &index) const
{
  if(_iraspaStructure)
  {
    std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object());
    if (index.isValid())
    {
       SKAtomTreeNode *item = static_cast<SKAtomTreeNode*>(index.internalPointer());
       if (item)
       {
         return item;
       }
    }
    return structure->atomsTreeController()->hiddenRootNode().get();
  }
  return nullptr;
}

void AtomTreeView::keyPressEvent(QKeyEvent *event)
{
  if( event->type() == QEvent::KeyPress )
  {
    QKeyEvent * keyEvent = dynamic_cast<QKeyEvent*>(event);
    if( keyEvent->key() == Qt::Key_Delete )
    {
      deleteSelection();
    }
  }
  QTreeView::keyPressEvent(event);
}

void AtomTreeView::mousePressEvent(QMouseEvent *e)
{
  if(e->button() == Qt::MouseButton::RightButton)
  {
    return;
  }

  // a click on the color dot changes the color of the selection (when the row is part of it) or of that row only,
  // handled here because the view would otherwise change the selection before the delegate sees the click
  QModelIndex index;
  #if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const QPoint position = e->position().toPoint();
  #else
    const QPoint position = e->pos();
  #endif
  if(e->button() == Qt::MouseButton::LeftButton && _projectTreeNode && _projectTreeNode->isEditable() && isOnColorDot(position, index))
  {
    SKAtomTreeNode *item = static_cast<SKAtomTreeNode*>(index.internalPointer());
    std::shared_ptr<SKAtomTreeNode> node = item->shared_from_this();
    std::vector<std::shared_ptr<SKAtomTreeNode>> selectedNodes = selectedLeafNodes();
    if(std::find(selectedNodes.begin(), selectedNodes.end(), node) != selectedNodes.end())
    {
      changeColorOfAtoms(selectedNodes);
    }
    else
    {
      changeColorOfAtoms({node});
    }
    e->accept();
    return;
  }

  QTreeView::mousePressEvent(e);
}

void AtomTreeView::mouseReleaseEvent(QMouseEvent *e)
{
  QModelIndex index;
  #if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const QPoint position = e->position().toPoint();
  #else
    const QPoint position = e->pos();
  #endif
  if(e->button() == Qt::MouseButton::LeftButton && _projectTreeNode && _projectTreeNode->isEditable() && isOnColorDot(position, index))
  {
    e->accept();
    return;
  }

  QTreeView::mouseReleaseEvent(e);
}

void AtomTreeView::mouseDoubleClickEvent(QMouseEvent *e)
{
  // a double-click on the color dot must not start editing the name
  QModelIndex index;
  #if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const QPoint position = e->position().toPoint();
  #else
    const QPoint position = e->pos();
  #endif
  if(_projectTreeNode && _projectTreeNode->isEditable() && isOnColorDot(position, index))
  {
    e->accept();
    return;
  }

  QTreeView::mouseDoubleClickEvent(e);
}


void AtomTreeView::selectionChanged(const QItemSelection &selected, const QItemSelection &deselected)
{
  qDebug() << "Number of selected atoms: " << selected.size();

  if(_iraspaStructure)
  {
    if (std::shared_ptr<AtomViewer> atomViewer = std::dynamic_pointer_cast<AtomViewer>(_iraspaStructure->object()))
    {

      std::shared_ptr<SKAtomTreeController> atomTreeControler = atomViewer->atomsTreeController();

      AtomSelectionIndexPaths previousAtomSelection = atomTreeControler->selectionIndexPaths();
      BondSelectionIndexSet previousBondSelection{};
      if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
      {
        previousBondSelection = structure->bondSetController()->selectionIndexSet();
      }

      for(QModelIndex index : deselected.indexes())
      {
        if(index.column() == 0)
        {
          IndexPath indexPath = IndexPath::indexPath(index);
          atomTreeControler->removeSelectionIndexPath(indexPath);

          SKAtomTreeNode *node = getItem(index);
          std::shared_ptr<SKAtomTreeNode> atom = node->shared_from_this();
          atomTreeControler->removeSelectionIndexPath(atom->indexPath());

          if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
          {
            std::shared_ptr<SKBondSetController> bondListControler = structure->bondSetController();
            // remove bonds that are connected to this atom from the selection
            int bondIndex=0;
            for(const std::shared_ptr<SKAsymmetricBond> &bond : bondListControler->arrangedObjects())
            {
              if(bond->atom1() == atom->representedObject() || bond->atom2() == atom->representedObject())
              {
                bondListControler->selectionIndexSet().erase(bondIndex);
              }
              bondIndex++;
            }
          }
        }
      }

      for(QModelIndex index : selected.indexes())
      {
        if(index.column() == 0)
        {
          IndexPath indexPath = IndexPath::indexPath(index);
          atomTreeControler->insertSelectionIndexPath(indexPath);
        }
      }

      if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
      {
        structure->bondSetController()->correctBondSelectionDueToAtomSelection();
      }

      AtomSelectionIndexPaths atomSelection = atomTreeControler->selectionIndexPaths();
      BondSelectionIndexSet bondSelection{};
      if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
      {
        bondSelection = structure->bondSetController()->selectionIndexSet();
      }

      AtomTreeViewChangeSelectionCommand *changeSelectionCommand = new AtomTreeViewChangeSelectionCommand(_mainWindow, _atomModel, _bondModel,
                                                                                                          _iraspaStructure,
                                                                                                          atomSelection, previousAtomSelection,
                                                                                                          bondSelection, previousBondSelection, nullptr);
      _iRASPAProject->undoManager().push(changeSelectionCommand);
    }
  }
}

void AtomTreeView::paintEvent(QPaintEvent *event)
{
  QPainter painter(viewport());
  drawTree(&painter, event->region());
  paintDropIndicator(painter);
}

void AtomTreeView::paintDropIndicator(QPainter& painter)
{
  if(state() == QAbstractItemView::DraggingState)
  {
    QStyleOption opt = QStyleOption();
    #if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
      opt.init(this);
    #else
      opt.initFrom(this);
    #endif
    opt.rect = _dropIndicatorRect;
    QRect rect = opt.rect;

    QBrush brush = QBrush(QColor(Qt::black));

    if(rect.height() == 0)
    {
      QPen pen = QPen(brush, 2, Qt::SolidLine);
      painter.setPen(pen);
      painter.drawLine(rect.topLeft(), rect.topRight());
    }
    else
    {
      QPen pen = QPen(brush, 2, Qt::SolidLine);
      painter.setPen(pen);
      painter.drawRect(rect);
    }
  }
}

void AtomTreeView::startDrag(Qt::DropActions supportedActions)
{
  QModelIndexList selectionIndexes = selectionModel()->selectedRows();

  std::cout << "Start drag: " << selectionIndexes.count() << std::endl;

  if(!selectionIndexes.isEmpty())
  {
    QMimeData* mimeData = model()->mimeData(selectionIndexes);
    QDrag* drag = new QDrag(this);
    drag->setMimeData(mimeData);
    Qt::DropAction dropAction = Qt::IgnoreAction;
    if((supportedActions & Qt::CopyAction) && (dragDropMode() != QAbstractItemView::InternalMove))
    {
      dropAction = Qt::CopyAction;
    }
    if(drag->exec(supportedActions, dropAction) == Qt::MoveAction)
    {

     // emit invalidateCachedAmbientOcclusionTexture(std::vector<std::shared_ptr<RKRenderStructure>>{_structures.begin(), _structures.end()});
      emit rendererReloadData();

      reloadSelection();
    }
  }
}


void AtomTreeView::dragMoveEvent(QDragMoveEvent *event)
{
#if (QT_VERSION < QT_VERSION_CHECK(6,0,0))
  QPoint pos = event->pos();
#else
  QPoint pos = event->position().toPoint();
#endif
  QModelIndex index = indexAt(mapFromParent(pos));

  int columnCount = model()->columnCount();

  QRect rect = visualRect(index);
  QRect rect_left = visualRect(index.sibling(index.row(), 0));
  QRect rect_right = visualRect(index.sibling(index.row(), header()->logicalIndex(columnCount - 1)));

#if (QT_VERSION < QT_VERSION_CHECK(6,0,0))
  QAbstractItemView::DropIndicatorPosition dropIndicatorPosition = position(event->pos(), rect, index);
#else
  QAbstractItemView::DropIndicatorPosition dropIndicatorPosition = position(event->position().toPoint(), rect, index);
#endif

  if (dropIndicatorPosition == AboveItem)
  {
    _dropIndicatorRect = QRect(rect_left.left(), rect_left.top(), rect_right.right() - rect_left.left(), 0);
    event->accept();
  }
  else if(dropIndicatorPosition == BelowItem)
  {
    _dropIndicatorRect = QRect(rect_left.left(), rect_left.bottom(), rect_right.right() - rect_left.left(), 0);
    event->accept();
  }
  else if(dropIndicatorPosition == OnItem && index.flags() & Qt::ItemIsDropEnabled)
  {
    _dropIndicatorRect = QRect(rect_left.left(), rect_left.top(), rect_right.right() - rect_left.left(), rect.height());
    event->accept();
  }
  else
  {
    _dropIndicatorRect = QRect();
  }

  model()->setData(index, dropIndicatorPosition, Qt::UserRole);

  viewport()->update();
}

QAbstractItemView::DropIndicatorPosition AtomTreeView::position(QPoint pos, QRect rect, QModelIndex index)
{
  Q_UNUSED(index);
  QAbstractItemView::DropIndicatorPosition r = OnViewport;

  //  margin*2 must be smaller than row height, or the drop onItem rect won't show
  double margin = 6;
  if (pos.y() - rect.top() < margin)
    r = QAbstractItemView::AboveItem;
  else if(rect.bottom() - pos.y() < margin)
    r = QAbstractItemView::BelowItem;
  else if((pos.y() - rect.top() > margin) && (rect.bottom() - pos.y() > margin))
    r = QAbstractItemView::OnItem;

  return r;
}

void AtomTreeView::reloadSelection()
{
  qDebug() << "AtomTreeView::reloadSelection()";
  if(AtomTreeViewModel* pModel = qobject_cast<AtomTreeViewModel*>(model()))
  {
    whileBlocking(selectionModel())->clearSelection();

    for(QModelIndex index : pModel->selectedIndexes())
    {
      whileBlocking(selectionModel())->select(index, QItemSelectionModel::Select|QItemSelectionModel::Rows);
    }
  }
  viewport()->update();
}

void AtomTreeView::reloadData()
{
  if(_iraspaStructure)
  {
    if(std::shared_ptr<AtomViewer> atomViewer = std::dynamic_pointer_cast<AtomViewer>(_iraspaStructure->object()))
    {
      std::shared_ptr<SKAtomTreeController> atomTreeController = atomViewer->atomsTreeController();

      if(atomTreeController->rootNodes().size() > 0)
      {
        this->header()->setStretchLastSection(true);
        this->setColumnWidth(0,120);
        this->resizeColumnToContents(1);
        this->resizeColumnToContents(2);
        this->resizeColumnToContents(3);
        this->resizeColumnToContents(4);
        this->resizeColumnToContents(5);
        this->resizeColumnToContents(6);
      }
    }
  }
}

void AtomTreeView::dropEvent(QDropEvent * event)
{
#if (QT_VERSION < QT_VERSION_CHECK(6,0,0))
  QModelIndex droppedIndex = indexAt( event->pos() );
#else
  QModelIndex droppedIndex = indexAt( event->position().toPoint() );
#endif
  if( !droppedIndex.isValid() )
    return;

  QTreeView::dropEvent(event);

  DropIndicatorPosition dp = dropIndicatorPosition();
  if (dp == QAbstractItemView::BelowItem)
  {
     droppedIndex = droppedIndex.sibling(droppedIndex.row() + 1, droppedIndex.column());
  }
}



QSize AtomTreeView::sizeHint() const
{
  return QSize(500, 800);
}

void AtomTreeView::deleteSelection()
{
  if(_projectTreeNode)
  {
    if(_projectTreeNode->isEditable())
    {
      if(std::shared_ptr<iRASPAProject> iRASPAProject = _projectTreeNode->representedObject())
      {
        if(std::shared_ptr<Project> project = iRASPAProject->project())
        {
          if (std::shared_ptr<ProjectStructure> projectStructure = std::dynamic_pointer_cast<ProjectStructure>(project))
          {
            if(std::shared_ptr<AtomEditor> atomViewer = std::dynamic_pointer_cast<AtomEditor>(_iraspaStructure->object()))
            {
              AtomSelectionNodesAndIndexPaths atomSelection = atomViewer->atomsTreeController()->selectionNodesAndIndexPaths();
              BondSelectionNodesAndIndexSet bondSelection{};
              if(std::shared_ptr<BondViewer> bondViewer = std::dynamic_pointer_cast<BondViewer>(_iraspaStructure->object()))
              {
                bondSelection = bondViewer->bondSetController()->selectionNodesAndIndexSet();
              }

              AtomTreeViewDeleteSelectionCommand *deleteSelectionCommand = new AtomTreeViewDeleteSelectionCommand(_mainWindow, _atomModel.get(), _bondModel.get(),
                                                                                                          projectStructure, _iraspaStructure, atomSelection, bondSelection, nullptr);
              _iRASPAProject->undoManager().push(deleteSelectionCommand);
            }
          }
        }
      }
    }
  }
}

void AtomTreeView::addAtom()
{
  if(_iraspaStructure)
  {
    if(std::shared_ptr<AtomEditor> atomViewer = std::dynamic_pointer_cast<AtomEditor>(_iraspaStructure->object()))
    {
      AtomSelectionNodesAndIndexPaths atomSelection = atomViewer->atomsTreeController()->selectionNodesAndIndexPaths();
      if(atomSelection.second.empty())
      {
        SKAtomTreeNode *parentNode = atomViewer->atomsTreeController()->hiddenRootNode().get();
        int row = int(parentNode->childCount());
        AtomTreeViewInsertAtomCommand *insertAtomCommand = new AtomTreeViewInsertAtomCommand(_mainWindow, this, _iraspaStructure, parentNode->shared_from_this(), row,
                                                                                             atomSelection, nullptr);
        _iRASPAProject->undoManager().push(insertAtomCommand);
        return;
      }
    }
  }
}

void AtomTreeView::addAtomGroup()
{
  if(_iraspaStructure)
  {
    if(std::shared_ptr<AtomEditor> atomViewer = std::dynamic_pointer_cast<AtomEditor>(_iraspaStructure->object()))
    {
      AtomSelectionNodesAndIndexPaths atomSelection = atomViewer->atomsTreeController()->selectionNodesAndIndexPaths();
      if(atomSelection.second.empty())
      {
        SKAtomTreeNode *parentNode = atomViewer->atomsTreeController()->hiddenRootNode().get();
        int row = int(parentNode->childCount());
        AtomTreeViewInsertAtomGroupCommand *insertAtomCommand = new AtomTreeViewInsertAtomGroupCommand(_mainWindow, this, _iraspaStructure, parentNode->shared_from_this(), row,
                                                                                                       atomSelection, nullptr);
        _iRASPAProject->undoManager().push(insertAtomCommand);
        return;
      }
    }
  }
}

void AtomTreeView::addAtom(QModelIndex index)
{
  if(_iraspaStructure)
  {
    if(std::shared_ptr<AtomEditor> atomViewer = std::dynamic_pointer_cast<AtomEditor>(_iraspaStructure->object()))
    {
      if(AtomTreeViewModel* pModel = qobject_cast<AtomTreeViewModel*>(model()))
      {
        QModelIndex parentIndex = index.isValid() ? index.parent() : QModelIndex();
        int row = index.isValid() ? index.row() + 1 : pModel->rowCount(index);
        SKAtomTreeNode *parentNode = pModel->nodeForIndex(parentIndex);

        AtomSelectionNodesAndIndexPaths atomSelection = atomViewer->atomsTreeController()->selectionNodesAndIndexPaths();

        AtomTreeViewInsertAtomCommand *insertAtomCommand = new AtomTreeViewInsertAtomCommand(_mainWindow, this, _iraspaStructure, parentNode->shared_from_this(), row,
                                                                                                       atomSelection, nullptr);
        _iRASPAProject->undoManager().push(insertAtomCommand);
      }
    }
  }
}

void AtomTreeView::addAtomGroup(QModelIndex index)
{
  if(_iraspaStructure)
  {
    if(std::shared_ptr<AtomEditor> atomViewer = std::dynamic_pointer_cast<AtomEditor>(_iraspaStructure->object()))
    {
      if(AtomTreeViewModel* pModel = qobject_cast<AtomTreeViewModel*>(model()))
      {
        QModelIndex parentIndex = index.isValid() ? index.parent() : QModelIndex();
        int row = index.isValid() ? index.row() + 1 : pModel->rowCount(index);
        SKAtomTreeNode *parentNode = pModel->nodeForIndex(parentIndex);

        AtomSelectionNodesAndIndexPaths atomSelection = atomViewer->atomsTreeController()->selectionNodesAndIndexPaths();

        AtomTreeViewInsertAtomGroupCommand *insertAtomCommand = new AtomTreeViewInsertAtomGroupCommand(_mainWindow, this, _iraspaStructure, parentNode->shared_from_this(), row,
                                                                                                       atomSelection, nullptr);
        _iRASPAProject->undoManager().push(insertAtomCommand);
      }
    }
  }
}

void AtomTreeView::flattenHierachy()
{
  if(_projectTreeNode)
  {
    if(_projectTreeNode->isEditable())
    {
      if(std::shared_ptr<iRASPAProject> iRASPAProject = _projectTreeNode->representedObject())
      {
        if(std::shared_ptr<Project> project = iRASPAProject->project())
        {
          if (std::shared_ptr<ProjectStructure> projectStructure = std::dynamic_pointer_cast<ProjectStructure>(project))
          {
            AtomTreeViewFlattenHierarchyCommand *flattenHierarchyCommand = new AtomTreeViewFlattenHierarchyCommand(_mainWindow, _atomModel.get(), _iraspaStructure, nullptr);
            iRASPAProject->undoManager().push(flattenHierarchyCommand);
          }
        }
      }
    }
  }
}

void AtomTreeView::makeSuperCell()
{
  if(_projectTreeNode)
  {
    if(_projectTreeNode->isEditable())
    {
      if(std::shared_ptr<iRASPAProject> iRASPAProject = _projectTreeNode->representedObject())
      {
        if(std::shared_ptr<Project> project = iRASPAProject->project())
        {
          if (std::shared_ptr<ProjectStructure> projectStructure = std::dynamic_pointer_cast<ProjectStructure>(project))
          {
            AtomTreeViewMakeSuperCellCommand *makeSuperCellCommand = new AtomTreeViewMakeSuperCellCommand(_mainWindow, _atomModel.get(), _iraspaStructure, nullptr);
            iRASPAProject->undoManager().push(makeSuperCellCommand);
          }
        }
      }
    }
  }
}

void AtomTreeView::copyToNewMovie()
{
  if(_projectTreeNode)
  {
    if(_projectTreeNode->isEditable())
    {
      if(std::shared_ptr<iRASPAProject> iRASPAProject = _projectTreeNode->representedObject())
      {
        if(std::shared_ptr<Project> project = iRASPAProject->project())
        {
          if (std::shared_ptr<ProjectStructure> projectStructure = std::dynamic_pointer_cast<ProjectStructure>(project))
          {
            if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
            {
              AtomSelectionIndexPaths atomSelection = structure->atomsTreeController()->selectionIndexPaths();
              BondSelectionIndexSet bondSelection = structure->bondSetController()->selectionIndexSet();
              AtomTreeViewCopySelectionToNewMovieCommand *newCopySelectionCommand = new AtomTreeViewCopySelectionToNewMovieCommand(_mainWindow,
                                                                                      _atomModel.get(), _sceneModel.get(),
                                                                                      projectStructure->sceneList(), _iraspaStructure,
                                                                                      atomSelection, bondSelection, nullptr);
              iRASPAProject->undoManager().push(newCopySelectionCommand);
            }
          }
        }
      }
    }
  }
}

void AtomTreeView::moveToNewMovie()
{
  if(_projectTreeNode)
  {
    if(_projectTreeNode->isEditable())
    {
      if(std::shared_ptr<iRASPAProject> iRASPAProject = _projectTreeNode->representedObject())
      {
        if(std::shared_ptr<Project> project = iRASPAProject->project())
        {
          if (std::shared_ptr<ProjectStructure> projectStructure = std::dynamic_pointer_cast<ProjectStructure>(project))
          {
            if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
            {
              AtomSelectionNodesAndIndexPaths atomSelection = structure->atomsTreeController()->selectionNodesAndIndexPaths();
              BondSelectionNodesAndIndexSet bondSelection = structure->bondSetController()->selectionNodesAndIndexSet();
              AtomTreeViewMoveSelectionToNewMovieCommand *newMoveSelectionCommand = new AtomTreeViewMoveSelectionToNewMovieCommand(_mainWindow,
                                                                                      _atomModel.get(), _bondModel.get(), _sceneModel.get(),
                                                                                      projectStructure->sceneList(), _iraspaStructure,
                                                                                      atomSelection, bondSelection, nullptr);
              iRASPAProject->undoManager().push(newMoveSelectionCommand);
            }
          }
        }
      }
    }
  }
}


void AtomTreeView::invertSelection()
{
  if(_projectTreeNode)
  {
    if(_projectTreeNode->isEditable())
    {
      if(std::shared_ptr<iRASPAProject> iRASPAProject = _projectTreeNode->representedObject())
      {
        if(std::shared_ptr<Project> project = iRASPAProject->project())
        {
          if (std::shared_ptr<ProjectStructure> projectStructure = std::dynamic_pointer_cast<ProjectStructure>(project))
          {
            if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
            {
              AtomSelectionIndexPaths atomSelection = structure->atomsTreeController()->selectionIndexPaths();
              BondSelectionNodesAndIndexSet bondSelection = structure->bondSetController()->selectionNodesAndIndexSet();
              AtomTreeViewInvertSelectionCommand *newInvertSelectionCommand = new AtomTreeViewInvertSelectionCommand(_mainWindow,
                                                                                    structure, atomSelection, bondSelection, nullptr);
              iRASPAProject->undoManager().push(newInvertSelectionCommand);
            }
          }
        }
      }
    }
  }
}

void AtomTreeView::scrollToFirstSelected()
{
  if(_iraspaStructure)
  {
    if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
    {
      AtomSelectionNodesAndIndexPaths selection = structure->atomsTreeController()->selectionNodesAndIndexPaths();
      if(!selection.second.empty())
      {
        std::shared_ptr<SKAtomTreeNode> firstSelected = (*selection.second.begin()).first;
        QModelIndex index = _atomModel->indexForNode(firstSelected.get());
        scrollTo(index,EnsureVisible);
      }
    }
  }
}

void AtomTreeView::scrollToLastSelected()
{
  if(_iraspaStructure)
  {
    if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
    {
      AtomSelectionNodesAndIndexPaths selection = structure->atomsTreeController()->selectionNodesAndIndexPaths();
      if(!selection.second.empty())
      {
        std::shared_ptr<SKAtomTreeNode> firstSelected = (*selection.second.rbegin()).first;
        QModelIndex index = _atomModel->indexForNode(firstSelected.get());
        scrollTo(index,EnsureVisible);
      }
    }
  }
}

void AtomTreeView::visibilityMatchSelection()
{
  if(_projectTreeNode)
  {
    if(_projectTreeNode->isEditable())
    {
      if(_iraspaStructure)
      {
        if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
        {
          std::vector<std::shared_ptr<SKAtomTreeNode>> flattenedNodes = structure->atomsTreeController()->flattenedLeafNodes();
          std::vector<std::shared_ptr<SKAsymmetricAtom>> asymmetricAtoms{};

          std::transform(flattenedNodes.begin(),flattenedNodes.end(), std::inserter(asymmetricAtoms, asymmetricAtoms.begin()),
                             [](std::shared_ptr<SKAtomTreeNode> treeNode) -> std::shared_ptr<SKAsymmetricAtom>
                             {return treeNode->representedObject();});
          for(const std::shared_ptr<SKAsymmetricAtom> &atom : asymmetricAtoms)
          {
            atom->setVisibility(false);
          }

          AtomSelectionNodesAndIndexPaths atomSelection = structure->atomsTreeController()->selectionNodesAndIndexPaths();
          for(const auto &[atom, indexPath] : atomSelection.second)
          {
            atom->representedObject()->setVisibility(true);
          }
          emit rendererReloadData();
        }
      }
    }
  }
}

void AtomTreeView::visibilityInvert()
{
  if(_projectTreeNode)
  {
    if(_projectTreeNode->isEditable())
    {
      if(_iraspaStructure)
      {
        if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
        {
          std::vector<std::shared_ptr<SKAtomTreeNode>> flattenedNodes = structure->atomsTreeController()->flattenedLeafNodes();
          std::vector<std::shared_ptr<SKAsymmetricAtom>> asymmetricAtoms{};

          std::transform(flattenedNodes.begin(),flattenedNodes.end(), std::inserter(asymmetricAtoms, asymmetricAtoms.begin()),
                             [](std::shared_ptr<SKAtomTreeNode> treeNode) -> std::shared_ptr<SKAsymmetricAtom>
                             {return treeNode->representedObject();});
          for(const std::shared_ptr<SKAsymmetricAtom> &atom : asymmetricAtoms)
          {
            atom->toggleVisibility();
          }

          emit rendererReloadData();
        }
      }
    }
  }
}

namespace
{
  void applyRibbonHierarchyVisibility(AtomTreeView *view,
                                      const std::shared_ptr<iRASPAObject> &iraspaStructure,
                                      const std::shared_ptr<ProjectTreeNode> &projectTreeNode,
                                      bool atoms,
                                      bool visible)
  {
    if (!projectTreeNode || !projectTreeNode->isEditable() || !iraspaStructure) return;
    std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(iraspaStructure->object());
    if (!structure) return;

    for (const std::shared_ptr<SKAtomTreeNode> &node : structure->atomsTreeController()->selectedTreeNodes())
    {
      if (!node || !ProteinRibbonSegmentSupport::isRibbonHierarchyGroupNode(node)) continue;
      if (atoms) ProteinRibbonSegmentSupport::setGroupAtomsVisibility(node, visible);
      else ProteinRibbonSegmentSupport::setGroupRibbonVisibility(node, visible);
    }
    emit view->rendererReloadData();
  }
}

void AtomTreeView::visibilityShowAtoms()
{
  applyRibbonHierarchyVisibility(this, _iraspaStructure, _projectTreeNode, true, true);
}

void AtomTreeView::visibilityHideAtoms()
{
  applyRibbonHierarchyVisibility(this, _iraspaStructure, _projectTreeNode, true, false);
}

void AtomTreeView::visibilityShowRibbon()
{
  applyRibbonHierarchyVisibility(this, _iraspaStructure, _projectTreeNode, false, true);
}

void AtomTreeView::visibilityHideRibbon()
{
  applyRibbonHierarchyVisibility(this, _iraspaStructure, _projectTreeNode, false, false);
}

void AtomTreeView::ShowContextMenu(const QPoint &pos)
{
  QModelIndex index = indexAt(pos);

  QMenu contextMenu("Context menu", nullptr);

  bool isEnabled = false;
  bool isSymmetryEnabled = false;
  if(_iraspaStructure)
  {
    if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
    {
      isEnabled = _projectTreeNode->isEditable()  && (model()->rowCount(QModelIndex()) > 0);
      isSymmetryEnabled = isEnabled && structure->hasSymmetry();
    }
  }

  QAction actionAddAtom(tr("Add Atom"), this);
  actionAddAtom.setEnabled(isEnabled);
  connect(&actionAddAtom, &QAction::triggered, this, [=](void) {
     this->addAtom(index);
  });
  contextMenu.addAction(&actionAddAtom);

  QAction actionAddAtomGroup(tr("Add Atom Group"), this);
  actionAddAtomGroup.setEnabled(isEnabled);
  connect(&actionAddAtomGroup, &QAction::triggered, this, [=](void) {
     this->addAtomGroup(index);
  });
  contextMenu.addAction(&actionAddAtomGroup);

  QAction actionFlattenHierarchy(tr("Flatten Hierarchy"), this);
  actionFlattenHierarchy.setEnabled(isEnabled);
  connect(&actionFlattenHierarchy, &QAction::triggered, this, &AtomTreeView::flattenHierachy);
  contextMenu.addAction(&actionFlattenHierarchy);

  QAction actionMakeSuperCell(tr("Make Super-Cell"), this);
  actionMakeSuperCell.setEnabled(isEnabled && isSymmetryEnabled);
  connect(&actionMakeSuperCell, &QAction::triggered, this, &AtomTreeView::makeSuperCell);
  contextMenu.addAction(&actionMakeSuperCell);

  QMenu* subMenuSymmetry = contextMenu.addMenu(tr("Symmetry"));
  QActionGroup* symmetryGroup = new QActionGroup(this);
  QAction actionSymmetryRemove(tr("Remove Symmetry"), this);
  actionSymmetryRemove.setEnabled(isEnabled && isSymmetryEnabled);
  symmetryGroup->addAction(&actionSymmetryRemove);
  subMenuSymmetry->addAction(&actionSymmetryRemove);
  connect(&actionSymmetryRemove, &QAction::triggered, this, &AtomTreeView::removeSymmetry);
  QAction actionSymmetryWrapAtoms(tr("Wrap Atoms to Cell"), this);
  actionSymmetryWrapAtoms.setEnabled(isEnabled && isSymmetryEnabled);
  symmetryGroup->addAction(&actionSymmetryWrapAtoms);
  subMenuSymmetry->addAction(&actionSymmetryWrapAtoms);
  connect(&actionSymmetryWrapAtoms, &QAction::triggered, this, &AtomTreeView::wrapAtoms);
  QAction actionFindNiggli(tr("Find Niggli"), this);
  actionFindNiggli.setEnabled(isEnabled && isSymmetryEnabled);
  symmetryGroup->addAction(&actionFindNiggli);
  subMenuSymmetry->addAction(&actionFindNiggli);
  connect(&actionFindNiggli, &QAction::triggered, this, &AtomTreeView::findNiggli);
  QAction actionFindPrimitive(tr("Find Primitive"), this);
  actionFindPrimitive.setEnabled(isEnabled && isSymmetryEnabled);
  symmetryGroup->addAction(&actionFindPrimitive);
  subMenuSymmetry->addAction(&actionFindPrimitive);
  connect(&actionFindPrimitive, &QAction::triggered, this, &AtomTreeView::findPrimitive);

  QAction actionFindSymmetry(tr("Find and Impose Symmetry"), this);
  actionFindSymmetry.setEnabled(isEnabled && isSymmetryEnabled);
  symmetryGroup->addAction(&actionFindSymmetry);
  subMenuSymmetry->addAction(&actionFindSymmetry);
  connect(&actionFindSymmetry, &QAction::triggered, this, &AtomTreeView::findSymmetry);

  std::vector<std::shared_ptr<SKAtomTreeNode>> selectedAtoms = selectedLeafNodes();
  bool hasColorOverride = std::any_of(selectedAtoms.begin(), selectedAtoms.end(),
                                      [](const std::shared_ptr<SKAtomTreeNode> &node) {return node->representedObject()->colorOverride().has_value();});

  QAction actionSetColor(tr("Set Color of Selected Atoms…"), this);
  actionSetColor.setEnabled(isEnabled && !selectedAtoms.empty());
  connect(&actionSetColor, &QAction::triggered, this, &AtomTreeView::setColorOfSelectedAtoms);
  contextMenu.addAction(&actionSetColor);

  QAction actionResetColor(tr("Reset to Scheme Color"), this);
  actionResetColor.setEnabled(isEnabled && hasColorOverride);
  connect(&actionResetColor, &QAction::triggered, this, &AtomTreeView::resetColorOfSelectedAtoms);
  contextMenu.addAction(&actionResetColor);

  QMenu* subMenuSelection = contextMenu.addMenu(tr("Selection"));
  QActionGroup* selectionGroup = new QActionGroup(this);
  QAction actionSelectionInvert(tr("Invert"), this);
  actionSelectionInvert.setEnabled(isEnabled);
  selectionGroup->addAction(&actionSelectionInvert);
  subMenuSelection->addAction(&actionSelectionInvert);
  connect(&actionSelectionInvert, &QAction::triggered, this, &AtomTreeView::invertSelection);
  QAction actionCopyToNewMovie(tr("CopyToNewMovie"), this);
  actionCopyToNewMovie.setEnabled(isEnabled);
  selectionGroup->addAction(&actionCopyToNewMovie);
  subMenuSelection->addAction(&actionCopyToNewMovie);
  connect(&actionCopyToNewMovie, &QAction::triggered, this, &AtomTreeView::copyToNewMovie);
  QAction actionMoveToNewMovie(tr("MoveToNewMovie"), this);
  actionMoveToNewMovie.setEnabled(isEnabled);
  selectionGroup->addAction(&actionMoveToNewMovie);
  subMenuSelection->addAction(&actionMoveToNewMovie);
  connect(&actionMoveToNewMovie, &QAction::triggered, this, &AtomTreeView::moveToNewMovie);

  QMenu* subMenuVisibility = contextMenu.addMenu(tr("Visibility"));
  QActionGroup* visibilityGroup = new QActionGroup(this);
  QAction actionVisibilityMatchSelection(tr("Match Selection"), this);
  actionVisibilityMatchSelection.setEnabled(isEnabled);
  visibilityGroup->addAction(&actionVisibilityMatchSelection);
  subMenuVisibility->addAction(&actionVisibilityMatchSelection);
  connect(&actionVisibilityMatchSelection, &QAction::triggered, this, &AtomTreeView::visibilityMatchSelection);
  QAction actionVisibilityInvert(tr("Invert"), this);
  actionVisibilityInvert.setEnabled(isEnabled);
  visibilityGroup->addAction(&actionVisibilityInvert);
  subMenuVisibility->addAction(&actionVisibilityInvert);
  connect(&actionVisibilityInvert, &QAction::triggered, this, &AtomTreeView::visibilityInvert);
  subMenuVisibility->addSeparator();
  QAction actionVisibilityShowAtoms(tr("Show Atoms"), this);
  actionVisibilityShowAtoms.setEnabled(isEnabled);
  subMenuVisibility->addAction(&actionVisibilityShowAtoms);
  connect(&actionVisibilityShowAtoms, &QAction::triggered, this, &AtomTreeView::visibilityShowAtoms);
  QAction actionVisibilityHideAtoms(tr("Hide Atoms"), this);
  actionVisibilityHideAtoms.setEnabled(isEnabled);
  subMenuVisibility->addAction(&actionVisibilityHideAtoms);
  connect(&actionVisibilityHideAtoms, &QAction::triggered, this, &AtomTreeView::visibilityHideAtoms);
  QAction actionVisibilityShowRibbon(tr("Show Ribbon"), this);
  actionVisibilityShowRibbon.setEnabled(isEnabled);
  subMenuVisibility->addAction(&actionVisibilityShowRibbon);
  connect(&actionVisibilityShowRibbon, &QAction::triggered, this, &AtomTreeView::visibilityShowRibbon);
  QAction actionVisibilityHideRibbon(tr("Hide Ribbon"), this);
  actionVisibilityHideRibbon.setEnabled(isEnabled);
  subMenuVisibility->addAction(&actionVisibilityHideRibbon);
  connect(&actionVisibilityHideRibbon, &QAction::triggered, this, &AtomTreeView::visibilityHideRibbon);

  QMenu* subMenuScrollTo = contextMenu.addMenu(tr("Scroll To"));
  QActionGroup* scrollToGroup = new QActionGroup(this);
  QAction actionScrollToTop(tr("Top"), this);
  actionScrollToTop.setEnabled(isEnabled);
  scrollToGroup->addAction(&actionScrollToTop);
  subMenuScrollTo->addAction(&actionScrollToTop);
  connect(&actionScrollToTop, &QAction::triggered, this, &AtomTreeView::scrollToTop);
  QAction actionScrollToBottom(tr("Bottom"), this);
  actionScrollToBottom.setEnabled(isEnabled);
  scrollToGroup->addAction(&actionScrollToBottom);
  subMenuScrollTo->addAction(&actionScrollToBottom);
  connect(&actionScrollToBottom, &QAction::triggered, this, &AtomTreeView::scrollToBottom);
  QAction actionScrollToFirstSelected(tr("First Selected"), this);
  actionScrollToFirstSelected.setEnabled(isEnabled);
  scrollToGroup->addAction(&actionScrollToFirstSelected);
  subMenuScrollTo->addAction(&actionScrollToFirstSelected);
  connect(&actionScrollToFirstSelected, &QAction::triggered, this, &AtomTreeView::scrollToFirstSelected);
  QAction actionScrollToLastSelected(tr("Last Selected"), this);
  actionScrollToLastSelected.setEnabled(isEnabled);
  scrollToGroup->addAction(&actionScrollToLastSelected);
  subMenuScrollTo->addAction(&actionScrollToLastSelected);
  connect(&actionScrollToLastSelected, &QAction::triggered, this, &AtomTreeView::scrollToLastSelected);


  QMenu* subMenuExport = contextMenu.addMenu(tr("Export To"));
  QActionGroup* exportToGroup = new QActionGroup(this);
  QAction actionExportToPDB(tr("PDB"), this);
  actionExportToPDB.setEnabled(isEnabled);
  exportToGroup->addAction(&actionExportToPDB);
  subMenuExport->addAction(&actionExportToPDB);
  connect(&actionExportToPDB, &QAction::triggered, this, &AtomTreeView::exportToPDB);
  QAction actionExportToMMCIF(tr("mmCIF"), this);
  actionExportToMMCIF.setEnabled(isEnabled);
  exportToGroup->addAction(&actionExportToMMCIF);
  subMenuExport->addAction(&actionExportToMMCIF);
  connect(&actionExportToMMCIF, &QAction::triggered, this, &AtomTreeView::exportToMMCIF);
  QAction actionExportToCIF(tr("CIF"), this);
  actionExportToCIF.setEnabled(isEnabled);
  exportToGroup->addAction(&actionExportToCIF);
  subMenuExport->addAction(&actionExportToCIF);
  connect(&actionExportToCIF, &QAction::triggered, this, &AtomTreeView::exportToCIF);
  QAction actionExportToXYZ(tr("XYZ"), this);
  actionExportToXYZ.setEnabled(isEnabled);
  exportToGroup->addAction(&actionExportToXYZ);
  subMenuExport->addAction(&actionExportToXYZ);
  connect(&actionExportToXYZ, &QAction::triggered, this, &AtomTreeView::exportToXYZ);
  QAction actionExportToPOSCAR(tr("VASP POSCAR"), this);
  actionExportToPOSCAR.setEnabled(isEnabled);
  exportToGroup->addAction(&actionExportToPOSCAR);
  subMenuExport->addAction(&actionExportToPOSCAR);
  connect(&actionExportToPOSCAR, &QAction::triggered, this, &AtomTreeView::exportToPOSCAR);

  contextMenu.exec(viewport()->mapToGlobal(pos));
}

std::vector<std::shared_ptr<SKAtomTreeNode>> AtomTreeView::selectedLeafNodes()
{
  std::vector<std::shared_ptr<SKAtomTreeNode>> nodes{};
  if(!_iraspaStructure) return nodes;
  std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object());
  if(!structure) return nodes;

  std::set<std::shared_ptr<SKAtomTreeNode>> selectedNodes{};
  for(const std::shared_ptr<SKAtomTreeNode> &node : structure->atomsTreeController()->selectedTreeNodes())
  {
    if(node->isGroup())
    {
      std::vector<std::shared_ptr<SKAtomTreeNode>> leafNodes = node->flattenedLeafNodes();
      selectedNodes.insert(leafNodes.begin(), leafNodes.end());
    }
    else
    {
      selectedNodes.insert(node);
    }
  }

  // keep the order of the tree, so that the first atom is the top-most selected atom
  for(const std::shared_ptr<SKAtomTreeNode> &node : structure->atomsTreeController()->flattenedLeafNodes())
  {
    if(selectedNodes.find(node) != selectedNodes.end() && node->representedObject())
    {
      nodes.push_back(node);
    }
  }
  return nodes;
}

void AtomTreeView::changeColorOfAtoms(std::vector<std::shared_ptr<SKAtomTreeNode>> atomTreeNodes)
{
  if(_projectTreeNode && _projectTreeNode->isEditable())
  {
    if(std::shared_ptr<iRASPAProject> iRASPAProject = _projectTreeNode->representedObject())
    {
      if(atomTreeNodes.empty()) return;

      QColor color = QColorDialog::getColor(atomTreeNodes.front()->representedObject()->color(), this, tr("Set Color of Selected Atoms"));
      if(color.isValid())
      {
        AtomTreeViewChangeColorOverrideCommand *changeColorCommand = new AtomTreeViewChangeColorOverrideCommand(_mainWindow, _atomModel.get(), _iraspaStructure,
                                                                                                                atomTreeNodes, color, nullptr);
        iRASPAProject->undoManager().push(changeColorCommand);
      }
    }
  }
}

void AtomTreeView::setColorOfSelectedAtoms()
{
  changeColorOfAtoms(selectedLeafNodes());
}

void AtomTreeView::resetColorOfSelectedAtoms()
{
  if(_projectTreeNode && _projectTreeNode->isEditable())
  {
    if(std::shared_ptr<iRASPAProject> iRASPAProject = _projectTreeNode->representedObject())
    {
      std::vector<std::shared_ptr<SKAtomTreeNode>> nodes = selectedLeafNodes();
      nodes.erase(std::remove_if(nodes.begin(), nodes.end(),
                                 [](const std::shared_ptr<SKAtomTreeNode> &node) {return !node->representedObject()->colorOverride().has_value();}), nodes.end());
      if(nodes.empty()) return;

      AtomTreeViewChangeColorOverrideCommand *changeColorCommand = new AtomTreeViewChangeColorOverrideCommand(_mainWindow, _atomModel.get(), _iraspaStructure,
                                                                                                              nodes, std::nullopt, nullptr);
      iRASPAProject->undoManager().push(changeColorCommand);
    }
  }
}

void AtomTreeView::reloadAtomColors()
{
  viewport()->update();
}

bool AtomTreeView::isOnColorDot(QPoint position, QModelIndex &index)
{
  index = indexAt(position);
  if(!index.isValid() || index.column() != 0) return false;
  if(!AtomTreeViewRibbonVisibilityStyledItemDelegate::showsColorDot(index)) return false;

  QStyleOptionViewItem option;
  #if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    initViewItemOption(&option);
  #else
    option = viewOptions();
  #endif
  option.rect = visualRect(index);
  return ribbonVisibilityDelegate->colorDotRect(option, index).contains(position);
}

void AtomTreeView::removeSymmetry()
{
  if(_projectTreeNode)
  {
    if(_projectTreeNode->isEditable())
    {
      if(std::shared_ptr<iRASPAProject> iRASPAProject = _projectTreeNode->representedObject())
      {
        if(std::shared_ptr<Project> project = iRASPAProject->project())
        {
          if (std::shared_ptr<ProjectStructure> projectStructure = std::dynamic_pointer_cast<ProjectStructure>(project))
          {
            if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
            {
              AtomSelectionIndexPaths atomSelection = structure->atomsTreeController()->selectionIndexPaths();
              BondSelectionNodesAndIndexSet bondSelection = structure->bondSetController()->selectionNodesAndIndexSet();
              AtomTreeViewRemoveSymmetryCommand *removeSymmetryCommand = new AtomTreeViewRemoveSymmetryCommand(_mainWindow, _atomModel.get(), _iraspaStructure, nullptr);
              iRASPAProject->undoManager().push(removeSymmetryCommand);
            }
          }
        }
      }
    }
  }
}

void AtomTreeView::wrapAtoms()
{
  if(_projectTreeNode)
  {
    if(_projectTreeNode->isEditable())
    {
      if(std::shared_ptr<iRASPAProject> iRASPAProject = _projectTreeNode->representedObject())
      {
        if(std::shared_ptr<Project> project = iRASPAProject->project())
        {
          if (std::shared_ptr<ProjectStructure> projectStructure = std::dynamic_pointer_cast<ProjectStructure>(project))
          {
            if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
            {
              AtomSelectionIndexPaths atomSelection = structure->atomsTreeController()->selectionIndexPaths();
              BondSelectionNodesAndIndexSet bondSelection = structure->bondSetController()->selectionNodesAndIndexSet();
              AtomTreeViewWrapAtomsToCellCommand *wrapAtomsToCellCommand = new AtomTreeViewWrapAtomsToCellCommand(_mainWindow, _atomModel.get(), _iraspaStructure, nullptr);
              iRASPAProject->undoManager().push(wrapAtomsToCellCommand);
            }
          }
        }
      }
    }
  }
}

void AtomTreeView::findNiggli()
{
  if(_projectTreeNode)
  {
    if(_projectTreeNode->isEditable())
    {
      if(std::shared_ptr<iRASPAProject> iRASPAProject = _projectTreeNode->representedObject())
      {
        if(std::shared_ptr<Project> project = iRASPAProject->project())
        {
          if (std::shared_ptr<ProjectStructure> projectStructure = std::dynamic_pointer_cast<ProjectStructure>(project))
          {
            if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
            {
              AtomSelectionIndexPaths atomSelection = structure->atomsTreeController()->selectionIndexPaths();
              BondSelectionNodesAndIndexSet bondSelection = structure->bondSetController()->selectionNodesAndIndexSet();
              AtomTreeViewFindNiggliCommand *findNiggliCommand = new AtomTreeViewFindNiggliCommand(_mainWindow,
                                                                                      _iraspaStructure, atomSelection, bondSelection, nullptr);
              iRASPAProject->undoManager().push(findNiggliCommand);
            }
          }
        }
      }
    }
  }
}


void AtomTreeView::findPrimitive()
{
  if(_projectTreeNode)
  {
    if(_projectTreeNode->isEditable())
    {
      if(std::shared_ptr<iRASPAProject> iRASPAProject = _projectTreeNode->representedObject())
      {
        if(std::shared_ptr<Project> project = iRASPAProject->project())
        {
          if (std::shared_ptr<ProjectStructure> projectStructure = std::dynamic_pointer_cast<ProjectStructure>(project))
          {
            if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
            {
              AtomSelectionIndexPaths atomSelection = structure->atomsTreeController()->selectionIndexPaths();
              BondSelectionNodesAndIndexSet bondSelection = structure->bondSetController()->selectionNodesAndIndexSet();
              AtomTreeViewFindPrimitiveCommand *findSymmetryCommand = new AtomTreeViewFindPrimitiveCommand(_mainWindow,
                                                                                      _iraspaStructure, atomSelection, bondSelection, nullptr);
              iRASPAProject->undoManager().push(findSymmetryCommand);
            }
          }
        }
      }
    }
  }
}

void AtomTreeView::findSymmetry()
{
  if(_projectTreeNode)
  {
    if(_projectTreeNode->isEditable())
    {
      if(std::shared_ptr<iRASPAProject> iRASPAProject = _projectTreeNode->representedObject())
      {
        if(std::shared_ptr<Project> project = iRASPAProject->project())
        {
          if (std::shared_ptr<ProjectStructure> projectStructure = std::dynamic_pointer_cast<ProjectStructure>(project))
          {
            if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
            {
              AtomSelectionIndexPaths atomSelection = structure->atomsTreeController()->selectionIndexPaths();
              BondSelectionNodesAndIndexSet bondSelection = structure->bondSetController()->selectionNodesAndIndexSet();
              AtomTreeViewFindSymmetryCommand *findSymmetryCommand = new AtomTreeViewFindSymmetryCommand(_mainWindow,
                                                                                      _iraspaStructure, atomSelection, bondSelection, nullptr);
              iRASPAProject->undoManager().push(findSymmetryCommand);
            }
          }
        }
      }
    }
  }
}

void AtomTreeView::exportToPDB() const
{
  if(_iraspaStructure)
  {
    SKSpaceGroup spaceGroup = SKSpaceGroup(1);

    if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
    {
      QString displayName = structure->displayName();
      std::vector<std::shared_ptr<SKAsymmetricAtom>> atoms = structure->asymmetricAtomsCopiedAndTransformedToCartesianPositions();
      if(std::shared_ptr<SpaceGroupViewer> spaceGroupViewer = std::dynamic_pointer_cast<SpaceGroupViewer>(_iraspaStructure->object()))
      {
        spaceGroup = spaceGroupViewer->spaceGroup();
      }
      std::optional<std::pair<std::shared_ptr<SKCell>, double3>> cellData = structure->cellForCartesianPositions();
      std::shared_ptr<SKCell> cell = cellData.has_value() ? cellData->first : nullptr;
      double3 origin = cellData.has_value() ? cellData->second : double3(0.0,0.0,0.0);

      SKPDBWriter writer = SKPDBWriter(displayName, spaceGroup, cell, origin, atoms);

      SavePDBFormatDialog dialog(nullptr);

      if(dialog.exec() == QDialog::Accepted)
      {
        QList<QUrl> fileURLs = dialog.selectedUrls();
        if(fileURLs.isEmpty())
        {
          return;
        }
        else
        {
          QFile qFile(fileURLs.first().toLocalFile());
          if (qFile.open(QIODevice::WriteOnly))
          {
            QTextStream out(&qFile);
            out << writer.string();
            qFile.close();
          }
        }
      }
    }
  }
}

void AtomTreeView::exportToMMCIF() const
{
  if(_iraspaStructure)
  {
    SKSpaceGroup spaceGroup = SKSpaceGroup(1);
    if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
    {
      QString displayName = structure->displayName();
      std::vector<std::shared_ptr<SKAsymmetricAtom>> atoms = structure->asymmetricAtomsCopiedAndTransformedToCartesianPositions();

      if(std::shared_ptr<SpaceGroupViewer> spaceGroupViewer = std::dynamic_pointer_cast<SpaceGroupViewer>(_iraspaStructure->object()))
      {
        spaceGroup = spaceGroupViewer->spaceGroup();
      }
      std::optional<std::pair<std::shared_ptr<SKCell>, double3>> cellData = structure->cellForCartesianPositions();
      std::shared_ptr<SKCell> cell = cellData.has_value() ? cellData->first : nullptr;
      double3 origin = cellData.has_value() ? cellData->second : double3(0.0,0.0,0.0);

      const bool withProteinInfo =
        std::dynamic_pointer_cast<Protein>(_iraspaStructure->object()) != nullptr
        || std::dynamic_pointer_cast<ProteinCrystal>(_iraspaStructure->object()) != nullptr
        || std::dynamic_pointer_cast<DNA>(_iraspaStructure->object()) != nullptr
        || std::dynamic_pointer_cast<DNACrystal>(_iraspaStructure->object()) != nullptr;
      SKmmCIFWriter writer = SKmmCIFWriter(displayName, spaceGroup, cell, origin, atoms, withProteinInfo);

      SaveMMCIFFormatDialog dialog(nullptr);

      if(dialog.exec() == QDialog::Accepted)
      {
        QList<QUrl> fileURLs = dialog.selectedUrls();
        if(fileURLs.isEmpty())
        {
          return;
        }
        else
        {
          QFile qFile(fileURLs.first().toLocalFile());
          if (qFile.open(QIODevice::WriteOnly))
          {
            QTextStream out(&qFile);
            out << writer.string();
            qFile.close();
          }
        }
      }
    }
  }
}

void AtomTreeView::exportToCIF() const
{
  if(_iraspaStructure)
  {
    SKSpaceGroup spaceGroup = SKSpaceGroup(1);
    if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
    {
      QString displayName = structure->displayName();
      std::vector<std::shared_ptr<SKAsymmetricAtom>> atoms = structure->asymmetricAtomsCopiedAndTransformedToFractionalPositions();
      if(std::shared_ptr<SpaceGroupViewer> spaceGroupViewer = std::dynamic_pointer_cast<SpaceGroupViewer>(_iraspaStructure->object()))
      {
        spaceGroup = spaceGroupViewer->spaceGroup();
      }
      std::optional<std::pair<std::shared_ptr<SKCell>, double3>> cell = structure->cellForFractionalPositions();

      SKCIFWriter writer = SKCIFWriter(displayName, spaceGroup, cell->first, cell->second, atoms);

      SaveCIFFormatDialog dialog(nullptr);

      if(dialog.exec() == QDialog::Accepted)
      {
        QList<QUrl> fileURLs = dialog.selectedUrls();
        if(fileURLs.isEmpty())
        {
          return;
        }
        else
        {
          QFile qFile(fileURLs.first().toLocalFile());
          if (qFile.open(QIODevice::WriteOnly))
          {
            QTextStream out(&qFile);
            out << writer.string();
            qFile.close();
          }
        }
      }
    }
  }
}

void AtomTreeView::exportToXYZ() const
{
  if(_iraspaStructure)
  {
    SKSpaceGroup spaceGroup = SKSpaceGroup(1);
    if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
    {
      QString displayName = structure->displayName();
      std::vector<std::shared_ptr<SKAsymmetricAtom>> atoms = structure->atomsCopiedAndTransformedToCartesianPositions();
      if(std::shared_ptr<SpaceGroupViewer> spaceGroupViewer = std::dynamic_pointer_cast<SpaceGroupViewer>(_iraspaStructure->object()))
      {
        spaceGroup = spaceGroupViewer->spaceGroup();
      }
      std::optional<std::pair<std::shared_ptr<SKCell>, double3>> cellData = structure->cellForCartesianPositions();
      std::shared_ptr<SKCell> cell = cellData.has_value() ? cellData->first : nullptr;
      double3 origin = cellData.has_value() ? cellData->second : double3(0.0,0.0,0.0);

      SKXYZWriter writer = SKXYZWriter(displayName, spaceGroup, cell, origin, atoms);

      SaveXYZFormatDialog dialog(nullptr);

      if(dialog.exec() == QDialog::Accepted)
      {
        QList<QUrl> fileURLs = dialog.selectedUrls();
        if(fileURLs.isEmpty())
        {
          return;
        }
        else
        {
          QFile qFile(fileURLs.first().toLocalFile());
          if (qFile.open(QIODevice::WriteOnly))
          {
            QTextStream out(&qFile);
            out << writer.string();
            qFile.close();
          }
        }
      }
    }
  }
}

void AtomTreeView::exportToPOSCAR() const
{
  if(_iraspaStructure)
  {
    SKSpaceGroup spaceGroup = SKSpaceGroup(1);
    if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
    {
     QString displayName = structure->displayName();
     std::vector<std::shared_ptr<SKAsymmetricAtom>> atoms = structure->atomsCopiedAndTransformedToFractionalPositions();

     if(std::shared_ptr<SpaceGroupViewer> spaceGroupViewer = std::dynamic_pointer_cast<SpaceGroupViewer>(_iraspaStructure->object()))
     {
       spaceGroup = spaceGroupViewer->spaceGroup();
     }
     std::optional<std::pair<std::shared_ptr<SKCell>, double3>> cell = structure->cellForFractionalPositions();

     SKPOSCARWriter writer = SKPOSCARWriter(displayName, spaceGroup, cell->first, cell->second, atoms);

     SavePOSCARFormatDialog dialog(nullptr);

     if(dialog.exec() == QDialog::Accepted)
     {
       QList<QUrl> fileURLs = dialog.selectedUrls();
       if(fileURLs.isEmpty())
       {
         return;
       }
       else
       {
         QFile qFile(fileURLs.first().toLocalFile());
         if (qFile.open(QIODevice::WriteOnly))
         {
           QTextStream out(&qFile);
           out << writer.string();
           qFile.close();
         }
       }
      }
    }
  }
}

void AtomTreeView::updateNetChargeLineEdit()
{
  if(_iraspaStructure)
  {
    if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_iraspaStructure->object()))
    {
      double netCharge = structure->atomsTreeController()->netCharge();
      _netChargeLineEdit->setText(QString::number(netCharge));
    }
  }
}


