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

#pragma once

#include <QStyledItemDelegate>
#include <QAbstractItemView>
#include <QHelpEvent>
#include <QModelIndex>
#include <QRect>

class QtSegmentControl;

/// Draws an Atoms/Ribbon segmented control (matching Cocoa's NSSegmentedControl with trackingMode
/// selectAny) for ribbon-hierarchy group rows. All other rows keep the single visibility check.
/// Atom rows show a dot with the atom color in front of the name.
class AtomTreeViewRibbonVisibilityStyledItemDelegate: public QStyledItemDelegate
{
  Q_OBJECT

public:
  AtomTreeViewRibbonVisibilityStyledItemDelegate(QWidget* parent);

  void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override final;
  QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override final;
  bool editorEvent(QEvent *event, QAbstractItemModel *model, const QStyleOptionViewItem &option, const QModelIndex &index) override final;
  bool helpEvent(QHelpEvent *event, QAbstractItemView *view, const QStyleOptionViewItem &option, const QModelIndex &index) override final;

  static bool showsColorDot(const QModelIndex &index);
  QRect colorDotRect(const QStyleOptionViewItem &option, const QModelIndex &index) const;

protected:
  void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override;

private:
  static bool showsDualVisibility(const QModelIndex &index);
  static int visibilityRole(int segment);
  QRect segmentControlRect(const QStyleOptionViewItem &option) const;
  void syncSegmentControl(const QModelIndex &index, const QStyleOptionViewItem &option) const;
  void paintColorDot(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const;

  mutable QtSegmentControl *_segmentControl;
};
