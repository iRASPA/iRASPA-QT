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

#include "skcomputewellsurface.h"
#include "skcomputeisosurface.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <unordered_map>

namespace
{
constexpr double overlapEnergy = 10000000.0;
constexpr double blockedEnergyPerAngstrom = 1000.0;
constexpr double twoToOneSixth = 1.122462048309373;

double smoothstep(double edge0, double edge1, double x)
{
  if (edge1 <= edge0) return x >= edge1 ? 1.0 : 0.0;
  double t = std::clamp((x - edge0) / (edge1 - edge0), 0.0, 1.0);
  return t * t * (3.0 - 2.0 * t);
}

// The unit cell the blocking pockets repeat with, taken from the replica cell the atoms are summed in.
struct PocketCell
{
  double3x3 cell;
  bool skewed{false};

  PocketCell(const double3x3 &replicaCell, const double3 &replicaCorrection)
      : cell(replicaCorrection.x * replicaCell[0], replicaCorrection.y * replicaCell[1], replicaCorrection.z * replicaCell[2])
  {
    double ab = double3::dot(cell[0], cell[1]);
    double ac = double3::dot(cell[0], cell[2]);
    double bc = double3::dot(cell[1], cell[2]);
    double scale = std::max({double3::dot(cell[0], cell[0]), double3::dot(cell[1], cell[1]), double3::dot(cell[2], cell[2])});
    skewed = std::max({std::abs(ab), std::abs(ac), std::abs(bc)}) > 1.0e-12 * scale;
  }

