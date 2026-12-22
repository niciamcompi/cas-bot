#include "model.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INIT_SCALE 0.02f
#define FFN_FACTOR 4
#define PARAMS_PER_BLOCK 11
#define PARAMS_OUTSIDE_BLOCKS 5

static void block_init(Block *block, GPTConfig cfg, int max_batch) {
    const int n = max_batch * cfg.context_length;
    const int wide_dim = FFN_FACTOR * cfg.emb_dim;
    const int narrow[] = {n, cfg.emb_dim};
    const int wide[] = {n, wide_dim};
    *block = (Block){
        .ln1 = layer_norm_create(cfg.emb_dim, n),
        .ln2 = layer_norm_create(cfg.emb_dim, n),
        .att = attention_create(cfg.emb_dim, cfg.n_heads, cfg.context_length,
                                max_batch, cfg.drop_rate),
        .lin1 = tensor_create((int[]){cfg.emb_dim, wide_dim}, 2),
        .b1 = tensor_create((int[]){wide_dim}, 1),
        .lin2 = tensor_create((int[]){wide_dim, cfg.emb_dim}, 2),
        .b2 = tensor_create((int[]){cfg.emb_dim}, 1),
        .x = tensor_create(narrow, 2),
        .normed1 = tensor_create(narrow, 2),
        .att_out = tensor_create(narrow, 2),
        .att_mask = tensor_create(narrow, 2),
        .mid = tensor_create(narrow, 2),
        .normed2 = tensor_create(narrow, 2),
        .hidden = tensor_create(wide, 2),
        .activated = tensor_create(wide, 2),
        .ffn_out = tensor_create(narrow, 2),
        .ffn_mask = tensor_create(narrow, 2),
    };
    tensor_fill_random(&block->lin1, INIT_SCALE);
    tensor_fill_random(&block->lin2, INIT_SCALE);
}

GPTModel *gpt_create(GPTConfig cfg, int max_batch) {
    if (cfg.emb_dim % cfg.n_heads != 0) {
        fprintf(stderr, "error: emb_dim must be divisible by n_heads\n");
        exit(EXIT_FAILURE);
    }
    const int n = max_batch * cfg.context_length;
    const int narrow[] = {n, cfg.emb_dim};
    GPTModel *model = checked_calloc(1, sizeof(GPTModel));
    *model = (GPTModel){
        .cfg = cfg,
        .max_batch = max_batch,
        .tok_emb = tensor_create((int[]){cfg.vocab_size, cfg.emb_dim}, 2),
        .pos_emb = tensor_create((int[]){cfg.context_length, cfg.emb_dim}, 2),
        .out_head = tensor_create((int[]){cfg.emb_dim, cfg.vocab_size}, 2),
        .blocks = checked_calloc(cfg.n_layers, sizeof(Block)),
        .final_norm = layer_norm_create(cfg.emb_dim, n),
        .emb_mask = tensor_create(narrow, 2),
        .last = tensor_create(narrow, 2),
        .normed = tensor_create(narrow, 2),
        .logits = tensor_create((int[]){n, cfg.vocab_size}, 2),
        .num_params = PARAMS_PER_BLOCK * cfg.n_layers + PARAMS_OUTSIDE_BLOCKS,
    };
    tensor_fill_random(&model->tok_emb, INIT_SCALE);
    tensor_fill_random(&model->pos_emb, INIT_SCALE);
    tensor_fill_random(&model->out_head, INIT_SCALE);

    // This order also defines the layout of the weight file
    model->params = checked_calloc(model->num_params, sizeof(Tensor *));
    Tensor **next = model->params;
    *next++ = &model->tok_emb;
    *next++ = &model->pos_emb;
    for (int i = 0; i < cfg.n_layers; i++) {
        Block *b = &model->blocks[i];
        block_init(b, cfg, max_batch);
        Tensor *params[PARAMS_PER_BLOCK] = {
            &b->att.w_query, &b->att.w_key, &b->att.w_value,
            &b->lin1, &b->b1, &b->lin2, &b->b2,
            &b->ln1.scale, &b->ln1.shift, &b->ln2.scale, &b->ln2.shift,
        };
        memcpy(next, params, sizeof(params));
        next += PARAMS_PER_BLOCK;
    }
    *next++ = &model->final_norm.scale;
    *next++ = &model->final_norm.shift;
    *next++ = &model->out_head;
    return model;
}

