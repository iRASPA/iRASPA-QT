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

#include "skcomputevoidfraction.h"
#include <cmath>
#include <limits>
#include <algorithm>

SKComputeVoidFraction::SKComputeVoidFraction(): SKOpenCL()
{
  if(_isOpenCLInitialized)
  {
    cl_int err;
    const char* shaderSourceCode = SKComputeVoidFraction::_voidFractionKernel;
    _program = clCreateProgramWithSource(_clContext, 1, &shaderSourceCode, nullptr, &err);
    if (err != CL_SUCCESS) {throw std::runtime_error("clCreateProgramWithSource failed");}

    // Build the program executable
    err = clBuildProgram(_program, 0, nullptr, nullptr, nullptr, nullptr);
    if (err != CL_SUCCESS) {throw std::runtime_error("clBuildProgram failed");}

    _kernel = clCreateKernel(_program, "ComputeVoidFraction", &err);
    if (err != CL_SUCCESS) {throw std::runtime_error("clCreateKernel failed");}

    err = clGetKernelWorkGroupInfo(_kernel, _clDeviceId, CL_KERNEL_WORK_GROUP_SIZE, sizeof(size_t), &_workGroupSize, nullptr);
    if (err != CL_SUCCESS) {throw std::runtime_error("clGetKernelWorkGroupInfo failed");}

    _isOpenCLReady = true;
  }
};

double SKComputeVoidFraction::ComputeVoidFraction(std::vector<cl_float> *voxels, const std::vector<bool> *blocked)
{
  if (!voxels || voxels->empty()) return 0.0;
  std::vector<cl_float> modifiedVoxels;
  std::vector<cl_float> *targetVoxels = voxels;
  if (blocked && !blocked->empty())
  {
    modifiedVoxels = *voxels;
    std::size_t count = std::min(modifiedVoxels.size(), blocked->size());
    for (std::size_t i = 0; i < count; ++i)
    {
      if ((*blocked)[i])
      {
        modifiedVoxels[i] = std::numeric_limits<cl_float>::max();
      }
    }
    targetVoxels = &modifiedVoxels;
  }
  if (getInstance()._isOpenCLInitialized && getInstance()._isOpenCLReady)
  {
    try
    {
      return getInstance().ComputeVoidFractionImpl(targetVoxels);
    }
    catch (...)
    {
      return ComputeVoidFractionCPUImplementation(targetVoxels);
    }
  }
  return ComputeVoidFractionCPUImplementation(targetVoxels);
}

namespace
{
// Each Boltzmann weight is held below e^700 (a well deeper than 700 kT is no real framework), which is also
// where exp overflows in double precision.
constexpr double exponentCeiling = 700.0;
constexpr double beta = 1.0 / 298.0;
}

double SKComputeVoidFraction::ComputeVoidFractionCPUImplementation(std::vector<cl_float> *voxels)
{
  if (!voxels || voxels->empty()) return 0.0;
  double sum = 0.0;
  for (cl_float v : *voxels)
  {
    // held below the overflow of exp
    sum += std::exp(std::min(-beta * double(v), exponentCeiling));
  }
  return sum / double(voxels->size());
}