  // The nearest periodic copy in Cartesian terms. Rounding the fractional difference gives the image nearest
  // in fractions, which in a skewed cell is not always the one nearest in Angstrom: there the neighbouring
  // images are looked at as well (raspa3: blockingSphereDistance takes the shortest image of the cell).
  double3 nearestImage(double3 df) const
  {
    df.x -= std::rint(df.x);
    df.y -= std::rint(df.y);
    df.z -= std::rint(df.z);
    double3 best = cell * df;
    if (!skewed) return best;
    double bestSquared = double3::dot(best, best);
    for (int i = -1; i <= 1; ++i)
    {
      for (int j = -1; j <= 1; ++j)
      {
        for (int k = -1; k <= 1; ++k)
        {
          if (i == 0 && j == 0 && k == 0) continue;
          double3 candidate = cell * (df + double3(double(i), double(j), double(k)));
          double candidateSquared = double3::dot(candidate, candidate);
          if (candidateSquared < bestSquared)
          {
            bestSquared = candidateSquared;
            best = candidate;
          }
        }
      }
    }
    return best;
  }
};

// The signed distance from a point (in fractions of the replica cell) to the nearest blocking sphere surface,
// negative inside one. A pocket repeats with the unit cell, not with the replica cell: the difference is taken
// in unit-cell fractions and reduced there, so that a pocket on a face of the unit cell is also found from the
// other side when more than one replica is in use.
double blockingPocketDistance(const double3 &point,
                              const std::vector<double4> &blockingPockets,
                              const PocketCell &pocketCell,
                              const double3 &replicaCorrection)
{
  double nearest = 1.0e10;
  for (const auto &pocket : blockingPockets)
  {
    double3 df(point.x / replicaCorrection.x - pocket.x,
               point.y / replicaCorrection.y - pocket.y,
               point.z / replicaCorrection.z - pocket.z);
    double3 dr = pocketCell.nearestImage(df);
    nearest = std::min(nearest, dr.length() - pocket.w);
  }
  return nearest;
}

// The energy inside a blocking sphere: the pocket's ramp, and no lower than the framework's own energy there
// (the sphere reaches into the walls round the pocket, and the foot of the ramp is nought).
double blockedEnergy(double pocket, double frameworkEnergy)
{
  return std::max(frameworkEnergy, std::min(-pocket * blockedEnergyPerAngstrom, overlapEnergy));
}

double wellPotentialEnergy(const double3 &point,
                           const std::vector<double3> &atomPositions,
                           const std::vector<double2> &potParameters,
                           const double3x3 &replicaCell,
                           const std::vector<double3> &replicas)
{
  double value = 0.0;
  std::size_t numberOfAtoms = atomPositions.size();
  for (const auto &replica : replicas)
  {
    for (std::size_t iatom = 0; iatom < numberOfAtoms; ++iatom)
    {
      // a pair with no strength has no energy at any separation, and is left out rather than worked out
      if (potParameters[iatom].x == 0.0) continue;
      double3 dr = (point - atomPositions[iatom]) - replica;
      dr.x -= std::rint(dr.x);
      dr.y -= std::rint(dr.y);
      dr.z -= std::rint(dr.z);
      dr = replicaCell * dr;
      double rr = std::max(double3::dot(dr, dr), 1.0e-8);
      if (rr < 12.0 * 12.0)
      {
        double sigma = potParameters[iatom].y;
        double temp = sigma * sigma / rr;
        double rri3 = temp * temp * temp;
        // each pair is held to the ceiling before it is added, and so is their sum below
        value += std::min(potParameters[iatom].x * (rri3 * (rri3 - 1.0)), overlapEnergy);
      }
    }
  }
  return std::min(value, overlapEnergy);
}

std::vector<bool> dilateBinary(const std::vector<bool> &mask, int nx, int ny, int nz)
{
  std::vector<bool> out = mask;
  int nxy = nx * ny;
  for (int z = 0; z < nz; ++z)
  {
    int zm = (z == 0) ? nz - 1 : z - 1;
    int zp = (z + 1 == nz) ? 0 : z + 1;
    int zz[3] = {zm, z, zp};
    for (int y = 0; y < ny; ++y)
    {
      int ym = (y == 0) ? ny - 1 : y - 1;
      int yp = (y + 1 == ny) ? 0 : y + 1;
      int yz[3] = {ym, y, yp};
      for (int x = 0; x < nx; ++x)
      {
        int i = x + nx * y + nxy * z;
        if (mask[std::size_t(i)]) continue;
        int xm = (x == 0) ? nx - 1 : x - 1;
        int xp = (x + 1 == nx) ? 0 : x + 1;
        bool found = false;
        for (int zb : zz)
        {
          for (int yb : yz)
          {
            int row = nx * yb + nxy * zb;
            if (mask[std::size_t(xm + row)] || mask[std::size_t(x + row)] || mask[std::size_t(xp + row)])
            {
              found = true;
              break;
            }
          }
          if (found) break;
        }
        if (found) out[std::size_t(i)] = true;
      }
    }
  }
  return out;
}

std::vector<bool> erodeBinary(const std::vector<bool> &mask, int nx, int ny, int nz)
{
  std::vector<bool> out = mask;
  int nxy = nx * ny;
  for (int z = 0; z < nz; ++z)
  {
    int zm = (z == 0) ? nz - 1 : z - 1;
    int zp = (z + 1 == nz) ? 0 : z + 1;
    int zz[3] = {zm, z, zp};
    for (int y = 0; y < ny; ++y)
    {
      int ym = (y == 0) ? ny - 1 : y - 1;
      int yp = (y + 1 == ny) ? 0 : y + 1;
      int yz[3] = {ym, y, yp};
      for (int x = 0; x < nx; ++x)
      {
        int i = x + nx * y + nxy * z;
        if (!mask[std::size_t(i)]) continue;
        int xm = (x == 0) ? nx - 1 : x - 1;
        int xp = (x + 1 == nx) ? 0 : x + 1;
        bool keep = true;
        for (int zb : zz)
        {
          for (int yb : yz)
          {
            int row = nx * yb + nxy * zb;
            if (!mask[std::size_t(xm + row)] || !mask[std::size_t(x + row)] || !mask[std::size_t(xp + row)])
            {
              keep = false;
              break;
            }
          }
          if (!keep) break;
        }
        if (!keep) out[std::size_t(i)] = false;
      }
    }
  }
  return out;
}

void fillEnclosedCavities(std::vector<bool> &closed, const std::vector<bool> &candidate, int nx, int ny, int nz)
{
  int n = nx * ny * nz;
  int nxy = nx * ny;
  std::vector<bool> exterior(std::size_t(n), false);
  std::vector<int> stack;
  stack.reserve(std::size_t(n / 8));
  for (int i = 0; i < n; ++i)
  {
    if (!closed[std::size_t(i)] && !candidate[std::size_t(i)])
    {
      exterior[std::size_t(i)] = true;
      stack.push_back(i);
    }
  }
  while (!stack.empty())
  {
    int i = stack.back();
    stack.pop_back();
    int x = i % nx;
    int y = (i / nx) % ny;
    int z = i / nxy;
    int xm = (x == 0) ? nx - 1 : x - 1;
    int xp = (x + 1 == nx) ? 0 : x + 1;
    int ym = (y == 0) ? ny - 1 : y - 1;
    int yp = (y + 1 == ny) ? 0 : y + 1;
    int zm = (z == 0) ? nz - 1 : z - 1;
    int zp = (z + 1 == nz) ? 0 : z + 1;
    int neighbors[6] = {
        xm + nx * y + nxy * z, xp + nx * y + nxy * z,
        x + nx * ym + nxy * z, x + nx * yp + nxy * z,
        x + nx * y + nxy * zm, x + nx * y + nxy * zp
    };
    for (int nb : neighbors)
    {
      if (!closed[std::size_t(nb)] && !exterior[std::size_t(nb)])
      {
        exterior[std::size_t(nb)] = true;
        stack.push_back(nb);
      }
    }
  }
  for (int i = 0; i < n; ++i)
  {
    if (!closed[std::size_t(i)] && !exterior[std::size_t(i)])
    {
      closed[std::size_t(i)] = true;
    }
  }
}

std::vector<float4> removeFilamentSpecks(const std::vector<float4> &vertices, const double3x3 &unitCell)
{
  int triangles = int(vertices.size() / 9);
  if (triangles <= 0) return {};

  std::vector<int> parent(static_cast<std::size_t>(triangles));
  for (int i = 0; i < triangles; ++i) parent[std::size_t(i)] = i;

  auto findRoot = [&](int i) -> int
  {
    int r = i;
    while (parent[std::size_t(r)] != r) r = parent[std::size_t(r)];
    int w = i;
    while (parent[std::size_t(w)] != r)
    {
      int nx = parent[std::size_t(w)];
      parent[std::size_t(w)] = r;
      w = nx;
    }
    return r;
  };

  auto quantize = [](float x) -> int32_t
  {
    int32_t r = int32_t(std::rint(x * 1048576.0f));
    return r == 1048576 ? 0 : r;
  };

  std::map<std::tuple<int32_t, int32_t, int32_t>, int> seen;
  for (int t = 0; t < triangles; ++t)
  {
    for (int v = 0; v < 3; ++v)
    {
      const float4 &p = vertices[std::size_t(9 * t + 3 * v)];
      auto key = std::make_tuple(quantize(p.x), quantize(p.y), quantize(p.z));
      auto it = seen.find(key);
      if (it != seen.end())
      {
        int a = findRoot(t);
        int b = findRoot(it->second);
        if (a != b) parent[std::size_t(std::max(a, b))] = std::min(a, b);
      }
      else
      {
        seen[key] = t;
      }
    }
  }

  std::unordered_map<int, double> area;
  for (int t = 0; t < triangles; ++t)
  {
    double3 corners[3];
    for (int v = 0; v < 3; ++v)
    {
      const float4 &p = vertices[std::size_t(9 * t + 3 * v)];
      corners[v] = unitCell * double3(double(p.x), double(p.y), double(p.z));
    }
    double triArea = 0.5 * double3::cross(corners[1] - corners[0], corners[2] - corners[0]).length();
    area[findRoot(t)] += triArea;
  }

  std::vector<float4> kept;
  kept.reserve(vertices.size());
  for (int t = 0; t < triangles; ++t)
  {
    if (area[findRoot(t)] >= SKComputeWellSurface::filamentMinimumArea)
    {
      for (int k = 0; k < 9; ++k)
      {
        kept.push_back(vertices[std::size_t(9 * t + k)]);
      }
    }
  }
  return kept;
}
} // namespace

