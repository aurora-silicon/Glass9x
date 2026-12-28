/* macOS host lab only. A missing GPU or failed dispatch fails the guest draw.
 * Embed the kernel at build time, with no runtime file or network access. */
#define CL_SILENCE_DEPRECATION
#include <OpenCL/opencl.h>
#include <stdio.h>
#include <string.h>
#include "g9_kernel.h"
#include "../protocol.h"

static cl_context context;
static cl_command_queue queue;
static cl_kernel kernel;
static cl_mem packet, target;

static int setup(void)
{
    cl_device_id gpu;
    char name[256] = {0};
    if (clGetDeviceIDs(NULL, CL_DEVICE_TYPE_GPU, 1, &gpu, NULL) ||
        clGetDeviceInfo(gpu, CL_DEVICE_NAME, sizeof(name), name, NULL) ||
        strncmp(name, "Apple ", 6)) return 0;
    context = clCreateContext(NULL, 1, &gpu, NULL, NULL, NULL);
    if (!context) return 0;
    queue = clCreateCommandQueue(context, gpu, CL_QUEUE_PROFILING_ENABLE, NULL);
    if (!queue) return 0;
    const char *source = (const char *)triangle_cl;
    const size_t bytes = triangle_cl_len;
    cl_program program = clCreateProgramWithSource(context, 1, &source, &bytes, NULL);
    if (!program) return 0;
    if (clBuildProgram(program, 1, &gpu, "-cl-std=CL1.2", NULL, NULL)) {
        char log[4096] = {0};
        clGetProgramBuildInfo(program, gpu, CL_PROGRAM_BUILD_LOG, sizeof(log)-1, log, NULL);
        fprintf(stderr, "[G9GPU] kernel build failed %s\n", log);
        clReleaseProgram(program);
        return 0;
    }
    kernel = clCreateKernel(program, "g9_triangle", NULL);
    clReleaseProgram(program);
    if (!kernel) return 0;
    packet = clCreateBuffer(context, CL_MEM_READ_ONLY, (G9_WORDS+G9_MAX_TEXELS)*sizeof(cl_uint), NULL, NULL);
    target = clCreateBuffer(context, CL_MEM_READ_WRITE, 2*1280*800*sizeof(cl_uint), NULL, NULL);
    if (!packet || !target) return 0;
    fprintf(stderr, "[G9GPU] device=%s\n", name);
    return 1;
}

int G9AppleDraw(const unsigned *args, unsigned width, unsigned height,
                unsigned *pixels, unsigned *depth, const unsigned *image,
                const unsigned *expected, const unsigned *expected_z)
{
    static int state;
    if (!state) state = setup() ? 1 : -1;
    if (state < 0 || !width || width > 1280 || !height || height > 800) return 0;
    const size_t group[2] = {8, 8};
    const size_t size[2] = {(width + 7u) & ~7u, (height + 7u) & ~7u};
    size_t bytes = width * height * sizeof(cl_uint);
    unsigned words = args[9]==512u ? args[2]*args[3] :
                     (args[9]&1u) ? args[19]*args[20] : 0;
    if (words>G9_MAX_TEXELS) return 0;
    cl_event event;
    if (clEnqueueWriteBuffer(queue, packet, CL_TRUE, 0, G9_WORDS*sizeof(cl_uint), args, 0, NULL, NULL) ||
        (words && clEnqueueWriteBuffer(queue, packet, CL_TRUE, G9_WORDS*sizeof(cl_uint),
                                      words*sizeof(cl_uint), image, 0, NULL, NULL)) ||
        clEnqueueWriteBuffer(queue, target, CL_TRUE, bytes, bytes, depth, 0, NULL, NULL) ||
        clEnqueueWriteBuffer(queue, target, CL_TRUE, 0, bytes, pixels, 0, NULL, NULL) ||
        clSetKernelArg(kernel, 0, sizeof(packet), &packet) ||
        clSetKernelArg(kernel, 1, sizeof(target), &target) ||
        clSetKernelArg(kernel, 2, sizeof(width), &width) ||
        clSetKernelArg(kernel, 3, sizeof(height), &height) ||
        clEnqueueNDRangeKernel(queue, kernel, 2, NULL, size, group, 0, NULL, &event)) return 0;
    cl_ulong begin = 0, end = 0;
    int ok = !clEnqueueReadBuffer(queue, target, CL_TRUE, 0, bytes, pixels, 1, &event, NULL) &&
             !clEnqueueReadBuffer(queue, target, CL_TRUE, bytes, bytes, depth, 0, NULL, NULL) &&
             !memcmp(depth, expected_z, bytes) &&
             !clGetEventProfilingInfo(event, CL_PROFILING_COMMAND_START, sizeof(begin), &begin, NULL) &&
             !clGetEventProfilingInfo(event, CL_PROFILING_COMMAND_END, sizeof(end), &end, NULL) &&
             end > begin && !memcmp(pixels, expected, bytes);
    clReleaseEvent(event);
    if (ok) fprintf(stderr, "[G9GPU] match pixels=%u ns=%llu\n", width*height,
                    (unsigned long long)(end-begin));
    else fprintf(stderr, "[G9GPU] dispatch or comparison failed\n");
    return ok;
}
