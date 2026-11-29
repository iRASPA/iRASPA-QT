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
#include <QString>
#include <cmath>
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <vector>

namespace
{
// The ceiling an overlap is held at [K], the same on the device and on the processor.
constexpr double energyCeiling = 10000000.0;
}

// two macros ensures any macro passed will
// be expanded before being stringified
#define STRINGIZE_DETAIL(x) #x
#define STRINGIZE(x) STRINGIZE_DETAIL(x)

SKComputeEnergyGrid::SKComputeEnergyGrid(): SKOpenCL()
{
  if(_isOpenCLInitialized)
  {
    cl_int err;
    const char* shaderSourceCode = SKComputeEnergyGrid::_energyGridKernel;
    _program = clCreateProgramWithSource(_clContext, 1, &shaderSourceCode, nullptr, &err);
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clCreateProgramWithSource failed at " __FILE__ ":" STRINGIZE(__LINE__));}

    // Build the program executable
    err = clBuildProgram(_program, 0, nullptr, nullptr, nullptr, nullptr);
    if (err != CL_SUCCESS) 
    {
      size_t len;
      char buffer[2048];
      clGetProgramBuildInfo(_program, _clDeviceId, CL_PROGRAM_BUILD_LOG, sizeof(buffer), buffer, &len);
      QString message = QString("SKComputeIsosurface: OpenCL Failed to build program at %1 (line %2 error: %3)").arg(__FILE__, QString::number(__LINE__), QString::fromUtf8(buffer));
      throw std::runtime_error(message.toStdString().c_str());
    }

    _kernel = clCreateKernel(_program, "ComputeEnergyGrid", &err);
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clCreateKernel failed " __FILE__ ":" STRINGIZE(__LINE__));}

    err = clGetKernelWorkGroupInfo(_kernel, _clDeviceId, CL_KERNEL_WORK_GROUP_SIZE, sizeof(size_t), &_workGroupSize, nullptr);
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clGetKernelWorkGroupInfo failed at " __FILE__ ":" STRINGIZE(__LINE__));}

    _isOpenCLReady = true;
  }
};