std::vector<float> SKComputeWellSurface::computeWellFieldGrid(int3 size,
                                                              double2 probeParameter,
                                                              const std::vector<double3> &positions,
                                                              const std::vector<double2> &potentialParameters,
                                                              double3x3 unitCell,
                                                              int3 numberOfReplicas,
                                                              const std::vector<double4> &blockingPockets) noexcept
{
  int numberOfGridPoints = size.x * size.y * size.z;
  if (positions.empty() || numberOfGridPoints <= 0)
  {
    return {};
  }

  std::size_t numberOfAtoms = positions.size();
  double3 correction(1.0 / double(numberOfReplicas.x),
                     1.0 / double(numberOfReplicas.y),
                     1.0 / double(numberOfReplicas.z));

  double3x3 replicaCell(double(numberOfReplicas.x) * unitCell[0],
                        double(numberOfReplicas.y) * unitCell[1],
                        double(numberOfReplicas.z) * unitCell[2]);

  std::vector<double3> atomPos(numberOfAtoms);
  std::vector<double2> params(numberOfAtoms);
  for (std::size_t i = 0; i < numberOfAtoms; ++i)
  {
    atomPos[i] = correction * positions[i];
    params[i] = double2(4.0 * std::sqrt(potentialParameters[i].x * probeParameter.x),
                        0.5 * (potentialParameters[i].y + probeParameter.y));
  }

  int totalNumberOfReplicas = numberOfReplicas.x * numberOfReplicas.y * numberOfReplicas.z;
  std::vector<double3> replicaVector(static_cast<std::size_t>(totalNumberOfReplicas));
  int index = 0;
  for (int i = 0; i < numberOfReplicas.x; ++i)
  {
    for (int j = 0; j < numberOfReplicas.y; ++j)
    {
      for (int k = 0; k < numberOfReplicas.z; ++k)
      {
        replicaVector[std::size_t(index)] = double3(double(i) / double(numberOfReplicas.x),
                                                    double(j) / double(numberOfReplicas.y),
                                                    double(k) / double(numberOfReplicas.z));
        ++index;
      }
    }
  }

  std::vector<float> output(std::size_t(3) * std::size_t(numberOfGridPoints), 0.0f);
  constexpr double tau = 0.4;
  const PocketCell pocketCell(replicaCell, correction);

  for (int z = 0; z < size.z; ++z)
  {
    for (int y = 0; y < size.y; ++y)
    {
      for (int x = 0; x < size.x; ++x)
      {
        int igrid = x + y * size.x + z * size.x * size.y;
        double3 gridpos = correction * double3(double(x) / double(size.x),
                                               double(y) / double(size.y),
                                               double(z) / double(size.z));

        double pocket = blockingPockets.empty() ? 1.0e10
                                                : blockingPocketDistance(gridpos, blockingPockets, pocketCell, correction);
        double value = 0.0;
        double distance = 1.0e10;

        for (int j = 0; j < totalNumberOfReplicas; ++j)
        {
          const double3 &replica = replicaVector[std::size_t(j)];
          for (std::size_t iatom = 0; iatom < numberOfAtoms; ++iatom)
          {
            double3 dr = (gridpos - atomPos[iatom]) - replica;
            dr.x -= std::rint(dr.x);
            dr.y -= std::rint(dr.y);
            dr.z -= std::rint(dr.z);
            dr = replicaCell * dr;

            double rr = std::max(double3::dot(dr, dr), 1.0e-8);
            if (rr < 12.0 * 12.0)
            {
              double eps = params[iatom].x;
              // a pair without dispersion (epsilon 0) has no energy and no wall: it sets no clearance
              if (!(eps > 0.0)) continue;
              double sigma = params[iatom].y;
              double temp = sigma * sigma / rr;
              double rri3 = temp * temp * temp;
              // each pair is held to the ceiling before it is added, so that no term overflows
              value += std::min(eps * (rri3 * (rri3 - 1.0)), overlapEnergy);

              double contact = std::sqrt(rr) - twoToOneSixth * sigma;
              distance = std::min(distance, contact);
            }
          }
        }
        // each pair is held to the ceiling, and so is their sum: a voxel on top of several atoms is at the
        // ceiling, not several times it
        value = std::min(value, overlapEnergy);

        // The medial reliability: the length of the softmin-weighted mean direction to the walls. No
        // neighbour, or deep inside a wall, is not a medial / filament voxel and the softmin is not consulted
        // (a voxel on top of an atom would otherwise come out with the mark of a tight channel, not of solid).
        // The weights are taken relative to the nearest wall, so that none of them overflows.
        double rel = 1.0;
        if (!(distance < 1.0e9) || distance < -0.5)
        {
          rel = distance < -0.5 ? 1.0 : 0.0;
        }
        else
        {
          double3 directionSum(0.0, 0.0, 0.0);
          double weightSum = 0.0;
          for (int j = 0; j < totalNumberOfReplicas; ++j)
          {
            const double3 &replica = replicaVector[std::size_t(j)];
            for (std::size_t iatom = 0; iatom < numberOfAtoms; ++iatom)
            {
              if (!(params[iatom].x > 0.0)) continue;
              double3 dr = (gridpos - atomPos[iatom]) - replica;
              dr.x -= std::rint(dr.x);
              dr.y -= std::rint(dr.y);
              dr.z -= std::rint(dr.z);
              dr = replicaCell * dr;
              double rr = double3::dot(dr, dr);
              if (!(rr < 12.0 * 12.0)) continue;
              double r = std::sqrt(rr);
              if (!(r > 1.0e-6)) continue;
              double weighted = r - twoToOneSixth * params[iatom].y;
              if (weighted - distance > 6.0 * tau) continue;
              double w = std::exp(-(weighted - distance) / tau);
              directionSum += w * (-dr / r);
              weightSum += w;
            }
          }
          rel = (weightSum > 0.0) ? (directionSum.length() / weightSum) : 0.0;
        }

        // the pocket's ramp, and no lower than the framework's own energy
        double energy = (pocket < 0.0) ? blockedEnergy(pocket, value) : value;
        double finalDist = std::min(distance, pocket);

        output[std::size_t(3 * igrid + 0)] = float(energy);
        output[std::size_t(3 * igrid + 1)] = float(finalDist);
        output[std::size_t(3 * igrid + 2)] = float(rel);
      }
    }
  }

  return output;
}

