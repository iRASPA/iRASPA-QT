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

#include <array>
#include <stdexcept>
#include <string>
#include <vector>
#include "skspacegroupsetting.h"

struct SKSpaceGroupDataBase
{
  SKSpaceGroupDataBase();

  static const std::array<SKSpaceGroupSetting, 531> spaceGroupData;

  /// The setting of a Hall number, checked: a number past the table (a structure given one by hand) is refused
  /// instead of read past the end of it.
  static const SKSpaceGroupSetting& setting(std::size_t hallNumber)
  {
    if (hallNumber >= spaceGroupData.size())
    {
      throw std::out_of_range("space-group Hall number " + std::to_string(hallNumber) + " is not in 0.." + std::to_string(spaceGroupData.size() - 1));
    }
    return spaceGroupData[hallNumber];
  }
  static const std::vector<std::vector<int>> spaceGroupHallData;
};
