#ifndef MODEL_H
#define MODEL_H

#include "layers.h"

typedef struct {
    int vocab_size;
    int context_length;
    int emb_dim;
    int n_heads;
    int n_layers;
    float drop_rate;
} GPTConfig;

typedef struct {
    LayerNorm ln1, ln2;
    Attention att;
    Tensor lin1, b1, lin2, b2;
    // Activations: input, after attention, and everything in between
    Tensor x, normed1, att_out, att_mask;
    Tensor mid, normed2, hidden, activated, ffn_out, ffn_mask;
} Block;

typedef struct {
    GPTConfig cfg;
    int max_batch;
    Tensor tok_emb, pos_emb, out_head;
    Block *blocks;
    LayerNorm final_norm;
    // Activations: embedding dropout, last block output, normed output, logits
    Tensor emb_mask, last, normed, logits;
    Tensor **params;
    int num_params;
} GPTModel;

GPTModel *gpt_create(GPTConfig cfg, int max_batch);
void gpt_free(GPTModel *model);
int gpt_count_params(const GPTModel *model);

// inputs is [batch, seq_len], the result lands in model->logits
void gpt_forward(GPTModel *model, const int *inputs, int batch, int seq_len, int training);
// Mean cross entropy of model->logits, also fills logits.grad if with_grad is set
float gpt_loss(GPTModel *model, const int *targets, int num_tokens, int with_grad);
// Needs gpt_forward and gpt_loss with gradients beforehand
void gpt_backward(GPTModel *model, const int *inputs, int batch, int seq_len);
void gpt_zero_grad(GPTModel *model);

// Greedy decoding, ids needs room for num_ids + max_new_tokens entries
int gpt_generate(GPTModel *model, int *ids, int num_ids, int max_new_tokens);

int gpt_save(const GPTModel *model, const char *path);
int gpt_load(GPTModel *model, const char *path);

#endif