float SKComputeWellSurface::effectiveTrimIsovalue(const std::vector<float> &field,
                                                  double isovalue,
                                                  int3 dimensions) noexcept
{
  int numberOfGridPoints = dimensions.x * dimensions.y * dimensions.z;
  float minimumEnergy = std::numeric_limits<float>::max();
  for (int i = 0; i < numberOfGridPoints; ++i)
  {
    minimumEnergy = std::min(minimumEnergy, field[std::size_t(3 * i)]);
  }
  float iso = float(isovalue);
  if (!(iso > minimumEnergy))
  {
    iso = 0.25f * minimumEnergy;
  }
  return iso;
}

std::vector<float4> SKComputeWellSurface::constructWellSurfaceVertexBuffer(const std::vector<float> &field,
                                                                           double isovalue,
                                                                           int3 dimensions)
{
  int numberOfGridPoints = dimensions.x * dimensions.y * dimensions.z;
  if (numberOfGridPoints <= 0 || field.size() < std::size_t(3) * std::size_t(numberOfGridPoints))
  {
    return {};
  }

  float iso = effectiveTrimIsovalue(field, isovalue, dimensions);

  std::vector<float> combined(std::size_t(numberOfGridPoints), 0.0f);
  float minC = std::numeric_limits<float>::max();
  float maxC = std::numeric_limits<float>::lowest();
  for (int i = 0; i < numberOfGridPoints; ++i)
  {
    float val = std::max(-field[std::size_t(3 * i + 1)], energyScale * (field[std::size_t(3 * i)] - iso));
    combined[std::size_t(i)] = val;
    minC = std::min(minC, val);
    maxC = std::max(maxC, val);
  }

  if (!(minC < 0.0f && maxC > 0.0f))
  {
    return {};
  }

  return SKComputeIsosurface::computeIsosurface(dimensions, &combined, 0.0);
}

