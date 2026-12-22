#include "tensor.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLOCK 256

static uint32_t rng_state = 42;

void *checked_calloc(size_t count, size_t size) {
    void *ptr = calloc(count ? count : 1, size);
    if (!ptr) {
        fprintf(stderr, "error: out of memory\n");
        exit(EXIT_FAILURE);
    }
    return ptr;
}

void rng_seed(uint32_t seed) {
    rng_state = seed ? seed : 1;
}

// xorshift32, so that runs are reproducible across platforms
uint32_t rng_next(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

// Uniform in [0, 1)
float rng_uniform(void) {
    return (float)(rng_next() >> 8) / (float)(1 << 24);
}

Tensor tensor_create(const int *shape, int ndim) {
    Tensor t = {.ndim = ndim, .size = 1};
    for (int i = 0; i < ndim; i++) {
        t.shape[i] = shape[i];
        t.size *= shape[i];
    }
    t.data = checked_calloc(t.size, sizeof(float));
    t.grad = checked_calloc(t.size, sizeof(float));
    return t;
}

void tensor_fill(Tensor *t, float value) {
    for (int i = 0; i < t->size; i++) t->data[i] = value;
}

// Uniform in [-scale, scale)
void tensor_fill_random(Tensor *t, float scale) {
    for (int i = 0; i < t->size; i++) {
        t->data[i] = scale * (2.0f * rng_uniform() - 1.0f);
    }
}

void tensor_zero_grad(Tensor *t) {
    memset(t->grad, 0, t->size * sizeof(float));
}

void tensor_free(Tensor *t) {
    free(t->data);
    free(t->grad);
    *t = (Tensor){0};
}

static float *transposed(const float *a, int rows, int cols) {
    float *out = checked_calloc((size_t)rows * cols, sizeof(float));
    for (int i = 0; i < rows; i++) {
        for (int j = 0; j < cols; j++) out[j * rows + i] = a[i * cols + j];
    }
    return out;
}

// Adds eight rows of b at a time, in column blocks that fit into the cache
void matmul_add(float *restrict out, const float *restrict a,
                const float *restrict b, int m, int k, int n) {
    for (int start = 0; start < n; start += BLOCK) {
        const int width = n - start < BLOCK ? n - start : BLOCK;
        for (int i = 0; i < m; i++) {
            float *restrict row = out + (size_t)i * n + start;
            const float *coef = a + (size_t)i * k;
            int p = 0;
            for (; p + 8 <= k; p += 8) {
                const float *c = coef + p;
                const float *r = b + (size_t)p * n + start;
                for (int j = 0; j < width; j++) {
                    row[j] += c[0] * r[j] + c[1] * r[j + n]
                            + c[2] * r[j + 2 * n] + c[3] * r[j + 3 * n]
                            + c[4] * r[j + 4 * n] + c[5] * r[j + 5 * n]
                            + c[6] * r[j + 6 * n] + c[7] * r[j + 7 * n];
                }
            }
            for (; p < k; p++) {
                const float *r = b + (size_t)p * n + start;
                for (int j = 0; j < width; j++) row[j] += coef[p] * r[j];
            }
        }
    }
}

void matmul_at_add(float *out, const float *a, const float *b, int m, int k, int n) {
    float *a_t = transposed(a, m, k);
    matmul_add(out, a_t, b, k, m, n);
    free(a_t);
}

void matmul_bt_add(float *out, const float *a, const float *b, int m, int k, int n) {
    float *b_t = transposed(b, n, k);
    matmul_add(out, a, b_t, m, k, n);
    free(b_t);
}

void swap_middle_axes(float *out, const float *in, int a, int b, int c, int d) {
    for (int i = 0; i < a; i++) {
        for (int j = 0; j < b; j++) {
            for (int l = 0; l < c; l++) {
                memcpy(out + (size_t)((i * c + l) * b + j) * d,
                       in + (size_t)((i * b + j) * c + l) * d, d * sizeof(float));
            }
        }
    }
}
