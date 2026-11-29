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

#include "skcomputeenergygrid.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

#include <QDebug>
#include <QString>

namespace
{
constexpr uint32_t kEnergyWorkgroupSize = 64;
constexpr size_t kAtomBatchSize = 4096;

struct EnergyPushConstants
{
  float cella[4];
  float cellb[4];
  float cellc[4];
  int32_t numberOfReplicas;
  int32_t startIndexAtoms;
  int32_t endIndexAtoms;
  int32_t numberOfGridPoints;
  int32_t lastBatch;
};

// The ceiling an overlap is held at [K], the same on the device and on the processor.
constexpr double kEnergyCeiling = 10000000.0;

// What is made on the device is released on leaving, by a return or a throw (it was released by hand at the
// end only, and an error on the way left it on the device). Destroying a buffer twice is harmless.
struct BufferScope
{
  SKVulkan &vulkan;
  std::vector<SKVulkanBuffer *> held;
  ~BufferScope()
  {
    for (SKVulkanBuffer *buffer : held) vulkan.destroyBuffer(*buffer);
  }
};


VkWriteDescriptorSet storageWrite(VkDescriptorSet set, uint32_t binding, const VkDescriptorBufferInfo *info)
{
  VkWriteDescriptorSet write{};
  write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  write.dstSet = set;
  write.dstBinding = binding;
  write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
  write.descriptorCount = 1;
  write.pBufferInfo = info;
  return write;
}
} // namespace

