#ifndef LAYERS_H
#define LAYERS_H

#include "tensor.h"

// Every backward adds to the grad of its inputs, given the grad of its output.
// n is the number of tokens, so buffers may be larger than the current batch.

void softmax(float *x, int size);

void linear_forward(const Tensor *x, const Tensor *w, const Tensor *b, Tensor *out, int n);
void linear_backward(Tensor *x, Tensor *w, Tensor *b, const Tensor *out, int n);

void gelu_forward(const Tensor *x, Tensor *out, int count);
void gelu_backward(Tensor *x, const Tensor *out, int count);

// In place, the mask is kept for the backward pass
void dropout_forward(float *x, float *mask, int count, float rate);
void dropout_backward(float *grad, const float *mask, int count, float rate);

typedef struct {
    Tensor scale;
    Tensor shift;
    Tensor xhat;
    Tensor inv_std;
} LayerNorm;

LayerNorm layer_norm_create(int emb_dim, int max_tokens);
void layer_norm_forward(LayerNorm *ln, const Tensor *x, Tensor *out, int n);
void layer_norm_backward(LayerNorm *ln, Tensor *x, const Tensor *out, int n);
void layer_norm_free(LayerNorm *ln);

typedef struct {
    int n_heads;
    int head_dim;
    float drop_rate;
    Tensor w_query, w_key, w_value;
    Tensor q, k, v;
    Tensor q_heads, k_heads, v_heads, context_heads;
    Tensor weights, dropped_weights, drop_mask;
} Attention;

Attention attention_create(int emb_dim, int n_heads, int context_length,
                           int max_batch, float drop_rate);
void attention_forward(Attention *att, const Tensor *x, Tensor *out,
                       int batch, int seq_len, int training);
void attention_backward(Attention *att, Tensor *x, const Tensor *out,
                        int batch, int seq_len);
void attention_free(Attention *att);

#endif
