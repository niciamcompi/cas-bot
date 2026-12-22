#include "layers.h"

#include <math.h>
#include <string.h>

#define SQRT_2_OVER_PI 0.79788456f
#define GELU_CUBIC 0.044715f
#define NORM_EPS 1e-5f
#define INIT_SCALE 0.02f

// Subtracting the maximum changes nothing mathematically but avoids overflow
void softmax(float *x, int size) {
    float max = x[0];
    for (int i = 1; i < size; i++) max = fmaxf(max, x[i]);
    float sum = 0.0f;
    for (int i = 0; i < size; i++) {
        x[i] = expf(x[i] - max);
        sum += x[i];
    }
    for (int i = 0; i < size; i++) x[i] /= sum;
}

void linear_forward(const Tensor *x, const Tensor *w, const Tensor *b, Tensor *out, int n) {
    const int in_dim = w->shape[0];
    const int out_dim = w->shape[1];
    memset(out->data, 0, (size_t)n * out_dim * sizeof(float));
    matmul_add(out->data, x->data, w->data, n, in_dim, out_dim);
    if (!b) return;
    for (int i = 0; i < n; i++) {
        for (int d = 0; d < out_dim; d++) out->data[i * out_dim + d] += b->data[d];
    }
}

void linear_backward(Tensor *x, Tensor *w, Tensor *b, const Tensor *out, int n) {
    const int in_dim = w->shape[0];
    const int out_dim = w->shape[1];
    matmul_bt_add(x->grad, out->grad, w->data, n, out_dim, in_dim);
    matmul_at_add(w->grad, x->data, out->grad, n, in_dim, out_dim);
    if (!b) return;
    for (int i = 0; i < n; i++) {
        for (int d = 0; d < out_dim; d++) b->grad[d] += out->grad[i * out_dim + d];
    }
}

// Tanh approximation of x * Phi(x)
void gelu_forward(const Tensor *x, Tensor *out, int count) {
    for (int i = 0; i < count; i++) {
        const float v = x->data[i];
        const float t = tanhf(SQRT_2_OVER_PI * (v + GELU_CUBIC * v * v * v));
        out->data[i] = 0.5f * v * (1.0f + t);
    }
}

void gelu_backward(Tensor *x, const Tensor *out, int count) {
    for (int i = 0; i < count; i++) {
        const float v = x->data[i];
        const float t = tanhf(SQRT_2_OVER_PI * (v + GELU_CUBIC * v * v * v));
        const float inner = SQRT_2_OVER_PI * (1.0f + 3.0f * GELU_CUBIC * v * v);
        x->grad[i] += out->grad[i]
                    * 0.5f * ((1.0f + t) + v * (1.0f - t * t) * inner);
    }
}

// Survivors are scaled up, so the expected value stays the same
void dropout_forward(float *x, float *mask, int count, float rate) {
    if (rate <= 0.0f) return;
    for (int i = 0; i < count; i++) {
        mask[i] = rng_uniform() >= rate ? 1.0f / (1.0f - rate) : 0.0f;
        x[i] *= mask[i];
    }
}

void dropout_backward(float *grad, const float *mask, int count, float rate) {
    if (rate <= 0.0f) return;
    for (int i = 0; i < count; i++) grad[i] *= mask[i];
}

LayerNorm layer_norm_create(int emb_dim, int max_tokens) {
    LayerNorm ln = {
        .scale = tensor_create((int[]){emb_dim}, 1),
        .shift = tensor_create((int[]){emb_dim}, 1),
        .xhat = tensor_create((int[]){max_tokens, emb_dim}, 2),
        .inv_std = tensor_create((int[]){max_tokens}, 1),
    };
    tensor_fill(&ln.scale, 1.0f);
    return ln;
}

void layer_norm_forward(LayerNorm *ln, const Tensor *x, Tensor *out, int n) {
    const int dim = ln->scale.size;
    for (int i = 0; i < n; i++) {
        const float *in = x->data + i * dim;
        float *xhat = ln->xhat.data + i * dim;
        float mean = 0.0f;
        float var = 0.0f;
        for (int d = 0; d < dim; d++) mean += in[d];
        mean /= dim;
        for (int d = 0; d < dim; d++) var += (in[d] - mean) * (in[d] - mean);
        var /= dim;
        ln->inv_std.data[i] = 1.0f / sqrtf(var + NORM_EPS);
        for (int d = 0; d < dim; d++) {
            xhat[d] = (in[d] - mean) * ln->inv_std.data[i];
            out->data[i * dim + d] = ln->scale.data[d] * xhat[d] + ln->shift.data[d];
        }
    }
}