void SKComputeWellSurface::refineWellSurfaceVertices(std::vector<float4> &vertexBuffer,
                                                     double2 probeParameter,
                                                     const std::vector<double3> &positions,
                                                     const std::vector<double2> &potentialParameters,
                                                     double3x3 unitCell,
                                                     int3 numberOfReplicas,
                                                     float isovalue,
                                                     const std::vector<double4> &blockingPockets) noexcept
{
  std::size_t numberOfVertices = vertexBuffer.size() / 3;
  std::size_t numberOfAtoms = positions.size();
  if (numberOfAtoms == 0 || numberOfVertices == 0)
  {
    return;
  }

  double3 correction(1.0 / double(numberOfReplicas.x),
                     1.0 / double(numberOfReplicas.y),
                     1.0 / double(numberOfReplicas.z));

  double3x3 replicaCell(double(numberOfReplicas.x) * unitCell[0],
                        double(numberOfReplicas.y) * unitCell[1],
                        double(numberOfReplicas.z) * unitCell[2]);
  double3x3 inverseCell = replicaCell.inverse();

  std::vector<double3> atomPos(numberOfAtoms);
  std::vector<double2> params(numberOfAtoms);
  for (std::size_t i = 0; i < numberOfAtoms; ++i)
  {
    atomPos[i] = correction * positions[i];
    params[i] = double2(4.0 * std::sqrt(potentialParameters[i].x * probeParameter.x),
                        0.5 * (potentialParameters[i].y + probeParameter.y));
  }

  int totalNumberOfReplicas = numberOfReplicas.x * numberOfReplicas.y * numberOfReplicas.z;
  std::vector<double3> replicas(static_cast<std::size_t>(totalNumberOfReplicas));
  int index = 0;
  for (int i = 0; i < numberOfReplicas.x; ++i)
  {
    for (int j = 0; j < numberOfReplicas.y; ++j)
    {
      for (int k = 0; k < numberOfReplicas.z; ++k)
      {
        replicas[std::size_t(index)] = double3(double(i) / double(numberOfReplicas.x),
                                               double(j) / double(numberOfReplicas.y),
                                               double(k) / double(numberOfReplicas.z));
        ++index;
      }
    }
  }

  constexpr double tau = 0.4;
  constexpr double invphi = 0.6180339887498949;
  constexpr int coarse = 14;
  const PocketCell pocketCell(replicaCell, correction);

  for (std::size_t vertexId = 0; vertexId < numberOfVertices; ++vertexId)
  {
    float4 &vPos = vertexBuffer[3 * vertexId];
    double3 quantized(std::rint(double(vPos.x) * 1048576.0) / 1048576.0,
                      std::rint(double(vPos.y) * 1048576.0) / 1048576.0,
                      std::rint(double(vPos.z) * 1048576.0) / 1048576.0);
    double3 point = quantized * correction;

    double energyHere = wellPotentialEnergy(point, atomPos, params, replicaCell, replicas);

    // a point in a blocking sphere has the blocked ramp's energy, as on the field, and is not moved
    double pocket = blockingPockets.empty() ? 1.0e10
                                            : blockingPocketDistance(point, blockingPockets, pocketCell, correction);
    if (pocket < 0.0)
    {
      continue;
    }

    if (energyHere > double(isovalue) - 0.02 * std::abs(double(isovalue)))
    {
      continue;
    }

    // the nearest wall: a pair without dispersion has none, and one beyond the cut-off is not felt
    double nearest = 1.0e10;
    for (const auto &replica : replicas)
    {
      for (std::size_t iatom = 0; iatom < numberOfAtoms; ++iatom)
      {
        if (!(params[iatom].x > 0.0)) continue;
        double3 dr = (point - atomPos[iatom]) - replica;
        dr.x -= std::rint(dr.x);
        dr.y -= std::rint(dr.y);
        dr.z -= std::rint(dr.z);
        dr = replicaCell * dr;
        double rr = std::max(double3::dot(dr, dr), 1.0e-8);
        if (!(rr < 12.0 * 12.0)) continue;
        nearest = std::min(nearest, std::sqrt(rr) - twoToOneSixth * params[iatom].y);
      }
    }

    if (pocket < nearest)
    {
      continue;
    }
    // no dispersing atom within the cut-off: the softmin would weigh against the 1e10 sentinel
    if (!(nearest < 1.0e9))
    {
      continue;
    }

    double3 directionSum(0.0, 0.0, 0.0);
    double weightSum = 0.0;
    for (const auto &replica : replicas)
    {
      for (std::size_t iatom = 0; iatom < numberOfAtoms; ++iatom)
      {
        if (!(params[iatom].x > 0.0)) continue;
        double3 dr = (point - atomPos[iatom]) - replica;
        dr.x -= std::rint(dr.x);
        dr.y -= std::rint(dr.y);
        dr.z -= std::rint(dr.z);
        dr = replicaCell * dr;
        double r = dr.length();
        if (!(r > 1.0e-6)) continue;
        double weighted = r - twoToOneSixth * params[iatom].y;
        if (weighted - nearest > 6.0 * tau) continue;
        double w = std::exp(-(weighted - nearest) / tau);
        directionSum += w * (-dr / r);
        weightSum += w;
      }
    }
    if (!(weightSum > 0.0)) continue;
    double dirLen = directionSum.length();
    if (!(dirLen > 1.0e-12)) continue;
    double reliability = dirLen / weightSum;
    double span = 0.7 * smoothstep(0.25, 0.6, reliability);
    if (span < 0.05) continue;

    double3 rayFractional = inverseCell * (directionSum / dirLen);

    // the ray does not cross into a blocking sphere: a point inside one has the blocked energy
    auto energyAlong = [&](double s) -> double
    {
      const double3 moved = point + s * rayFractional;
      const double energyThere = wellPotentialEnergy(moved, atomPos, params, replicaCell, replicas);
      if (blockingPockets.empty()) return energyThere;
      const double pocketThere = blockingPocketDistance(moved, blockingPockets, pocketCell, correction);
      if (pocketThere < 0.0) return blockedEnergy(pocketThere, energyThere);
      return energyThere;
    };

    double sBest = 0.0;
    double uBest = energyHere;
    for (int i = -coarse; i <= coarse; ++i)
    {
      double s = span * double(i) / double(coarse);
      double u = energyAlong(s);
      if (u < uBest)
      {
        uBest = u;
        sBest = s;
      }
    }
    if (std::abs(sBest) >= span - 0.5 * span / double(coarse))
    {
      continue;
    }

    double a = sBest - span / double(coarse);
    double b = sBest + span / double(coarse);
    double x1 = b - invphi * (b - a);
    double x2 = a + invphi * (b - a);
    double f1 = energyAlong(x1);
    double f2 = energyAlong(x2);
    for (int iteration = 0; iteration < 20; ++iteration)
    {
      if (f1 < f2)
      {
        b = x2;
        x2 = x1;
        f2 = f1;
        x1 = b - invphi * (b - a);
        f1 = energyAlong(x1);
      }
      else
      {
        a = x1;
        x1 = x2;
        f1 = f2;
        x2 = a + invphi * (b - a);
        f2 = energyAlong(x2);
      }
    }
    double s = 0.5 * (a + b);
    double3 refined = (point + s * rayFractional) / correction;
    vPos = float4(float(refined.x), float(refined.y), float(refined.z), 1.0f);
  }
}