SKComputeEnergyGrid::~SKComputeEnergyGrid()
{
  if(_isOpenCLReady)
  {
    clReleaseKernel(_kernel);
    clReleaseProgram(_program);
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

std::vector<cl_float> SKComputeEnergyGrid::computeEnergyGrid(int3 size, double2 probeParameter,
                                        std::vector<double3> positions, std::vector<double2> potentialParameters,
                                        double3x3 unitCell, int3 numberOfReplicas,
                                        const std::vector<double4> &blockingPockets) noexcept(false)
{
  std::vector<cl_float> grid;
  if(getInstance()._isOpenCLInitialized)
  {
    grid = getInstance().computeEnergyGridGPUImplementation(size, probeParameter, positions, potentialParameters, unitCell, numberOfReplicas);
  }
  else
  {
    grid = SKComputeEnergyGrid::computeEnergyGridCPUImplementation(size, probeParameter, positions, potentialParameters, unitCell, numberOfReplicas);
  }

  if (!blockingPockets.empty())
  {
    std::vector<bool> blocked = blockedGridPoints(size, unitCell, blockingPockets);
    std::size_t count = std::min(grid.size(), blocked.size());
    for (std::size_t i = 0; i < count; ++i)
    {
      if (blocked[i])
      {
        grid[i] = std::numeric_limits<cl_float>::max();
      }
    }
  }
  return grid;
}

std::vector<cl_float> SKComputeEnergyGrid::computeEnergyGridGPUImplementation(int3 size, double2 probeParameter,
                                                                              std::vector<double3> positions, std::vector<double2> potentialParameters,
                                                                              double3x3 unitCell, int3 numberOfReplicas) noexcept(false)
{
  if (size.x <= 0 || size.y <= 0 || size.z <= 0)
  {
    return {};
  }
  if (potentialParameters.size() < positions.size())
  {
    throw std::runtime_error("SKComputeEnergyGrid: fewer potential parameters than positions");
  }
  size_t numberOfAtoms = positions.size();
  // the voxel count is widened before multiplying; the device kernel indexes the grid with a 32-bit int
  size_t temp = size_t(size.x) * size_t(size.y) * size_t(size.z);
  if (temp > size_t(std::numeric_limits<cl_int>::max()))
  {
    throw std::runtime_error("SKComputeEnergyGrid: the grid has more voxels than the device kernel can index");
  }
  cl_int err = 0;

  // a cell with no atoms in it is a field of nought everywhere (of the size of the grid, not of the padded range)
  if (numberOfAtoms == 0)
  {
    return std::vector<cl_float>(temp, 0.0f);
  }

  // make sure the the global work size is an multiple of the work group size
  // (detected on NVIDIA). A group may be of any size, not only a power of two, so the count is rounded up by
  // division: a bitmask rounds to a multiple only for a power of two, and overran the buffers otherwise.
  size_t workGroupSize = std::max<size_t>(_workGroupSize, 1);
  size_t numberOfGridPoints = ((temp + workGroupSize - 1) / workGroupSize) * workGroupSize;
  size_t global_work_size = numberOfGridPoints;

  std::vector<cl_float4> pos(numberOfAtoms);
  std::vector<cl_float> epsilon(numberOfAtoms);
  std::vector<cl_float> sigma(numberOfAtoms);

  std::vector<cl_float> outputData = std::vector<cl_float>(numberOfGridPoints);

  std::vector<cl_float4> gridPositions(numberOfGridPoints);
  std::vector<cl_float> output(numberOfGridPoints);

  double3 correction = double3(1.0/double(numberOfReplicas.x), 1.0/double(numberOfReplicas.y), 1.0/double(numberOfReplicas.z));

  // What is made on the device below is released on leaving, by a return or a throw (it was released by hand
  // at the end only, and an error on the way left it on the device).
  struct Handles
  {
    std::vector<cl_mem> made;
    cl_mem keep(cl_mem memory) { if (memory) made.push_back(memory); return memory; }
    ~Handles() { for (cl_mem memory : made) clReleaseMemObject(memory); }
  } handles;

  {
    for(size_t i=0 ; i<numberOfAtoms; i++)
    {
      double3 position = correction * positions[i];
      double2 currentPotentialParameters = potentialParameters[i];

      // fill in the Cartesian position
      pos[i] = {{cl_float(position.x),cl_float(position.y),cl_float(position.z),0.0f}};

      // use 4 x epsilon for a probe epsilon of unity
      epsilon[i] = cl_float(4.0*sqrt(currentPotentialParameters.x * probeParameter.x));

      // mixing rule for the atom and the probe
      sigma[i] = cl_float(0.5 * (currentPotentialParameters.y + probeParameter.y));
    }

    size_t index = 0;
    for(int k=0; k<size.z;k++)
    {
      for(int j=0; j<size.y; j++)
      {
        // X various the fastest (contiguous in x)
        for(int i=0 ; i<size.x;i++)
        {
          double3 position = correction * double3(double(i)/double(size.x),double(j)/double(size.y),double(k)/double(size.z));
          gridPositions[index] = {{cl_float(position.x),cl_float(position.y),cl_float(position.z),cl_float(0.0)}};
          index += 1;
        }
      }
    }

    cl_mem inputPos = handles.keep(clCreateBuffer(_clContext,  CL_MEM_READ_ONLY,  sizeof(float4) * pos.size(), nullptr, &err));
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clCreateBuffer failed " __FILE__ ":" STRINGIZE(__LINE__));}

    err = clEnqueueWriteBuffer(_clCommandQueue, inputPos, CL_TRUE, 0, sizeof(float4) * pos.size(), pos.data(), 0, nullptr, nullptr);
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clCommandQueue failed " __FILE__ ":" STRINGIZE(__LINE__));}

    cl_mem inputGridPos = handles.keep(clCreateBuffer(_clContext, CL_MEM_READ_ONLY,  sizeof(cl_float4) * gridPositions.size(), nullptr, &err));
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clCreateBuffer failed " __FILE__ ":" STRINGIZE(__LINE__));}

    err = clEnqueueWriteBuffer(_clCommandQueue, inputGridPos, CL_TRUE, 0, sizeof(cl_float4) * gridPositions.size(), gridPositions.data(), 0, nullptr, nullptr);
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clEnqueueWriteBuffer failed " __FILE__ ":" STRINGIZE(__LINE__));}

    cl_mem inputEpsilon = handles.keep(clCreateBuffer(_clContext, CL_MEM_READ_ONLY,  sizeof(cl_float) * epsilon.size(), nullptr, &err));
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clCreateBuffer failed " __FILE__ ":" STRINGIZE(__LINE__));}

    err = clEnqueueWriteBuffer(_clCommandQueue, inputEpsilon, CL_TRUE, 0, sizeof(cl_float) * epsilon.size(), epsilon.data(), 0, nullptr, nullptr);
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clEnqueueWriteBuffer failed " __FILE__ ":" STRINGIZE(__LINE__));}

    cl_mem inputSigma = handles.keep(clCreateBuffer(_clContext, CL_MEM_READ_ONLY, sizeof(cl_float) * sigma.size(), nullptr, &err));
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clCreateBuffer failed " __FILE__ ":" STRINGIZE(__LINE__));}

    err = clEnqueueWriteBuffer(_clCommandQueue, inputSigma, CL_TRUE, 0, sizeof(cl_float) * sigma.size(), sigma.data(), 0, nullptr, nullptr);
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clCommandQueue failed " __FILE__ ":" STRINGIZE(__LINE__));}

    // set work-item dimensions
    size_t totalNumberOfReplicas = size_t(numberOfReplicas.x) * size_t(numberOfReplicas.y) * size_t(numberOfReplicas.z);
    cl_int clNumberOfReplicas =  cl_int(totalNumberOfReplicas);
    std::vector<cl_float4> replicaVector(totalNumberOfReplicas);
    index = 0;
    for(int i=0; i<numberOfReplicas.x; i++)
    {
      for(int j=0; j<numberOfReplicas.y; j++)
      {
        for(int k=0; k<numberOfReplicas.z; k++)
        {
          replicaVector[index] = {
                   {cl_float(double(i)/double(numberOfReplicas.x)),
                   cl_float(double(j)/double(numberOfReplicas.y)),
                   cl_float(double(k)/double(numberOfReplicas.z)),
                   cl_float(0.0)}};
          index += 1;
        }
      }
    }

    // allocate xpos memory and queue it to the device
    cl_mem replicaCellBuffer = handles.keep(clCreateBuffer(_clContext, CL_MEM_READ_ONLY,  sizeof(cl_float4) * replicaVector.size(), nullptr, &err));
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clCreateBuffer failed " __FILE__ ":" STRINGIZE(__LINE__));}

    err = clEnqueueWriteBuffer(_clCommandQueue, replicaCellBuffer, CL_TRUE, 0, sizeof(cl_float4) * replicaVector.size(), replicaVector.data(), 0, nullptr, nullptr);
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clEnqueueWriteBuffer failed " __FILE__ ":" STRINGIZE(__LINE__));}

    // allocate memory for the output and queue it to the device
    cl_mem outputMemory = handles.keep(clCreateBuffer(_clContext, CL_MEM_READ_WRITE, sizeof(cl_float) * output.size(), nullptr, &err));
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clCreateBuffer failed " __FILE__ ":" STRINGIZE(__LINE__));}

    err = clEnqueueWriteBuffer(_clCommandQueue, outputMemory, CL_TRUE, 0, sizeof(cl_float) * output.size(), output.data(), 0, nullptr, nullptr);
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clEnqueueWriteBuffer failed " __FILE__ ":" STRINGIZE(__LINE__));}

    double3x3 replicaCell = double3x3(double(numberOfReplicas.x) * unitCell[0],
                                      double(numberOfReplicas.y) * unitCell[1],
                                      double(numberOfReplicas.z) * unitCell[2]);

    cl_float4 clCella = {{cl_float(replicaCell[0][0]), cl_float(replicaCell[1][0]), cl_float(replicaCell[2][0]), cl_float(0.0)}};
    cl_float4 clCellb = {{cl_float(replicaCell[0][1]), cl_float(replicaCell[1][1]), cl_float(replicaCell[2][1]), cl_float(0.0)}};
    cl_float4 clCellc = {{cl_float(replicaCell[0][2]), cl_float(replicaCell[1][2]), cl_float(replicaCell[2][2]), cl_float(0.0)}};

    // the ceiling an overlap is held at [K], the same on the device and on the processor
    cl_float clCeiling = cl_float(energyCeiling);
    // the points past the end of the grid are padding of the work range and are not computed
    cl_int clNumberOfPoints = cl_int(temp);

    size_t unitsOfWorkDone = 0;
    size_t sizeOfWorkBatch = 4096;
    while(unitsOfWorkDone < positions.size())
    {
      size_t numberOfAtomsPerThreadgroup = std::min(sizeOfWorkBatch, positions.size()-unitsOfWorkDone);

      cl_int startIndex = cl_int(unitsOfWorkDone);
      cl_int endIndex = cl_int(unitsOfWorkDone + numberOfAtomsPerThreadgroup);
      // the sum over all batches is held at the ceiling once, when the last batch is in
      cl_int lastBatch = (unitsOfWorkDone + sizeOfWorkBatch >= positions.size()) ? 1 : 0;
      err  = clSetKernelArg(_kernel,  0, sizeof(cl_mem), &inputPos);
      err |= clSetKernelArg(_kernel,  1, sizeof(cl_mem), &inputGridPos);
      err |= clSetKernelArg(_kernel,  2, sizeof(cl_mem), &inputEpsilon);
      err |= clSetKernelArg(_kernel,  3, sizeof(cl_mem), &inputSigma);
      err |= clSetKernelArg(_kernel,  4, sizeof(cl_mem), &replicaCellBuffer);
      err |= clSetKernelArg(_kernel,  5, sizeof(cl_mem), &outputMemory);
      err |= clSetKernelArg(_kernel,  6, sizeof(cl_int), &clNumberOfReplicas);
      err |= clSetKernelArg(_kernel,  7, sizeof(cl_float4), &clCella);
      err |= clSetKernelArg(_kernel,  8, sizeof(cl_float4), &clCellb);
      err |= clSetKernelArg(_kernel,  9, sizeof(cl_float4), &clCellc);
      err |= clSetKernelArg(_kernel,  10, sizeof(cl_int), &startIndex);
      err |= clSetKernelArg(_kernel,  11, sizeof(cl_int), &endIndex);
      err |= clSetKernelArg(_kernel,  12, sizeof(cl_float), &clCeiling);
      err |= clSetKernelArg(_kernel,  13, sizeof(cl_int), &lastBatch);
      err |= clSetKernelArg(_kernel,  14, sizeof(cl_int), &clNumberOfPoints);
      err |= clEnqueueNDRangeKernel(_clCommandQueue, _kernel, 1, nullptr, &global_work_size, &workGroupSize, 0, nullptr, nullptr);
      if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clEnqueueNDRangeKernel failed " __FILE__ ":" STRINGIZE(__LINE__));}

      clFinish(_clCommandQueue);

      unitsOfWorkDone += sizeOfWorkBatch;
    }

    // read output image using SAME size as before
    err = clEnqueueReadBuffer(_clCommandQueue, outputMemory, CL_TRUE, 0, sizeof(cl_float) * outputData.size(), outputData.data(), 0, nullptr, nullptr);
    if (err != CL_SUCCESS) {throw std::runtime_error("OpenCL clCommandQueue failed " __FILE__ ":" STRINGIZE(__LINE__));}

    clFinish(_clCommandQueue);

    outputData.resize(temp);
  }
  return outputData;
}


const char* SKComputeEnergyGrid::_energyGridKernel = R"foo(
__kernel void ComputeEnergyGrid(__global float4 *position,
                                __global float4 *gridposition,
                                __global float *epsilon,
                                __global float *sigma,
                                __global float4 *replicaCell,
                                __global float *output,
                                const int numberOfReplicas,
                                const float4 cella,
                                const float4 cellb,
                                const float4 cellc,
                                const int startIndexAtoms,
                                const int endIndexAtoms,
                                const float ceiling,
                                const int lastBatch,
                                const int numberOfPoints)
{
  int igrid = get_global_id(0);

  // the range is padded out to whole groups; a point past the end of the grid is padding
  if (igrid >= numberOfPoints) return;

  int iatom;
  float value = 0.0f;
  float4 s,t,dr,pos;

  float4 gridpos = gridposition[igrid];

  for(int j=0;j<numberOfReplicas;j++)
  {
    for( iatom = startIndexAtoms; iatom < endIndexAtoms; iatom++)
    {
      pos = position[iatom];

      dr = gridpos - pos - replicaCell[j];

      t = dr - rint(dr);

      dr.x = dot(cella,t);
      dr.y = dot(cellb,t);
      dr.z = dot(cellc,t);
      dr.w = 0.0f;

      float size = sigma[iatom];

      // A grid point can lie on an atom's centre, where the pair energy has no value. Held off zero the
      // separation gives an energy far above the ceiling, which is what the point is worth. A pair with no
      // strength is skipped outright: its bracket overflows there and nought times that is not a number.
      float rr = fmax(dot(dr,dr), 1.0e-6f);
      if (rr<12.0f*12.0f && epsilon[iatom] != 0.0f)
      {
        float temp = size*size/rr;
        float rri3 = temp * temp * temp;
        // Each term is held down before it is added, so that none overflows to something a later addition
        // would turn into a value that is not a number.
        value += min(epsilon[iatom]*(rri3*(rri3-1.0f)), ceiling);
      }
    }
  }

  // The atoms come a batch at a time and the field is their sum over all of the batches, so it is the sum
  // that is held at the ceiling, once, when the last of them is in. Holding each batch down by itself made
  // the field depend on which atoms happened to share a batch.
  float total = output[ igrid ] + value;
  output[ igrid ] = (lastBatch != 0) ? min(total, ceiling) : total;
}
)foo";

// brute-force implementation
std::vector<cl_float> SKComputeEnergyGrid::computeEnergyGridCPUImplementation(int3 size, double2 probeParameter,
                                                                              std::vector<double3> positions, std::vector<double2> potentialParameters,
                                                                              double3x3 unitCell, int3 numberOfReplicas) noexcept
{

  if (size.x <= 0 || size.y <= 0 || size.z <= 0)
  {
    return {};
  }
  // (an atom without parameters is left out rather than read past the end of them)
  size_t numberOfAtoms = std::min(positions.size(), potentialParameters.size());
  // the voxel count is widened before multiplying
  size_t temp = size_t(size.x) * size_t(size.y) * size_t(size.z);

  std::vector<cl_float> outputData = std::vector<cl_float>(temp);

  double3 correction = double3(1.0/double(numberOfReplicas.x), 1.0/double(numberOfReplicas.y), 1.0/double(numberOfReplicas.z));

  double3x3 replicaCell = double3x3(double(numberOfReplicas.x) * unitCell[0],
                                    double(numberOfReplicas.y) * unitCell[1],
                                    double(numberOfReplicas.z) * unitCell[2]);

  int totalNumberOfReplicas = numberOfReplicas.x * numberOfReplicas.y * numberOfReplicas.z;
  std::vector<double3> replicaVector(totalNumberOfReplicas);
  int index = 0;
  for(int i=0; i<numberOfReplicas.x; i++)
  {
    for(int j=0; j<numberOfReplicas.y; j++)
    {
      for(int k=0; k<numberOfReplicas.z; k++)
      {
        replicaVector[index] = double3((double(i)/double(numberOfReplicas.x)),
                                       (double(j)/double(numberOfReplicas.y)),
                                       (double(k)/double(numberOfReplicas.z)));
        index += 1;
      }
    }
  }

  for(int z=0; z<size.z;z++)
  {
    for(int y=0; y<size.y; y++)
    {
      for(int x=0 ; x<size.x; x++)
      {
        double3 gridPosition = correction * double3(double(x)/double(size.x),double(y)/double(size.y),double(z)/double(size.z));

        double value = 0.0;
        for(size_t i=0 ; i<numberOfAtoms; i++)
        {
          double3 position = correction * positions[i];
          double2 currentPotentialParameters = potentialParameters[i];

          // use 4 x epsilon for a probe epsilon of unity
          double epsilon = cl_float(4.0*sqrt(currentPotentialParameters.x * probeParameter.x));

          // mixing rule for the atom and the probe
          double sigma = cl_float(0.5 * (currentPotentialParameters.y + probeParameter.y));

          // A pair with no strength has no energy at any separation and is left out, as on the device:
          // on an atom's centre its bracket overflows and nought times that is not a number.
          if (epsilon == 0.0) continue;

          for(int j=0;j<totalNumberOfReplicas;j++)
          {
            double3 ds = gridPosition - position - replicaVector[j];
            ds.x -= std::rint(ds.x);
            ds.y -= std::rint(ds.y);
            ds.z -= std::rint(ds.z);
            double3 dr = replicaCell * ds;

            // A grid point can land on an atom's centre, where the pair energy has no value. The separation
            // is held off zero so that the sum stays a number; the point is far above the ceiling either way.
            double rr = std::max(dr.x*dr.x + dr.y*dr.y + dr.z*dr.z, 1.0e-6);
            if (rr<12.0*12.0)
            {
              double sigma2rr = sigma*sigma/rr;
              double rri3 = sigma2rr * sigma2rr * sigma2rr;
              // Each term is held down before it is added rather than the sum afterwards, so that no term
              // overflows to something a later addition would turn into a value that is not a number.
              value += std::min(epsilon*(rri3*(rri3-1.0f)), energyCeiling);
            }
          }
        }

        outputData[size_t(x) + size_t(size.x) * (size_t(y) + size_t(size.y) * size_t(z))] = cl_float(std::min(value,energyCeiling));
      }
    }
  }

  return outputData;
}