double SKComputeVoidFraction::ComputeVoidFractionImpl(std::vector<cl_float> *voxels)
{
  cl_int err;

  if(!_isOpenCLInitialized) {throw std::runtime_error("OpenCL voidfraction: OpenCL not available");}

  if(!_isOpenCLReady) {throw std::runtime_error("OpenCL voidfraction: OpenCL not ready");}

  if (!voxels || voxels->empty()) return 0.0;

  // make sure the the global work size is an multiple of the work group size. A group may be of any size,
  // not only a power of two, so the count is rounded up by division: a bitmask rounds to a multiple only for
  // a power of two.
  size_t temp = voxels->size();
  // the device kernel indexes the grid with a 32-bit int
  if (temp > size_t(std::numeric_limits<cl_int>::max()))
  {
    throw std::runtime_error("SKComputeVoidFraction: the grid has more voxels than the device kernel can index");
  }
  size_t workGroupSize = std::max<size_t>(_workGroupSize, 1);
  size_t numberOfGridPoints = ((temp + workGroupSize - 1) / workGroupSize) * workGroupSize;
  size_t global_work_size = numberOfGridPoints;

  // What is made on the device below is released on leaving, by a return or a throw.
  struct Handles
  {
    std::vector<cl_mem> made;
    cl_mem keep(cl_mem memory) { if (memory) made.push_back(memory); return memory; }
    ~Handles() { for (cl_mem memory : made) clReleaseMemObject(memory); }
  } handles;

  // Transfer dataset to device
  cl_mem rawData = handles.keep(clCreateBuffer(_clContext,  CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,  sizeof(cl_float) * voxels->size(), voxels->data(), &err));
  if (err != CL_SUCCESS) {throw std::runtime_error("SKComputeVoidFraction: error in clCreateBuffer");}

  size_t nWorkGroups = numberOfGridPoints/workGroupSize;

  // Every group writes its partial sum here and nothing is sent down beforehand, so the buffer is the
  // kernel's to write and starts empty.
  std::vector<float> sumReduction(nWorkGroups, 0.0f);
  cl_mem reductionBuffer = handles.keep(clCreateBuffer(_clContext, CL_MEM_WRITE_ONLY, nWorkGroups*sizeof(float), nullptr, &err));
  if (err != CL_SUCCESS) {throw std::runtime_error("SKComputeVoidFraction: error in clCreateBuffer");}

  // Each weight is held below e^700, as on the CPU, and not below e^80: a float holds no more than e^88.7, so
  // a field whose deepest point is beyond e^80 has its weights summed relative to that point, e^(-beta U - shift),
  // and the shift put back in double precision at the end. Where no point is that deep the shift is nought
  // and the weights are what they always were.
  double largestExponent = 0.0;
  for (cl_float v : *voxels)
  {
    const double exponent = -beta * double(v);
    if (std::isfinite(exponent)) largestExponent = std::max(largestExponent, exponent);
  }
  const double logShift = largestExponent > 80.0 ? std::min(largestExponent, exponentCeiling) : 0.0;
  cl_int clNumberOfPoints = cl_int(temp);
  cl_float clExponentCeiling = cl_float(exponentCeiling);
  cl_float clLogShift = cl_float(logShift);

  // Set the arguments of the kernel
  err  = clSetKernelArg(_kernel, 0, sizeof(cl_mem), &rawData);
  err |= clSetKernelArg(_kernel, 1, sizeof(cl_mem), &reductionBuffer);
  err |= clSetKernelArg(_kernel, 2, workGroupSize*sizeof(cl_float),nullptr);
  err |= clSetKernelArg(_kernel, 3, sizeof(cl_int), &clNumberOfPoints);
  err |= clSetKernelArg(_kernel, 4, sizeof(cl_float), &clExponentCeiling);
  err |= clSetKernelArg(_kernel, 5, sizeof(cl_float), &clLogShift);
  if (err != CL_SUCCESS) {throw std::runtime_error("SKComputeVoidFraction: error in clSetKernelArg");}

  // Execute kernel code
  err = clEnqueueNDRangeKernel(_clCommandQueue, _kernel, 1, nullptr, &global_work_size, &workGroupSize, 0, nullptr, nullptr);
  if (err != CL_SUCCESS) {throw std::runtime_error("SKComputeVoidFraction: error in clEnqueueNDRangeKernel");}

  // Read the buffer back to the array
  err = clEnqueueReadBuffer(_clCommandQueue, reductionBuffer, CL_TRUE, 0, nWorkGroups*sizeof(float), sumReduction.data(), 0, nullptr, nullptr);
  if (err != CL_SUCCESS) {throw std::runtime_error("SKComputeVoidFraction: error in clEnqueueReadBuffer");}

  clFinish(_clCommandQueue);

  // Final summation with CPU
  double fraction = 0.0;
  for (size_t i=0; i<nWorkGroups; i++)
    fraction += double(sumReduction[i]);

  // The average is over the points of the grid, whatever its size, and the shift is put back on the average
  // (at most e^700) and not on the sum, which could pass what a double holds.
  return (fraction/double(temp)) * std::exp(logShift);
}


const char* SKComputeVoidFraction::_voidFractionKernel = R"foo(
__kernel void ComputeVoidFraction (__global const float *input,
                           __global float *partialSums,
                           __local float *localSums,
                           const int numberOfPoints,
                           const float exponentCeiling,
                           const float logShift)
{
   size_t local_id = get_local_id(0);
   size_t global_id = get_global_id(0);
   size_t group_size = get_local_size(0);
   size_t group_id = get_group_id(0);

   // Copy from global memory to local memory. The range is padded out to whole groups; a point past the
   // end of the grid is padding and weighs nothing (it was read past the end of the input).
   // The weight is held below e^exponentCeiling and taken relative to e^logShift, the deepest point of the
   // field when that is beyond e^80: in single precision exp overflows past 88.7.
   localSums[local_id] = global_id < (size_t)numberOfPoints
                             ? exp(fmin(-(1.0f/298.0f)*input[global_id], exponentCeiling) - logShift) : 0.0f;

   // Fold the upper part of what is left onto the lower, until one sum is left. A group may be of any size,
   // so the part kept is the larger half, and the one in the middle of an odd count stays where it is to be
   // folded the next time round. Halving the size and adding element for element only reaches every element
   // when the size is a power of two.
   for (size_t left = group_size; left > 1; )
   {
      // Waiting for each addition into the given workgroup
      barrier(CLK_LOCAL_MEM_FENCE);

      size_t kept = (left + 1) / 2;
      if (local_id + kept < left)
        localSums[local_id] += localSums[local_id + kept];
      left = kept;
   }

   // Write result into partialSums[nWorkGroups]
   if (local_id == 0)
     partialSums[group_id] = localSums[0];
}
)foo";