std::vector<float4> SKComputeWellSurface::constructWellFilamentVertexBuffer(const std::vector<float> &field,
                                                                            double isovalue,
                                                                            int3 dimensions,
                                                                            double3x3 unitCell)
{
  int nx = dimensions.x;
  int ny = dimensions.y;
  int nz = dimensions.z;
  int numberOfGridPoints = nx * ny * nz;
  if (nx <= 0 || ny <= 0 || nz <= 0 || field.size() < std::size_t(3) * std::size_t(numberOfGridPoints))
  {
    return {};
  }

  float iso = effectiveTrimIsovalue(field, isovalue, dimensions);

  std::vector<bool> candidate(std::size_t(numberOfGridPoints), false);
  std::vector<bool> seeds(std::size_t(numberOfGridPoints), false);
  bool anySeed = false;
  for (int i = 0; i < numberOfGridPoints; ++i)
  {
    float energyTerm = energyScale * (field[std::size_t(3 * i)] - iso);
    float distance = field[std::size_t(3 * i + 1)];
    if (distance < 0.0f && energyTerm < 0.0f)
    {
      candidate[std::size_t(i)] = true;
      if (field[std::size_t(3 * i + 2)] < filamentReliabilityThreshold)
      {
        seeds[std::size_t(i)] = true;
        anySeed = true;
      }
    }
  }
  if (!anySeed) return {};

  std::vector<bool> closed = seeds;
  for (int step = 0; step < filamentClosingRadius; ++step)
  {
    closed = dilateBinary(closed, nx, ny, nz);
    for (int i = 0; i < numberOfGridPoints; ++i)
    {
      if (!candidate[std::size_t(i)]) closed[std::size_t(i)] = false;
    }
  }
  for (int step = 0; step < filamentClosingRadius; ++step)
  {
    closed = erodeBinary(closed, nx, ny, nz);
  }
  for (int i = 0; i < numberOfGridPoints; ++i)
  {
    if (!candidate[std::size_t(i)]) closed[std::size_t(i)] = false;
    else if (seeds[std::size_t(i)]) closed[std::size_t(i)] = true;
  }
  fillEnclosedCavities(closed, candidate, nx, ny, nz);

  std::vector<float> combined(std::size_t(numberOfGridPoints), 0.0f);
  int interiorPoints = 0;
  for (int i = 0; i < numberOfGridPoints; ++i)
  {
    float energyTerm = energyScale * (field[std::size_t(3 * i)] - iso);
    float distance = field[std::size_t(3 * i + 1)];
    float raw = std::max(field[std::size_t(3 * i + 2)] - filamentReliabilityThreshold, std::max(distance, energyTerm));
    float value = (closed[std::size_t(i)] && raw >= 0.0f) ? std::min(-1.0e-4f, std::max(distance, energyTerm)) : raw;
    combined[std::size_t(i)] = value;
    if (value < 0.0f) ++interiorPoints;
  }
  if (interiorPoints == 0) return {};

  std::vector<float4> mesh = SKComputeIsosurface::computeIsosurface(dimensions, &combined, 0.0);
  if (mesh.empty()) return {};
  return removeFilamentSpecks(mesh, unitCell);
}

double SKComputeWellSurface::areaOfVertexBuffer(const std::vector<float4> &vertexBuffer,
                                                const double3x3 &unitCell) noexcept
{
  std::size_t triangles = vertexBuffer.size() / 9;
  double totalArea = 0.0;
  for (std::size_t t = 0; t < triangles; ++t)
  {
    const float4 &v0 = vertexBuffer[9 * t + 0];
    const float4 &v1 = vertexBuffer[9 * t + 3];
    const float4 &v2 = vertexBuffer[9 * t + 6];
    double3 p0 = unitCell * double3(double(v0.x), double(v0.y), double(v0.z));
    double3 p1 = unitCell * double3(double(v1.x), double(v1.y), double(v1.z));
    double3 p2 = unitCell * double3(double(v2.x), double(v2.y), double(v2.z));
    totalArea += 0.5 * double3::cross(p1 - p0, p2 - p0).length();
  }
  return totalArea;
}
