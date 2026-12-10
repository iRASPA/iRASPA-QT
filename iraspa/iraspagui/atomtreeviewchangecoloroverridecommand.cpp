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


#include "atomtreeviewchangecoloroverridecommand.h"

AtomTreeViewChangeColorOverrideCommand::AtomTreeViewChangeColorOverrideCommand(MainWindow *mainWindow, AtomTreeViewModel *model, std::shared_ptr<iRASPAObject> iraspaStructure,
                                                                               std::vector<std::shared_ptr<SKAtomTreeNode>> atomTreeNodes, std::optional<QColor> newValue,
                                                                               QUndoCommand *undoParent):
  QUndoCommand(undoParent),
  _mainWindow(mainWindow),
  _model(model),
  _iraspaStructure(iraspaStructure),
  _object(iraspaStructure->object()),
  _atomTreeNodes(atomTreeNodes),
  _newValue(newValue),
  _oldValues()
{
  setText(newValue ? QString("Set atom color") : QString("Reset atom color"));
  _oldValues.reserve(_atomTreeNodes.size());
  for(const std::shared_ptr<SKAtomTreeNode> &node : _atomTreeNodes)
  {
    _oldValues.push_back(node->representedObject()->colorOverride());
  }
}

void AtomTreeViewChangeColorOverrideCommand::redo()
{
  for(const std::shared_ptr<SKAtomTreeNode> &node : _atomTreeNodes)
  {
    node->representedObject()->setColorOverride(_newValue);
  }
  reapplyColors();
}

void AtomTreeViewChangeColorOverrideCommand::undo()
{
  for(size_t i = 0; i < _atomTreeNodes.size(); i++)
  {
    _atomTreeNodes[i]->representedObject()->setColorOverride(_oldValues[i]);
  }
  reapplyColors();
}

void AtomTreeViewChangeColorOverrideCommand::reapplyColors()
{
  if(std::shared_ptr<Structure> structure = std::dynamic_pointer_cast<Structure>(_object))
  {
    if(_mainWindow)
    {
      const SKColorSet *colorSet = _mainWindow->colorSets()[structure->atomColorSchemeIdentifier()];
      for(const std::shared_ptr<SKAtomTreeNode> &node : _atomTreeNodes)
      {
        std::shared_ptr<SKAsymmetricAtom> atom = node->representedObject();
        atom->setColor(Structure::resolvedAtomColor(atom, colorSet, structure->colorSchemeOrder()));
      }

      // repaint the color dots in the name column
      if(_model && _model->isActive(_iraspaStructure))
      {
        for(const std::shared_ptr<SKAtomTreeNode> &node : _atomTreeNodes)
        {
          QModelIndex index = _model->indexForNode(node.get(), 0);
          if(index.isValid())
          {
            emit _model->dataChanged(index, index, {AtomTreeViewModel::AtomColorRole, AtomTreeViewModel::HasColorOverrideRole});
          }
        }
      }

      emit _mainWindow->rendererReloadData();

      _mainWindow->documentWasModified();
    }
  }
}