void gpt_free(GPTModel *model) {
    for (int i = 0; i < model->cfg.n_layers; i++) {
        Block *b = &model->blocks[i];
        Tensor *tensors[] = {
            &b->lin1, &b->b1, &b->lin2, &b->b2, &b->x, &b->normed1, &b->att_out,
            &b->att_mask, &b->mid, &b->normed2, &b->hidden, &b->activated,
            &b->ffn_out, &b->ffn_mask,
        };
        for (size_t t = 0; t < sizeof(tensors) / sizeof(*tensors); t++) {
            tensor_free(tensors[t]);
        }
        layer_norm_free(&b->ln1);
        layer_norm_free(&b->ln2);
        attention_free(&b->att);
    }
    Tensor *tensors[] = {
        &model->tok_emb, &model->pos_emb, &model->out_head, &model->emb_mask,
        &model->last, &model->normed, &model->logits,
    };
    for (size_t t = 0; t < sizeof(tensors) / sizeof(*tensors); t++) tensor_free(tensors[t]);
    layer_norm_free(&model->final_norm);
    free(model->blocks);
    free(model->params);
    free(model);
}

int gpt_count_params(const GPTModel *model) {
    int total = 0;
    for (int i = 0; i < model->num_params; i++) total += model->params[i]->size;
    return total;
}

// Output of block i, which is the input of block i + 1
static Tensor *block_output(GPTModel *model, int i) {
    return i + 1 < model->cfg.n_layers ? &model->blocks[i + 1].x : &model->last;
}

static void add(float *out, const float *a, const float *b, int count) {
    for (int i = 0; i < count; i++) out[i] = a[i] + b[i];
}

static void block_forward(Block *b, Tensor *out, int batch, int seq_len,
                          int training, float drop_rate) {
    const int n = batch * seq_len;
    const int count = n * b->b2.size;
    const float rate = training ? drop_rate : 0.0f;

    layer_norm_forward(&b->ln1, &b->x, &b->normed1, n);
    attention_forward(&b->att, &b->normed1, &b->att_out, batch, seq_len, training);
    dropout_forward(b->att_out.data, b->att_mask.data, count, rate);
    add(b->mid.data, b->x.data, b->att_out.data, count);

    layer_norm_forward(&b->ln2, &b->mid, &b->normed2, n);
    linear_forward(&b->normed2, &b->lin1, &b->b1, &b->hidden, n);
    gelu_forward(&b->hidden, &b->activated, n * b->b1.size);
    linear_forward(&b->activated, &b->lin2, &b->b2, &b->ffn_out, n);
    dropout_forward(b->ffn_out.data, b->ffn_mask.data, count, rate);
    add(out->data, b->mid.data, b->ffn_out.data, count);
}

static void block_backward(Block *b, const Tensor *out, int batch, int seq_len,
                           float drop_rate) {
    const int n = batch * seq_len;
    const int count = n * b->b2.size;
    Tensor *fresh[] = {&b->normed1, &b->normed2, &b->hidden, &b->activated};
    for (int i = 0; i < 4; i++) tensor_zero_grad(fresh[i]);

    // The shortcut passes the gradient on unchanged
    memcpy(b->mid.grad, out->grad, count * sizeof(float));
    memcpy(b->ffn_out.grad, out->grad, count * sizeof(float));
    dropout_backward(b->ffn_out.grad, b->ffn_mask.data, count, drop_rate);
    linear_backward(&b->activated, &b->lin2, &b->b2, &b->ffn_out, n);
    gelu_backward(&b->hidden, &b->activated, n * b->b1.size);
    linear_backward(&b->normed2, &b->lin1, &b->b1, &b->hidden, n);
    layer_norm_backward(&b->ln2, &b->mid, &b->normed2, n);

    memcpy(b->x.grad, b->mid.grad, count * sizeof(float));
    memcpy(b->att_out.grad, b->mid.grad, count * sizeof(float));
    dropout_backward(b->att_out.grad, b->att_mask.data, count, drop_rate);
    attention_backward(&b->att, &b->normed1, &b->att_out, batch, seq_len);
    layer_norm_backward(&b->ln1, &b->x, &b->normed1, n);
}