void layer_norm_backward(LayerNorm *ln, Tensor *x, const Tensor *out, int n) {
    const int dim = ln->scale.size;
    for (int i = 0; i < n; i++) {
        const float *g = out->grad + i * dim;
        const float *xhat = ln->xhat.data + i * dim;
        float mean_g = 0.0f;
        float mean_gx = 0.0f;
        for (int d = 0; d < dim; d++) {
            ln->scale.grad[d] += g[d] * xhat[d];
            ln->shift.grad[d] += g[d];
            mean_g += g[d] * ln->scale.data[d] / dim;
            mean_gx += g[d] * ln->scale.data[d] * xhat[d] / dim;
        }
        // The mean and the variance depend on x as well
        for (int d = 0; d < dim; d++) {
            x->grad[i * dim + d] += ln->inv_std.data[i]
                * (g[d] * ln->scale.data[d] - mean_g - xhat[d] * mean_gx);
        }
    }
}

void layer_norm_free(LayerNorm *ln) {
    tensor_free(&ln->scale);
    tensor_free(&ln->shift);
    tensor_free(&ln->xhat);
    tensor_free(&ln->inv_std);
}

Attention attention_create(int emb_dim, int n_heads, int context_length,
                           int max_batch, float drop_rate) {
    const int head_dim = emb_dim / n_heads;
    const int w_shape[] = {emb_dim, emb_dim};
    const int flat_shape[] = {max_batch * context_length, emb_dim};
    const int head_shape[] = {max_batch, n_heads, context_length, head_dim};
    const int score_shape[] = {max_batch, n_heads, context_length, context_length};
    Attention att = {
        .n_heads = n_heads,
        .head_dim = head_dim,
        .drop_rate = drop_rate,
        .w_query = tensor_create(w_shape, 2),
        .w_key = tensor_create(w_shape, 2),
        .w_value = tensor_create(w_shape, 2),
        .q = tensor_create(flat_shape, 2),
        .k = tensor_create(flat_shape, 2),
        .v = tensor_create(flat_shape, 2),
        .q_heads = tensor_create(head_shape, 4),
        .k_heads = tensor_create(head_shape, 4),
        .v_heads = tensor_create(head_shape, 4),
        .context_heads = tensor_create(head_shape, 4),
        .weights = tensor_create(score_shape, 4),
        .dropped_weights = tensor_create(score_shape, 4),
        .drop_mask = tensor_create(score_shape, 4),
    };
    tensor_fill_random(&att.w_query, INIT_SCALE);
    tensor_fill_random(&att.w_key, INIT_SCALE);
    tensor_fill_random(&att.w_value, INIT_SCALE);
    return att;
}

void attention_forward(Attention *att, const Tensor *x, Tensor *out,
                       int batch, int seq_len, int training) {
    const int heads = att->n_heads;
    const int dim = att->head_dim;
    const int n = batch * seq_len;
    const int num_scores = batch * heads * seq_len * seq_len;
    const float scale = 1.0f / sqrtf((float)dim);

    linear_forward(x, &att->w_query, NULL, &att->q, n);
    linear_forward(x, &att->w_key, NULL, &att->k, n);
    linear_forward(x, &att->w_value, NULL, &att->v, n);
    // One projection covers all heads: [B, T, H, D] -> [B, H, T, D]
    swap_middle_axes(att->q_heads.data, att->q.data, batch, seq_len, heads, dim);
    swap_middle_axes(att->k_heads.data, att->k.data, batch, seq_len, heads, dim);
    swap_middle_axes(att->v_heads.data, att->v.data, batch, seq_len, heads, dim);

    memset(att->weights.data, 0, num_scores * sizeof(float));
    for (int h = 0; h < batch * heads; h++) {
        const int offset = h * seq_len * dim;
        float *scores = att->weights.data + h * seq_len * seq_len;
        matmul_bt_add(scores, att->q_heads.data + offset, att->k_heads.data + offset,
                      seq_len, dim, seq_len);
        for (int query = 0; query < seq_len; query++) {
            float *row = scores + query * seq_len;
            // Causal mask: exp(-inf) = 0, so the future gets no weight
            for (int key = 0; key < seq_len; key++) {
                row[key] = key > query ? -INFINITY : row[key] * scale;
            }
            softmax(row, seq_len);
        }
    }
    memcpy(att->dropped_weights.data, att->weights.data, num_scores * sizeof(float));
    if (training) {
        dropout_forward(att->dropped_weights.data, att->drop_mask.data,
                        num_scores, att->drop_rate);
    }

    memset(att->context_heads.data, 0, (size_t)n * heads * dim * sizeof(float));
    for (int h = 0; h < batch * heads; h++) {
        const int offset = h * seq_len * dim;
        matmul_add(att->context_heads.data + offset,
                   att->dropped_weights.data + h * seq_len * seq_len,
                   att->v_heads.data + offset, seq_len, seq_len, dim);
    }
    swap_middle_axes(out->data, att->context_heads.data, batch, heads, seq_len, dim);
}