SKComputeEnergyGrid::SKComputeEnergyGrid()
{
  SKVulkan &vulkan = SKVulkan::getInstance();
  if (!vulkan.isReady())
  {
    return;
  }

  try
  {
    VkDescriptorSetLayoutBinding bindings[6]{};
    for (uint32_t i = 0; i < 6; ++i)
    {
      bindings[i].binding = i;
      bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      bindings[i].descriptorCount = 1;
      bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 6;
    layoutInfo.pBindings = bindings;
    if (vkCreateDescriptorSetLayout(vulkan.device(), &layoutInfo, nullptr, &_descriptorSetLayout) != VK_SUCCESS)
    {
      throw std::runtime_error("energy grid descriptor layout");
    }

    VkPushConstantRange pushRange{};
    pushRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pushRange.size = sizeof(EnergyPushConstants);

    VkPipelineLayoutCreateInfo pipelineLayoutInfo{};
    pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineLayoutInfo.setLayoutCount = 1;
    pipelineLayoutInfo.pSetLayouts = &_descriptorSetLayout;
    pipelineLayoutInfo.pushConstantRangeCount = 1;
    pipelineLayoutInfo.pPushConstantRanges = &pushRange;
    if (vkCreatePipelineLayout(vulkan.device(), &pipelineLayoutInfo, nullptr, &_pipelineLayout) != VK_SUCCESS)
    {
      throw std::runtime_error("energy grid pipeline layout");
    }

    _pipeline = vulkan.createComputePipeline(_pipelineLayout, QStringLiteral(":/simulationkit/shaders/energy_grid.comp.spv"));
    _ready = true;
  }
  catch (const std::exception &error)
  {
    qDebug() << "SKComputeEnergyGrid: GPU pipeline unavailable:" << error.what();
    if (_pipeline)
    {
      vkDestroyPipeline(vulkan.device(), _pipeline, nullptr);
      _pipeline = VK_NULL_HANDLE;
    }
    if (_pipelineLayout)
    {
      vkDestroyPipelineLayout(vulkan.device(), _pipelineLayout, nullptr);
      _pipelineLayout = VK_NULL_HANDLE;
    }
    if (_descriptorSetLayout)
    {
      vkDestroyDescriptorSetLayout(vulkan.device(), _descriptorSetLayout, nullptr);
      _descriptorSetLayout = VK_NULL_HANDLE;
    }
  }
}

SKComputeEnergyGrid::~SKComputeEnergyGrid()
{
  SKVulkan &vulkan = SKVulkan::getInstance();
  if (!vulkan.isReady())
  {
    return;
  }
  if (_pipeline)
  {
    vkDestroyPipeline(vulkan.device(), _pipeline, nullptr);
  }
  if (_pipelineLayout)
  {
    vkDestroyPipelineLayout(vulkan.device(), _pipelineLayout, nullptr);
  }
  if (_descriptorSetLayout)
  {
    vkDestroyDescriptorSetLayout(vulkan.device(), _descriptorSetLayout, nullptr);
  }
}

std::vector<bool> SKComputeEnergyGrid::blockedGridPoints(int3 size, double3x3 unitCell, const std::vector<double4> &blockingPockets) noexcept
{
  int nx = size.x;
  int ny = size.y;
  int nz = size.z;
  if (nx <= 0 || ny <= 0 || nz <= 0) return {};
  // the voxel count is widened before multiplying
  std::size_t total = static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny) * static_cast<std::size_t>(nz);
  std::vector<bool> blocked(total, false);
  if (blockingPockets.empty()) return blocked;

  // The widths of the cell perpendicular to its faces: a point within a radius of a centre is no more than
  // radius / width away from it in fractions, whatever the shape of the cell, which bounds the voxels to look at.
  double3 crossBC = double3::cross(unitCell[1], unitCell[2]);
  double3 crossCA = double3::cross(unitCell[2], unitCell[0]);
  double3 crossAB = double3::cross(unitCell[0], unitCell[1]);
  double volume = std::abs(double3::dot(unitCell[0], crossBC));
  if (!(volume > 0.0)) return blocked;
  double3 widths(volume / crossBC.length(), volume / crossCA.length(), volume / crossAB.length());

  for (const auto &pocket : blockingPockets)
  {
    double radius = pocket.w;
    if (!(radius > 0.0)) continue;
    double rSq = radius * radius;
    double3 pFrac(pocket.x - std::floor(pocket.x), pocket.y - std::floor(pocket.y), pocket.z - std::floor(pocket.z));

    // Every voxel image within reach of the sphere is visited at its own (unwrapped) position, so the copy of
    // the sphere that is nearest in Angstrom is the one measured against. Rounding the fractional difference
    // instead takes the copy nearest in fractions, which in a skewed cell put a point inside a wide sphere
    // outside it.
    int cx = int(std::floor(pFrac.x * double(nx)));
    int cy = int(std::floor(pFrac.y * double(ny)));
    int cz = int(std::floor(pFrac.z * double(nz)));
    int dnx = int(std::ceil(radius / widths.x * double(nx))) + 1;
    int dny = int(std::ceil(radius / widths.y * double(ny))) + 1;
    int dnz = int(std::ceil(radius / widths.z * double(nz))) + 1;

    for (int dz = -dnz; dz <= dnz; ++dz)
    {
      int izRaw = cz + dz;
      int iz = ((izRaw % nz) + nz) % nz;
      double sz = double(izRaw) / double(nz) - pFrac.z;
      for (int dy = -dny; dy <= dny; ++dy)
      {
        int iyRaw = cy + dy;
        int iy = ((iyRaw % ny) + ny) % ny;
        double sy = double(iyRaw) / double(ny) - pFrac.y;
        std::size_t baseIdx = (static_cast<std::size_t>(iz) * static_cast<std::size_t>(ny) + static_cast<std::size_t>(iy)) * static_cast<std::size_t>(nx);
        for (int dx = -dnx; dx <= dnx; ++dx)
        {
          int ixRaw = cx + dx;
          int ix = ((ixRaw % nx) + nx) % nx;
          std::size_t idx = baseIdx + static_cast<std::size_t>(ix);
          if (blocked[idx]) continue;
          double sx = double(ixRaw) / double(nx) - pFrac.x;
          double3 dr = unitCell * double3(sx, sy, sz);
          if (double3::dot(dr, dr) <= rSq)
          {
            blocked[idx] = true;
          }
        }
      }
    }
  }
  return blocked;
}

std::vector<float> SKComputeEnergyGrid::computeEnergyGrid(int3 size, double2 probeParameter,
                                                          std::vector<double3> positions, std::vector<double2> potentialParameters,
                                                          double3x3 unitCell, int3 numberOfReplicas,
                                                          const std::vector<double4> &blockingPockets) noexcept(false)
{
  std::vector<float> grid;
  bool computedOnGPU = false;
  if (getInstance()._ready)
  {
    try
    {
      grid = getInstance().computeEnergyGridGPUImplementation(size, probeParameter, positions, potentialParameters,
                                                              unitCell, numberOfReplicas);
      computedOnGPU = true;
    }
    catch (const std::exception &error)
    {
      qDebug() << "SKComputeEnergyGrid: GPU path failed, using CPU:" << error.what();
    }
  }
  if (!computedOnGPU)
  {
    grid = computeEnergyGridCPUImplementation(size, probeParameter, positions, potentialParameters, unitCell, numberOfReplicas);
  }

  if (!blockingPockets.empty())
  {
    std::vector<bool> blocked = blockedGridPoints(size, unitCell, blockingPockets);
    std::size_t count = std::min(grid.size(), blocked.size());
    for (std::size_t i = 0; i < count; ++i)
    {
      if (blocked[i])
      {
        grid[i] = std::numeric_limits<float>::max();
      }
    }
  }
  return grid;
}

