#ifndef TENSOR_H
#define TENSOR_H

#include <stddef.h>
#include <stdint.h>

#define MAX_DIMS 4

// Flat row-major array plus the metadata needed to interpret it
typedef struct {
    float *data;
    float *grad;
    int shape[MAX_DIMS];
    int ndim;
    int size;
} Tensor;

void *checked_calloc(size_t count, size_t size);

void rng_seed(uint32_t seed);
uint32_t rng_next(void);
float rng_uniform(void);

Tensor tensor_create(const int *shape, int ndim);
void tensor_fill(Tensor *t, float value);
void tensor_fill_random(Tensor *t, float scale);
void tensor_zero_grad(Tensor *t);
void tensor_free(Tensor *t);

// out[m, n] += a[m, k] @ b[k, n]
void matmul_add(float *out, const float *a, const float *b, int m, int k, int n);
// out[k, n] += a[m, k]^T @ b[m, n]
void matmul_at_add(float *out, const float *a, const float *b, int m, int k, int n);
// out[m, n] += a[m, k] @ b[n, k]^T
void matmul_bt_add(float *out, const float *a, const float *b, int m, int k, int n);
// [a, b, c, d] -> [a, c, b, d], undone by swapping b and c in the call
void swap_middle_axes(float *out, const float *in, int a, int b, int c, int d);

#endif