void gpt_forward(GPTModel *model, const int *inputs, int batch, int seq_len, int training) {
    const int dim = model->cfg.emb_dim;
    const int n = batch * seq_len;
    float *x = model->blocks[0].x.data;
    for (int i = 0; i < n; i++) {
        add(x + i * dim, model->tok_emb.data + inputs[i] * dim,
            model->pos_emb.data + (i % seq_len) * dim, dim);
    }
    dropout_forward(x, model->emb_mask.data, n * dim,
                    training ? model->cfg.drop_rate : 0.0f);
    for (int i = 0; i < model->cfg.n_layers; i++) {
        block_forward(&model->blocks[i], block_output(model, i), batch, seq_len,
                      training, model->cfg.drop_rate);
    }
    layer_norm_forward(&model->final_norm, &model->last, &model->normed, n);
    linear_forward(&model->normed, &model->out_head, NULL, &model->logits, n);
}

float gpt_loss(GPTModel *model, const int *targets, int num_tokens, int with_grad) {
    const int vocab = model->cfg.vocab_size;
    double total = 0.0;
    for (int i = 0; i < num_tokens; i++) {
        const float *logits = model->logits.data + (size_t)i * vocab;
        float *probs = model->logits.grad + (size_t)i * vocab;
        memcpy(probs, logits, vocab * sizeof(float));
        softmax(probs, vocab);
        total -= logf(fmaxf(probs[targets[i]], 1e-30f));
        if (!with_grad) continue;
        // Gradient of softmax plus cross entropy: probabilities minus one-hot
        probs[targets[i]] -= 1.0f;
        for (int d = 0; d < vocab; d++) probs[d] /= num_tokens;
    }
    return (float)(total / num_tokens);
}

void gpt_backward(GPTModel *model, const int *inputs, int batch, int seq_len) {
    const int dim = model->cfg.emb_dim;
    const int n = batch * seq_len;
    tensor_zero_grad(&model->normed);
    tensor_zero_grad(&model->last);
    linear_backward(&model->normed, &model->out_head, NULL, &model->logits, n);
    layer_norm_backward(&model->final_norm, &model->last, &model->normed, n);
    for (int i = model->cfg.n_layers - 1; i >= 0; i--) {
        block_backward(&model->blocks[i], block_output(model, i), batch, seq_len,
                       model->cfg.drop_rate);
    }
    float *grad = model->blocks[0].x.grad;
    dropout_backward(grad, model->emb_mask.data, n * dim, model->cfg.drop_rate);
    for (int i = 0; i < n; i++) {
        float *tok_grad = model->tok_emb.grad + inputs[i] * dim;
        float *pos_grad = model->pos_emb.grad + (i % seq_len) * dim;
        add(tok_grad, tok_grad, grad + i * dim, dim);
        add(pos_grad, pos_grad, grad + i * dim, dim);
    }
}

void gpt_zero_grad(GPTModel *model) {
    for (int i = 0; i < model->num_params; i++) tensor_zero_grad(model->params[i]);
}

int gpt_generate(GPTModel *model, int *ids, int num_ids, int max_new_tokens) {
    const int vocab = model->cfg.vocab_size;
    const int context = model->cfg.context_length;
    if (num_ids == 0) return 0;
    for (int i = 0; i < max_new_tokens; i++) {
        // Older tokens fall out of the context window
        const int seq_len = num_ids < context ? num_ids : context;
        gpt_forward(model, ids + num_ids - seq_len, 1, seq_len, 0);
        const float *logits = model->logits.data + (size_t)(seq_len - 1) * vocab;
        int best = 0;
        for (int d = 1; d < vocab; d++) {
            if (logits[d] > logits[best]) best = d;
        }
        ids[num_ids++] = best;
    }
    return num_ids;
}

// The file is nothing but the parameters as raw floats
int gpt_save(const GPTModel *model, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    int ok = 1;
    for (int i = 0; ok && i < model->num_params; i++) {
        const Tensor *p = model->params[i];
        ok = fwrite(p->data, sizeof(float), p->size, f) == (size_t)p->size;
    }
    return fclose(f) == 0 && ok;
}

int gpt_load(GPTModel *model, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    // Without a header the size is the only way to spot a mismatch
    int ok = fseek(f, 0, SEEK_END) == 0
          && ftell(f) == (long)(gpt_count_params(model) * sizeof(float))
          && fseek(f, 0, SEEK_SET) == 0;
    for (int i = 0; ok && i < model->num_params; i++) {
        Tensor *p = model->params[i];
        ok = fread(p->data, sizeof(float), p->size, f) == (size_t)p->size;
    }
    fclose(f);
    return ok;
}
