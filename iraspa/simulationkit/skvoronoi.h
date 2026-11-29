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

#include <cstddef>
#include <vector>
#include <utility>
#include <mathkit.h>

// Metric-aware Voronoi construction with a native fractional-coordinate interface.
//
// The Voronoi tessellation of a periodic system is not invariant under the anisotropic
// scaling that maps a unit cell onto the fractional unit cube, so fractional positions
// cannot simply be tessellated in the unit cube. This class takes positions in fractional
// coordinates together with the unit-cell matrix h (lattice vectors as columns), bins and
// searches neighbors in fractional space, and accounts for the cell geometry exactly:
// candidate separations are mapped through h, so every bisector plane is the true
// Cartesian one (equivalent to cutting in fractional space with the metric tensor
// M = h^Th, but cheaper). Results are reported in both fractional and Cartesian form.
//
// The construction is standalone and works for arbitrary (orthorhombic or triclinic)
// periodic cells with det(h) != 0.

// A single face of a Voronoi cell; the face is the metric perpendicular bisector between
// the cell's site and the periodic image `neighborImage` of site `neighborIndex`.
struct SKVoronoiFace
{
  std::size_t neighborIndex;
  int3 neighborImage;
  double neighborDistance;  // Cartesian distance between the two sites [A]
  std::vector<std::size_t> vertexIndices;  // ordered right-handed around the outward normal
  double area;              // Cartesian face area [A^2]
  double3 normalCartesian;  // outward unit normal in Cartesian space
};

// A Voronoi cell; vertex positions are stored relative to the site position, both in
// fractional coordinates and mapped to Cartesian coordinates.
struct SKVoronoiCell
{
  std::size_t siteIndex;
  double3 sitePositionFractional;
  std::vector<double3> verticesFractional;  // relative to the site, fractional
  std::vector<double3> verticesCartesian;   // relative to the site, Cartesian [A]
  std::vector<SKVoronoiFace> faces;
  double volume;             // Cartesian volume [A^3]
  double3 centroidCartesian; // relative to the site, Cartesian [A]
};

class SKVoronoi
{
 public:
  // When `radii` is empty the construction is the ordinary (unweighted) Voronoi diagram.
  // When per-site radii are given, the radical (power) diagram is built instead: the plane
  // between sites i and j is offset towards the smaller atom by 1/2(r_i^2 - r_j^2)/|d|, which is
  // the tessellation used by zeo++/voro++ for radii-dependent pore analysis.
  SKVoronoi(const double3x3 &unitCell, const std::vector<double3> &fractionalPositions,
            const std::vector<double> &radii = {});

  SKVoronoiCell computeCell(std::size_t siteIndex) const;
  std::vector<SKVoronoiCell> computeAllCells() const;

  const double3x3 &unitCell() const { return _unitCell; }
  const double3x3 &metricTensor() const { return _metricTensor; }
  double cellVolume() const { return _cellVolume; }
  const std::vector<double3> &positions() const { return _positions; }

  // The earlier interface of this class, taking Cartesian positions with their radii and the lattice vectors, and
  // returning the cells and the network of their corners and edges. It is what SKApolloniusDiagram::computeNetwork
  // falls back on for a structure that is not periodic, which the construction above does not take.
  enum class VoronoiType
  {
    Standard,
    Radical
  };

  struct VoronoiFace
  {
    std::vector<std::size_t> vertexIndices;
    std::size_t neighborAtomIndex{0};
    int3 periodicShift{0, 0, 0};
    double3 normal;
  };

  struct VoronoiCell
  {
    std::vector<double3> vertices;
    std::vector<VoronoiFace> faces;
    double volume{0.0};
  };

  struct VoronoiEdge
  {
    std::size_t startVertex{0};
    std::size_t endVertex{0};
    int3 periodicShift{0, 0, 0};
    double maxFreeSphereRadius{0.0};
  };

  struct VoronoiNode
  {
    double3 cartesianPosition;
    double3 fractionalPosition;
    double maxFreeSphereRadius{0.0};
  };

  struct VoronoiNetwork
  {
    std::vector<VoronoiNode> nodes;
    std::vector<VoronoiEdge> edges;
    std::vector<VoronoiCell> cells;
  };

  static VoronoiCell computeCell(std::size_t atomIndex,
                                 const std::vector<std::pair<double3, double>> &atoms,
                                 const double3x3 &latticeVectors,
                                 bool isPeriodic = true,
                                 VoronoiType type = VoronoiType::Standard,
                                 double boundingBoxPadding = 10.0);

  static std::vector<VoronoiCell> computeAllCells(const std::vector<std::pair<double3, double>> &atoms,
                                                  const double3x3 &latticeVectors,
                                                  bool isPeriodic = true,
                                                  VoronoiType type = VoronoiType::Standard,
                                                  double boundingBoxPadding = 10.0);

  static VoronoiNetwork computeNetwork(const std::vector<std::pair<double3, double>> &atoms,
                                       const double3x3 &latticeVectors,
                                       bool isPeriodic = true,
                                       VoronoiType type = VoronoiType::Radical,
                                       double boundingBoxPadding = 10.0);

 private:
  double3x3 _unitCell;
  double3x3 _inverseUnitCell;
  double3x3 _metricTensor;  // M = h^Th
  double _cellVolume;
  double3 _perpendicularWidths;
  std::vector<double3> _positions;           // fractional, wrapped into [0,1)
  std::vector<double3> _cartesianPositions;  // h.s for the wrapped fractional positions [A]
  std::vector<double> _radiiSquared;         // per-site r_i^2 (all zero for the unweighted case)
  double _maximumRadiusSquared{0.0};         // max r_i^2, used to bound the weighted plane search

  // Cell list over the fractional unit cube; bin shells are walked outward with
  // metric-tensor distance bounds, enumerating periodic images on the fly.
  int3 _gridSize;
  std::vector<std::vector<std::size_t>> _bins;
  double _minimumBinWidth;    // smallest Cartesian perpendicular width of a bin [A]
  double _initialHalfWidth;   // Cartesian half-width of the initial bounding cube [A]
};