std::vector<float> SKComputeEnergyGrid::computeEnergyGridGPUImplementation(int3 size, double2 probeParameter,
                                                                           std::vector<double3> positions,
                                                                           std::vector<double2> potentialParameters,
                                                                           double3x3 unitCell, int3 numberOfReplicas)
{
  // the voxel count is widened before multiplying; the device kernel indexes the grid with a 32-bit int
  if (size.x <= 0 || size.y <= 0 || size.z <= 0)
  {
    return {};
  }
  const size_t numberOfVoxels = static_cast<size_t>(size.x) * static_cast<size_t>(size.y) * static_cast<size_t>(size.z);
  if (numberOfVoxels > static_cast<size_t>(std::numeric_limits<int32_t>::max()))
  {
    throw std::runtime_error("SKComputeEnergyGrid: the grid has more voxels than the device kernel can index");
  }
  const int numberOfGridPoints = static_cast<int>(numberOfVoxels);
  std::vector<float> outputData(numberOfVoxels, 0.0f);
  // a cell with no atoms in it is a field of nought everywhere
  if (positions.empty())
  {
    return outputData;
  }
  if (potentialParameters.size() < positions.size())
  {
    throw std::runtime_error("SKComputeEnergyGrid: fewer potential parameters than positions");
  }

  SKVulkan &vulkan = SKVulkan::getInstance();
  vulkan.resetDescriptorPool();

  const size_t numberOfAtoms = positions.size();
  const double3 correction = double3(1.0 / double(numberOfReplicas.x), 1.0 / double(numberOfReplicas.y),
                                     1.0 / double(numberOfReplicas.z));

  std::vector<float4> pos(numberOfAtoms);
  std::vector<float> epsilon(numberOfAtoms);
  std::vector<float> sigma(numberOfAtoms);
  for (size_t i = 0; i < numberOfAtoms; ++i)
  {
    const double3 position = correction * positions[i];
    const double2 currentPotentialParameters = potentialParameters[i];
    pos[i] = float4(float(position.x), float(position.y), float(position.z), 0.0f);
    epsilon[i] = float(4.0 * sqrt(currentPotentialParameters.x * probeParameter.x));
    sigma[i] = float(0.5 * (currentPotentialParameters.y + probeParameter.y));
  }

  std::vector<float4> gridPositions(static_cast<size_t>(numberOfGridPoints));
  int index = 0;
  for (int k = 0; k < size.z; ++k)
  {
    for (int j = 0; j < size.y; ++j)
    {
      for (int i = 0; i < size.x; ++i)
      {
        const double3 position = correction * double3(double(i) / double(size.x), double(j) / double(size.y),
                                                      double(k) / double(size.z));
        gridPositions[static_cast<size_t>(index)] = float4(float(position.x), float(position.y), float(position.z), 0.0f);
        ++index;
      }
    }
  }

  const int totalNumberOfReplicas = numberOfReplicas.x * numberOfReplicas.y * numberOfReplicas.z;
  std::vector<float4> replicaVector(static_cast<size_t>(totalNumberOfReplicas));
  index = 0;
  for (int i = 0; i < numberOfReplicas.x; ++i)
  {
    for (int j = 0; j < numberOfReplicas.y; ++j)
    {
      for (int k = 0; k < numberOfReplicas.z; ++k)
      {
        replicaVector[static_cast<size_t>(index)] = float4(float(double(i) / double(numberOfReplicas.x)),
                                                           float(double(j) / double(numberOfReplicas.y)),
                                                           float(double(k) / double(numberOfReplicas.z)), 0.0f);
        ++index;
      }
    }
  }

  const double3x3 replicaCell = double3x3(double(numberOfReplicas.x) * unitCell[0],
                                          double(numberOfReplicas.y) * unitCell[1],
                                          double(numberOfReplicas.z) * unitCell[2]);

  EnergyPushConstants push{};
  push.cella[0] = float(replicaCell[0][0]);
  push.cella[1] = float(replicaCell[1][0]);
  push.cella[2] = float(replicaCell[2][0]);
  push.cellb[0] = float(replicaCell[0][1]);
  push.cellb[1] = float(replicaCell[1][1]);
  push.cellb[2] = float(replicaCell[2][1]);
  push.cellc[0] = float(replicaCell[0][2]);
  push.cellc[1] = float(replicaCell[1][2]);
  push.cellc[2] = float(replicaCell[2][2]);
  push.numberOfReplicas = totalNumberOfReplicas;
  push.numberOfGridPoints = numberOfGridPoints;

  const VkMemoryPropertyFlags hostVisible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  const VkBufferUsageFlags storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
  SKVulkanBuffer posBuffer, gridBuffer, epsilonBuffer, sigmaBuffer, replicaBuffer, outputBuffer;
  BufferScope scope{vulkan, {&posBuffer, &gridBuffer, &epsilonBuffer, &sigmaBuffer, &replicaBuffer, &outputBuffer}};
  posBuffer = vulkan.createBuffer(sizeof(float4) * pos.size(), storage, hostVisible);
  gridBuffer = vulkan.createBuffer(sizeof(float4) * gridPositions.size(), storage, hostVisible);
  epsilonBuffer = vulkan.createBuffer(sizeof(float) * epsilon.size(), storage, hostVisible);
  sigmaBuffer = vulkan.createBuffer(sizeof(float) * sigma.size(), storage, hostVisible);
  replicaBuffer = vulkan.createBuffer(sizeof(float4) * replicaVector.size(), storage, hostVisible);
  outputBuffer = vulkan.createBuffer(sizeof(float) * outputData.size(), storage, hostVisible);
  vulkan.writeBuffer(posBuffer, pos.data(), posBuffer.size);
  vulkan.writeBuffer(gridBuffer, gridPositions.data(), gridBuffer.size);
  vulkan.writeBuffer(epsilonBuffer, epsilon.data(), epsilonBuffer.size);
  vulkan.writeBuffer(sigmaBuffer, sigma.data(), sigmaBuffer.size);
  vulkan.writeBuffer(replicaBuffer, replicaVector.data(), replicaBuffer.size);
  vulkan.writeBuffer(outputBuffer, outputData.data(), outputBuffer.size);

  VkDescriptorBufferInfo bufferInfos[6]{};
  bufferInfos[0] = {posBuffer.buffer, 0, posBuffer.size};
  bufferInfos[1] = {gridBuffer.buffer, 0, gridBuffer.size};
  bufferInfos[2] = {epsilonBuffer.buffer, 0, epsilonBuffer.size};
  bufferInfos[3] = {sigmaBuffer.buffer, 0, sigmaBuffer.size};
  bufferInfos[4] = {replicaBuffer.buffer, 0, replicaBuffer.size};
  bufferInfos[5] = {outputBuffer.buffer, 0, outputBuffer.size};

  VkDescriptorSet descriptorSet = vulkan.allocateDescriptorSet(_descriptorSetLayout);
  VkWriteDescriptorSet writes[6];
  for (uint32_t i = 0; i < 6; ++i)
  {
    writes[i] = storageWrite(descriptorSet, i, &bufferInfos[i]);
  }
  vkUpdateDescriptorSets(vulkan.device(), 6, writes, 0, nullptr);

  VkCommandBuffer commandBuffer = vulkan.beginCommands();
  vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, _pipeline);
  vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, _pipelineLayout, 0, 1, &descriptorSet, 0, nullptr);

  const uint32_t groupCount = (static_cast<uint32_t>(numberOfGridPoints) + kEnergyWorkgroupSize - 1) / kEnergyWorkgroupSize;
  size_t unitsOfWorkDone = 0;
  bool firstBatch = true;
  while (unitsOfWorkDone < numberOfAtoms)
  {
    const size_t numberOfAtomsPerBatch = std::min(kAtomBatchSize, numberOfAtoms - unitsOfWorkDone);
    push.startIndexAtoms = int32_t(unitsOfWorkDone);
    push.endIndexAtoms = int32_t(unitsOfWorkDone + numberOfAtomsPerBatch);
    // the sum over all batches is held at the ceiling once, when the last batch is in
    push.lastBatch = (unitsOfWorkDone + kAtomBatchSize >= numberOfAtoms) ? 1 : 0;
    if (!firstBatch)
    {
      SKVulkan::memoryBarrier(commandBuffer, VK_ACCESS_SHADER_WRITE_BIT,
                              VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                              VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    }
    vkCmdPushConstants(commandBuffer, _pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(EnergyPushConstants), &push);
    vkCmdDispatch(commandBuffer, groupCount, 1, 1);
    firstBatch = false;
    unitsOfWorkDone += kAtomBatchSize;
  }
  vulkan.submitAndWait(commandBuffer);
  vulkan.readBuffer(outputBuffer, outputData.data(), outputBuffer.size);

  vulkan.destroyBuffer(posBuffer);
  vulkan.destroyBuffer(gridBuffer);
  vulkan.destroyBuffer(epsilonBuffer);
  vulkan.destroyBuffer(sigmaBuffer);
  vulkan.destroyBuffer(replicaBuffer);
  vulkan.destroyBuffer(outputBuffer);
  return outputData;
}