void attention_backward(Attention *att, Tensor *x, const Tensor *out,
                        int batch, int seq_len) {
    const int heads = att->n_heads;
    const int dim = att->head_dim;
    const int n = batch * seq_len;
    const int num_scores = batch * heads * seq_len * seq_len;
    const float scale = 1.0f / sqrtf((float)dim);
    Tensor *flat[] = {&att->q, &att->k, &att->v};
    Tensor *split[] = {&att->q_heads, &att->k_heads, &att->v_heads};
    Tensor *w[] = {&att->w_query, &att->w_key, &att->w_value};

    swap_middle_axes(att->context_heads.grad, out->grad, batch, seq_len, heads, dim);
    for (int i = 0; i < 3; i++) tensor_zero_grad(split[i]);
    tensor_zero_grad(&att->weights);

    for (int h = 0; h < batch * heads; h++) {
        const int offset = h * seq_len * dim;
        const int score_offset = h * seq_len * seq_len;
        const float *context_grad = att->context_heads.grad + offset;
        matmul_at_add(att->v_heads.grad + offset,
                      att->dropped_weights.data + score_offset, context_grad,
                      seq_len, seq_len, dim);
        matmul_bt_add(att->weights.grad + score_offset, context_grad,
                      att->v_heads.data + offset, seq_len, dim, seq_len);
    }
    dropout_backward(att->weights.grad, att->drop_mask.data, num_scores, att->drop_rate);

    for (int h = 0; h < batch * heads; h++) {
        const int offset = h * seq_len * dim;
        float *grad = att->weights.grad + h * seq_len * seq_len;
        const float *weights = att->weights.data + h * seq_len * seq_len;
        // Weight grads become score grads: softmax Jacobian, then the scale
        for (int query = 0; query < seq_len; query++) {
            float *g = grad + query * seq_len;
            const float *p = weights + query * seq_len;
            float expected = 0.0f;
            for (int key = 0; key <= query; key++) expected += p[key] * g[key];
            for (int key = 0; key < seq_len; key++) {
                g[key] = scale * p[key] * (g[key] - expected);
            }
        }
        matmul_add(att->q_heads.grad + offset, grad, att->k_heads.data + offset,
                   seq_len, seq_len, dim);
        matmul_at_add(att->k_heads.grad + offset, grad, att->q_heads.data + offset,
                      seq_len, seq_len, dim);
    }
    for (int i = 0; i < 3; i++) {
        swap_middle_axes(flat[i]->grad, split[i]->grad, batch, heads, seq_len, dim);
        linear_backward(x, w[i], NULL, flat[i], n);
    }
}

void attention_free(Attention *att) {
    Tensor *tensors[] = {
        &att->w_query, &att->w_key, &att->w_value, &att->q, &att->k, &att->v,
        &att->q_heads, &att->k_heads, &att->v_heads, &att->context_heads,
        &att->weights, &att->dropped_weights, &att->drop_mask,
    };
    for (size_t i = 0; i < sizeof(tensors) / sizeof(*tensors); i++) tensor_free(tensors[i]);
}