std::vector<float> SKComputeEnergyGrid::computeEnergyGridCPUImplementation(int3 size, double2 probeParameter,
                                                                           std::vector<double3> positions,
                                                                           std::vector<double2> potentialParameters,
                                                                           double3x3 unitCell, int3 numberOfReplicas) noexcept
{
  if (size.x <= 0 || size.y <= 0 || size.z <= 0)
  {
    return {};
  }
  // (an atom without parameters is left out rather than read past the end of them)
  const size_t numberOfAtoms = std::min(positions.size(), potentialParameters.size());
  // the voxel count is widened before multiplying
  const size_t numberOfVoxels = static_cast<size_t>(size.x) * static_cast<size_t>(size.y) * static_cast<size_t>(size.z);
  std::vector<float> outputData(numberOfVoxels, 0.0f);

  const double3 correction = double3(1.0 / double(numberOfReplicas.x), 1.0 / double(numberOfReplicas.y),
                                     1.0 / double(numberOfReplicas.z));
  const double3x3 replicaCell = double3x3(double(numberOfReplicas.x) * unitCell[0],
                                          double(numberOfReplicas.y) * unitCell[1],
                                          double(numberOfReplicas.z) * unitCell[2]);

  const int totalNumberOfReplicas = numberOfReplicas.x * numberOfReplicas.y * numberOfReplicas.z;
  std::vector<double3> replicaVector(static_cast<size_t>(std::max(totalNumberOfReplicas, 0)));
  int index = 0;
  for (int i = 0; i < numberOfReplicas.x; ++i)
  {
    for (int j = 0; j < numberOfReplicas.y; ++j)
    {
      for (int k = 0; k < numberOfReplicas.z; ++k)
      {
        replicaVector[static_cast<size_t>(index)] = double3(double(i) / double(numberOfReplicas.x),
                                                            double(j) / double(numberOfReplicas.y),
                                                            double(k) / double(numberOfReplicas.z));
        ++index;
      }
    }
  }

  for (int z = 0; z < size.z; ++z)
  {
    for (int y = 0; y < size.y; ++y)
    {
      for (int x = 0; x < size.x; ++x)
      {
        const double3 gridPosition = correction * double3(double(x) / double(size.x), double(y) / double(size.y),
                                                          double(z) / double(size.z));
        double value = 0.0;
        for (size_t i = 0; i < numberOfAtoms; ++i)
        {
          const double3 position = correction * positions[i];
          const double2 currentPotentialParameters = potentialParameters[i];
          const double epsilon = 4.0 * sqrt(currentPotentialParameters.x * probeParameter.x);
          const double sigma = 0.5 * (currentPotentialParameters.y + probeParameter.y);
          // A pair with no strength has no energy at any separation and is left out, as on the device:
          // on an atom's centre its bracket overflows and nought times that is not a number.
          if (epsilon == 0.0) continue;
          for (int j = 0; j < totalNumberOfReplicas; ++j)
          {
            double3 ds = gridPosition - position - replicaVector[static_cast<size_t>(j)];
            ds.x -= std::rint(ds.x);
            ds.y -= std::rint(ds.y);
            ds.z -= std::rint(ds.z);
            const double3 dr = replicaCell * ds;
            // A grid point can land on an atom's centre, where the pair energy has no value. The separation
            // is held off zero so that the sum stays a number; the point is far above the ceiling either way.
            const double rr = std::max(dr.x * dr.x + dr.y * dr.y + dr.z * dr.z, 1.0e-6);
            if (rr < 12.0 * 12.0)
            {
              const double sigma2rr = sigma * sigma / rr;
              const double rri3 = sigma2rr * sigma2rr * sigma2rr;
              // Each term is held down before it is added rather than the sum afterwards, so that no term
              // overflows to something a later addition would turn into a value that is not a number.
              value += std::min(epsilon * (rri3 * (rri3 - 1.0)), kEnergyCeiling);
            }
          }
        }
        outputData[static_cast<size_t>(x) + static_cast<size_t>(size.x) * (static_cast<size_t>(y) + static_cast<size_t>(size.y) * static_cast<size_t>(z))] =
            float(std::min(value, kEnergyCeiling));
      }
    }
  }
  return outputData;
}
